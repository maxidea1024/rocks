#include <Base/Compiler.h>

#include "PlumeStaticSwitchCook.h"

#include "PlumeCookLog.h"
#include "PlumeCookOutMarker.h"
#include "PlumeReadRendererStaticState.h"
#include "PlumeStaticSwitchVariables.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/DerivedAssetRecipe.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeMeshStaticSwitchMaterial.generated.h>
#include <Plume/PlumeMeshStaticSwitchMaterial.h>
#include <Plume/PlumeMeshStaticSwitchMaterials.h>
#include <Plume/PlumeRendererMaterialAccess.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSystemRenderers.h>
#include <PlumeSchema/PlumeSavedStaticSwitches.h>
#include <PlumeSchema/PlumeStaticSwitchRecipe.h>
#include <TargetProfiles/TargetProfile.h>

// 시스템 쿠킹의 static bool 머티리얼 교체다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절, Ribbon·Mesh는 10.21-Pu7eRenderConnection.ko.md
// 10.21.6절).
namespace rocks {

namespace {

AssetId StaticSwitchAsset(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->id : AssetId{};
}

Result<void> StaticSwitchFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                              uint64 detail = 0, AssetId related = AssetId{}) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = StaticSwitchAsset(context);
        context.failure->related = related;
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

#if ROCKS_WITH_EDITOR_DATA

constexpr StringView StaticSwitchRefreshHint =
    "re-save the asset with refreshed static values: plume-refresh-static-values --apply";

StringView StaticSwitchText(const Optional<bool>& value) noexcept {
    if (!value.HasValue()) {
        return "empty";
    }

    return value.Value() ? StringView("true") : StringView("false");
}

bool StaticSwitchIsExcluded(Span<const ObjectHandle> excluded, ObjectHandle renderer) noexcept {
    for (const ObjectHandle known : excluded) {
        if (known == renderer) {
            return true;
        }
    }

    return false;
}

bool StaticSwitchHasDerived(const CookContext& context, AssetId id) noexcept {
    for (const AssetId known : context.derivedAssets) {
        if (known == id) {
            return true;
        }
    }

    return false;
}

// 색인 항목 태그의 static switch 레시피를 하나씩 부른다(생성기가 PlumeStaticSwitchMaterial인
// 것만). function(const DerivedAssetRecipe&)이 false를 돌려주면 멈춘다. 오류: 레시피를 읽지 못함
// (CorruptData), 할당 실패.
template <class Function>
Result<void> StaticSwitchForEachRecipe(const CookContext& context, Allocator& allocator,
                                       Function function) noexcept {
    if (context.entry == nullptr) {
        return Result<void>::Success();
    }

    DerivedAssetRecipe recipe(allocator);
    for (const PackageTag& tag : context.entry->tags) {
        auto read = ReadDerivedAssetTag(tag.key.View(), tag.value.View(), recipe);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (!read.Value() || recipe.generator.View() != PlumeStaticSwitchGeneratorName) {
            continue;
        }

        if (!function(static_cast<const DerivedAssetRecipe&>(recipe))) {
            break;
        }
    }

    return Result<void>::Success();
}

// 색인 항목이 PlumeMesh 레시피를 하나라도 선언했는가다(Mesh를 실제로 바꾸는 쿠킹인가 — 낡은
// 값을 Error로 볼지 정한다).
Result<bool> StaticSwitchDeclaresMesh(const CookContext& context, Allocator& allocator) noexcept {
    bool found = false;
    auto walked = StaticSwitchForEachRecipe(
        context, allocator, [&](const DerivedAssetRecipe& recipe) noexcept {
            StringView vertexInput;
            Array<PlumeStaticSwitchValue> values(allocator);
            found = DecodePlumeStaticSwitchRecipe(recipe.value.View(), vertexInput, values) &&
                    vertexInput == material::PlumeMeshVertexInputName;
            return !found;
        });
    if (!walked) {
        return Result<bool>::Failure(walked.Error());
    }

    return Result<bool>::Success(found);
}

// 렌더러 하나의 읽은 값이다(빌림 밖에서 쓴다).
struct StaticSwitchRenderer {
    bool mesh = false;
    bool userMesh = false;
    bool ribbon = false;
    bool staticFalse = false;
    bool userBinding = false;
    ObjectHandle material{};
};

#endif

} // namespace

PlumeStaticSwitchCook::~PlumeStaticSwitchCook() noexcept {
    if (exchanged_) {
        (void)RestoreExchanged();
    }
}

Result<void> PlumeStaticSwitchCook::Collect(const CookContext& context, ObjectHandle system,
                                            const PlumeCompiledSystemData& compiled,
                                            Span<const ObjectHandle> excluded) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    NamePool* names = registry.Names();
    if (names == nullptr || context.profile == nullptr) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    registry_ = context.registry;
    access_ = context.access;
    jobs_.Clear();
    const uint32 markerVersion = PlumeCookOutMarkerVersion(context.entry);
    auto declaresMesh = StaticSwitchDeclaresMesh(context, *allocator_);
    if (!declaresMesh) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, declaresMesh.Error());
    }

    const bool setting = context.profile->plumeCookOutStaticDisabledRenderers;
    const AssetId asset = StaticSwitchAsset(context);
    Array<Name> slotNames(*allocator_);
    if (auto collected = PlumeCollectSlotNames(registry, access, system, slotNames); !collected) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, collected.Error());
    }

    Array<PlumeSystemRendererEntry> renderers(*allocator_);
    if (auto collected = CollectPlumeSystemRenderers(registry, access, system, renderers);
        !collected) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, collected.Error());
    }

    for (usize at = 0; at < renderers.Size(); ++at) {
        const PlumeSystemRendererEntry& entry = renderers[at];
        if (StaticSwitchIsExcluded(excluded, entry.handle)) {
            continue;
        }

        bool seen = false;
        for (usize before = 0; before < at; ++before) {
            seen = seen || renderers[before].handle == entry.handle;
        }

        if (seen) {
            continue;
        }

        auto lease = names->Acquire(slotNames[entry.slot]);
        if (!lease) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, lease.Error());
        }

        const StringView emitterName = lease.Value().View();
        Array<Optional<bool>> variables(*allocator_);
        bool conflict = false;
        if (auto resolved =
                PlumeResolveStaticSwitchVariables(registry, access, compiled, slotNames.View(),
                                                  renderers.View(), at, variables, conflict);
            !resolved) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, resolved.Error());
        }

        // 값을 정하고 확인한다(빌린 동안 — 로그·실패만 하고 레시피 목록을 만든다).
        StaticSwitchRenderer renderer;
        Array<PlumeStaticSwitchValue> values(*allocator_);
        usize bad = 0;
        uint64 staleDetail = 0;
        bool stale = false;
        bool declared = false;
        bool applies = false;
        Result<void> made = Result<void>::Success();
        {
            auto borrowed = registry.Resolve<PlumeRendererProperties>(access, entry.handle);
            auto value = borrowed ? borrowed.Value().Get()
                                  : Result<PlumeRendererProperties*>::Failure(borrowed.Error());
            if (!value) {
                return StaticSwitchFail(context, AssetDiagnosticCode::None, value.Error());
            }

            const PlumeRendererProperties& properties = *value.Value();
            const PlumeMeshRendererProperties* mesh = properties.AsMesh();
            PlumeSingleMaterialFields fields;
            const PlumeRendererMaterialParameters* parameters = nullptr;
            if (mesh != nullptr) {
                parameters = &mesh->materialParameters;
            } else if (PlumeSingleMaterialOf(properties, fields)) {
                parameters = fields.parameters;
            }

            if (parameters == nullptr || parameters->staticBoolParameters.IsEmpty()) {
                continue;
            }

            renderer.mesh = mesh != nullptr;
            renderer.userMesh = mesh != nullptr && PlumeMeshRendererBindsUserMesh(*mesh);
            renderer.ribbon = fields.ribbon;
            renderer.staticFalse = !properties.enabledBinding.rootName.IsEmpty() &&
                                   properties.resolvedStaticEnabled.HasValue() &&
                                   !properties.resolvedStaticEnabled.Value();
            renderer.userBinding = mesh == nullptr && !fields.userBinding->name.IsNone();
            renderer.material = mesh == nullptr ? fields.material->Handle() : ObjectHandle{};
            if (renderer.userMesh) {
                Log::Warning(LogPlumeCook,
                             "Plume system cook of {Asset}: mesh renderer {Renderer} of emitter "
                             "{Emitter} binds user meshes; the materials of the bound meshes do "
                             "not get static switch materials (the fallback meshes do)",
                             asset, entry.renderer, emitterName);
            }

            if (renderer.userBinding) {
                Log::Warning(LogPlumeCook,
                             "Plume system cook of {Asset}: renderer {Renderer} of emitter "
                             "{Emitter} takes its material from a User binding; its static bool "
                             "bindings are not applied",
                             asset, entry.renderer, emitterName);
                continue;
            }

            // 이 쿠킹이 렌더러를 실제로 바꾸는가다(그 종류의 레시피를 선언한 표지 판과 머티리얼이
            // 있어야 레시피를 쓴다 — Ribbon은 판 2부터). 바꾸지 않으면 낡은 값·쓸 수 없는 이름은
            // 결과를 바꾸지 않으므로 Warning이다(10.19.4절 빼기 판정과 같은 규칙).
            // Mesh는 선언된 레시피만 쓰므로 표지 판을 보지 않는다(레시피가 없으면 바꾸지 않을 뿐 —
            // 10.21.6절 PU7e5b).
            if (renderer.mesh) {
                declared = true;
                applies = declaresMesh.Value();
            } else {
                declared =
                    markerVersion >= (renderer.ribbon ? PlumeCookOutRibbonRecipeVersion : 1u);
                applies = declared && !renderer.material.IsNull();
            }
            if (conflict) {
                Log::Warning(LogPlumeCook,
                             "Plume system cook of {Asset}: renderer {Renderer} of emitter "
                             "{Emitter} is shared by slots whose static variable values differ; "
                             "those static bool bindings are treated as unresolved",
                             asset, entry.renderer, emitterName);
            }

            const auto& bindings = parameters->staticBoolParameters;
            for (usize index = 0; index < bindings.Size(); ++index) {
                const PlumeMaterialStaticBoolParameter& binding = bindings[index];
                const bool constant = binding.staticValue.HasValue();
                const bool variable = !constant && !binding.staticVariableName.IsNone();
                if (constant && !binding.staticVariableName.IsNone()) {
                    Log::Warning(LogPlumeCook,
                                 "Plume system cook of {Asset}: static bool binding {Binding} of "
                                 "renderer {Renderer} of emitter {Emitter} has both a constant "
                                 "value and a static variable; the constant value is used",
                                 asset, index, entry.renderer, emitterName);
                }

                if (variable) {
                    const Optional<bool> wanted =
                        index < variables.Size() ? variables[index] : Optional<bool>();
                    if (!(binding.resolvedStaticValue == wanted) && !applies) {
                        Log::Warning(LogPlumeCook,
                                     "Plume system cook of {Asset}: static bool binding {Binding} "
                                     "of renderer {Renderer} of emitter {Emitter} has a stale "
                                     "static value (saved {Saved}, compiled {Compiled}); it is "
                                     "not applied in this cook; {Hint}",
                                     asset, index, entry.renderer, emitterName,
                                     StaticSwitchText(binding.resolvedStaticValue),
                                     StaticSwitchText(wanted), StaticSwitchRefreshHint);
                    } else if (!(binding.resolvedStaticValue == wanted)) {
                        Log::Error(LogPlumeCook,
                                   "Plume system cook of {Asset}: static bool binding {Binding} of "
                                   "renderer {Renderer} of emitter {Emitter} has a stale static "
                                   "value (saved {Saved}, compiled {Compiled}); {Hint}",
                                   asset, index, entry.renderer, emitterName,
                                   StaticSwitchText(binding.resolvedStaticValue),
                                   StaticSwitchText(wanted), StaticSwitchRefreshHint);
                        stale = true;
                        staleDetail = (static_cast<uint64>(entry.slot) << 32) | entry.renderer;
                        break;
                    }
                }

                const bool hasValue =
                    constant || (variable && binding.resolvedStaticValue.HasValue());
                if (!hasValue) {
                    Log::Warning(LogPlumeCook,
                                 "Plume system cook of {Asset}: static bool binding {Binding} of "
                                 "renderer {Renderer} of emitter {Emitter} has no value (no "
                                 "constant and no resolved static variable); it is ignored",
                                 asset, index, entry.renderer, emitterName);
                } else if (binding.materialParameterName.IsNone()) {
                    Log::Warning(LogPlumeCook,
                                 "Plume system cook of {Asset}: static bool binding {Binding} of "
                                 "renderer {Renderer} of emitter {Emitter} names no material "
                                 "parameter; it is ignored",
                                 asset, index, entry.renderer, emitterName);
                }
            }

            if (!stale) {
                made = PlumeCollectSavedStaticSwitches(*names, bindings.View(), values, &bad);
            }
        }

        if (stale) {
            return StaticSwitchFail(context, AssetDiagnosticCode::PlumeRendererStaticValueStale,
                                    ErrorCode::InvalidArgument, staleDetail);
        }

        if (!made && made.Error() == ErrorCode::InvalidArgument && !applies) {
            Log::Warning(LogPlumeCook,
                         "Plume system cook of {Asset}: static bool binding {Binding} of renderer "
                         "{Renderer} of emitter {Emitter} names a material parameter that cannot "
                         "be used (';', '=', '|', control characters and invalid UTF-8 are not "
                         "allowed); it is not applied in this cook",
                         asset, bad, entry.renderer, emitterName);
            continue;
        }

        if (!made) {
            if (made.Error() == ErrorCode::InvalidArgument) {
                Log::Error(LogPlumeCook,
                           "Plume system cook of {Asset}: static bool binding {Binding} of "
                           "renderer {Renderer} of emitter {Emitter} names a material parameter "
                           "that cannot be used (';', '=', '|', control characters and invalid "
                           "UTF-8 are not allowed)",
                           asset, bad, entry.renderer, emitterName);
            }

            return StaticSwitchFail(context, AssetDiagnosticCode::None, made.Error());
        }

        if (values.IsEmpty()) {
            continue;
        }

        if (renderer.mesh) {
            if (!setting && renderer.staticFalse) {
                Log::Error(LogPlumeCook,
                           "Plume system cook of {Asset}: renderer {Renderer} of emitter {Emitter} "
                           "is static disabled and kept only because "
                           "plumeCookOutStaticDisabledRenderers is false; its static bool "
                           "materials cannot be used with that setting",
                           asset, entry.renderer, emitterName);
                return StaticSwitchFail(context, AssetDiagnosticCode::MissingDependency,
                                        ErrorCode::NotFound);
            }

            String recipe(*allocator_);
            if (auto encoded = EncodePlumeStaticSwitchRecipe(material::PlumeMeshVertexInputName,
                                                             values.View(), recipe);
                !encoded) {
                return StaticSwitchFail(context, AssetDiagnosticCode::None, encoded.Error());
            }

            if (auto made = CollectMesh(context, entry, emitterName, recipe.View()); !made) {
                return made;
            }

            continue;
        }

        if (renderer.material.IsNull()) {
            continue;
        }

        if (!declared) {
            Log::Warning(LogPlumeCook,
                         "Plume system cook of {Asset}: renderer {Renderer} of emitter {Emitter} "
                         "has static bool bindings but the asset was saved before static switch "
                         "materials for this renderer kind; they are not applied until the asset "
                         "is re-saved",
                         asset, entry.renderer, emitterName);
            continue;
        }

        auto source = OutermostPackageId(registry, access, renderer.material);
        if (!source) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, source.Error());
        }

        if (source.Value().IsNull() || source.Value() == asset) {
            continue;
        }

        String recipe(*allocator_);
        const StringView vertexInput = renderer.ribbon ? material::PlumeRibbonVertexInputName
                                                       : material::PlumeSpriteVertexInputName;
        if (auto encoded = EncodePlumeStaticSwitchRecipe(vertexInput, values.View(), recipe);
            !encoded) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, encoded.Error());
        }

        auto id = DerivedAssetId({PlumeStaticSwitchGeneratorName, source.Value(), recipe.View()});
        if (!id) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, id.Error());
        }

        if (!StaticSwitchHasDerived(context, id.Value())) {
            if (!setting && renderer.staticFalse) {
                Log::Error(LogPlumeCook,
                           "Plume system cook of {Asset}: renderer {Renderer} of emitter {Emitter} "
                           "is static disabled and kept only because "
                           "plumeCookOutStaticDisabledRenderers is false; its static bool "
                           "material cannot be used with that setting",
                           asset, entry.renderer, emitterName);
            } else {
                Log::Error(LogPlumeCook,
                           "Plume system cook of {Asset}: static switch material {Material} of "
                           "renderer {Renderer} of emitter {Emitter} is not declared by the saved "
                           "tags (unsaved edits or stale tags); re-save the asset",
                           asset, id.Value(), entry.renderer, emitterName);
            }

            return StaticSwitchFail(context, AssetDiagnosticCode::MissingDependency,
                                    ErrorCode::NotFound, 0, id.Value());
        }

        AssetDiagnostic opened;
        auto package = context.dependencies->OpenForReference(id.Value(), &opened);
        if (!package) {
            return StaticSwitchFail(context, opened.code, package.Error(), 0, id.Value());
        }

        auto instance = registry.FindChild(access, package.Value(), "");
        if (!instance) {
            return StaticSwitchFail(context, AssetDiagnosticCode::MissingDependency,
                                    instance.Error(), 0, id.Value());
        }

        PlumeStaticSwitchCookJob job(*allocator_);
        job.renderer = entry.handle;
        job.material = instance.Value();
        if (auto pushed = jobs_.TryPushBack(Move(job)); !pushed) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
#else
    (void)context;
    (void)system;
    (void)compiled;
    (void)excluded;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// id 에셋을 참조용으로 열어 대표 에셋 handle을 out에 둔다. 실패하면 진단을 채운다.
Result<void> StaticSwitchOpenAsset(const CookContext& context, AssetId id,
                                   ObjectHandle& out) noexcept {
    AssetDiagnostic opened;
    auto package = context.dependencies->OpenForReference(id, &opened);
    if (!package) {
        return StaticSwitchFail(context, opened.code, package.Error(), 0, id);
    }

    auto found = context.registry->FindChild(context.access, package.Value(), "");
    if (!found) {
        return StaticSwitchFail(context, AssetDiagnosticCode::MissingDependency, found.Error(), 0,
                                id);
    }

    out = found.Value();
    return Result<void>::Success();
}

// 선언된 Mesh 레시피 하나다(태그에서 읽은 원본과 파생 id).
struct StaticSwitchDeclared {
    AssetId source{};
    AssetId derived{};
};

} // namespace
#endif

Result<void> PlumeStaticSwitchCook::CollectMesh(const CookContext& context,
                                                const PlumeSystemRendererEntry& entry,
                                                StringView emitterName,
                                                StringView recipe) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    const AssetId asset = StaticSwitchAsset(context);
    if (context.dependencies == nullptr) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 값이 이 렌더러의 레시피 글과 같은 선언을 모은다(태그를 다 읽은 뒤 연다 — 열기가 열린 집합을
    // 키울 수 있다).
    Array<StaticSwitchDeclared> declared(*allocator_);
    Result<void> failed = Result<void>::Success();
    auto walked = StaticSwitchForEachRecipe(
        context, *allocator_, [&](const DerivedAssetRecipe& found) noexcept {
            if (found.value.View() != recipe) {
                return true;
            }

            for (const StaticSwitchDeclared& known : declared) {
                if (known.source == found.source) {
                    return true;
                }
            }

            auto id = DerivedAssetId(found.View());
            if (!id) {
                failed = Result<void>::Failure(id.Error());
                return false;
            }

            if (auto pushed = declared.TryPushBack(StaticSwitchDeclared{found.source, id.Value()});
                !pushed) {
                failed = Move(pushed);
                return false;
            }

            return true;
        });
    if (!walked) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, walked.Error());
    }

    if (!failed) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, failed.Error());
    }

    // 렌더러 메시를 열어 지금 원본 머티리얼을 모으고, 선언이 없는 것마다 Warning이다(메시를
    // 시스템보다 나중에 다시 저장했거나 레시피 전 판으로 저장한 시스템 — 바꾸지 않을 뿐 쿠킹은
    // 성공한다).
    Array<ObjectHandle> meshes(*allocator_);
    {
        auto borrowed = registry.Resolve<PlumeMeshRendererProperties>(access, entry.handle);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<PlumeMeshRendererProperties*>::Failure(borrowed.Error());
        if (!value) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, value.Error());
        }

        for (usize element = 0; element < value.Value()->meshes.Size(); ++element) {
            const ObjectHandle mesh = value.Value()->meshes[element].mesh.Handle();
            if (!mesh.IsNull()) {
                if (auto pushed = meshes.TryPushBack(mesh); !pushed) {
                    return StaticSwitchFail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }
        }
    }

    for (const ObjectHandle mesh : meshes) {
        auto package = OutermostPackageId(registry, access, mesh);
        if (!package) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, package.Error());
        }

        if (package.Value().IsNull() || package.Value() == asset) {
            continue;
        }

        AssetDiagnostic failure;
        if (auto opened = context.dependencies->Open(package.Value(), &failure); !opened) {
            return StaticSwitchFail(context, failure.code, opened.Error(), 0, package.Value());
        }
    }

    Array<ObjectHandle> current(*allocator_);
    {
        auto borrowed = registry.Resolve<PlumeMeshRendererProperties>(access, entry.handle);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<PlumeMeshRendererProperties*>::Failure(borrowed.Error());
        if (!value) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, value.Error());
        }

        if (auto collected =
                PlumeCollectMeshStaticSwitchMaterials(registry, access, *value.Value(), current);
            !collected) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, collected.Error());
        }
    }

    for (const ObjectHandle material : current) {
        auto source = OutermostPackageId(registry, access, material);
        if (!source) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, source.Error());
        }

        if (source.Value().IsNull() || source.Value() == asset) {
            continue;
        }

        bool found = false;
        for (const StaticSwitchDeclared& known : declared) {
            found = found || known.source == source.Value();
        }

        if (!found) {
            Log::Warning(LogPlumeCook,
                         "Plume system cook of {Asset}: material {Material} of mesh renderer "
                         "{Renderer} of emitter {Emitter} has no static switch recipe (the mesh "
                         "changed after the system was saved, or the system was saved before mesh "
                         "static switch materials); its static bool bindings are not applied to "
                         "it until the system is re-saved",
                         asset, source.Value(), entry.renderer, emitterName);
        }
    }

    // 이 프로파일에서 쿠킹하는 선언마다 쌍을 만든다(선언된 것은 모두 참조된다 — 지금 메시에 없는
    // 원본도).
    PlumeStaticSwitchCookJob job(*allocator_);
    job.renderer = entry.handle;
    job.mesh = true;
    for (const StaticSwitchDeclared& known : declared) {
        if (!StaticSwitchHasDerived(context, known.derived)) {
            continue;
        }

        PlumeMeshMaterialSwap pair;
        if (auto opened = StaticSwitchOpenAsset(context, known.source, pair.original); !opened) {
            return opened;
        }

        if (auto opened = StaticSwitchOpenAsset(context, known.derived, pair.replacement);
            !opened) {
            return opened;
        }

        if (auto pushed = job.pairs.TryPushBack(pair); !pushed) {
            return StaticSwitchFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    if (job.pairs.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto pushed = jobs_.TryPushBack(Move(job)); !pushed) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, pushed.Error());
    }

    return Result<void>::Success();
#else
    (void)context;
    (void)entry;
    (void)emitterName;
    (void)recipe;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> PlumeStaticSwitchCook::SwapMesh(PlumeStaticSwitchCookJob& job) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto borrowed = registry_->ResolveForWrite<PlumeRendererProperties>(access_, job.renderer);
    auto value = borrowed ? borrowed.Value().Get()
                          : Result<PlumeRendererProperties*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (value.Value()->AsMesh() == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto& mesh = static_cast<PlumeMeshRendererProperties&>(*value.Value());
    if (!job.exchanged) {
        // 편집 값은 늘 빈 목록이다(쿠킹 전용 필드 — 채워져 있으면 쿠킹 값을 덮어쓰지 않는다).
        if (!mesh.staticSwitchMaterials.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const PlumeMeshMaterialSwap& pair : job.pairs) {
            auto index = registry_->AddElement(access_, job.renderer, mesh.staticSwitchMaterials);
            Result<void> set =
                index ? Result<void>::Success() : Result<void>::Failure(index.Error());
            if (set) {
                PlumeMeshStaticSwitchMaterial& element = mesh.staticSwitchMaterials[index.Value()];
                set = registry_->SetElementReference(access_, job.renderer,
                                                     mesh.staticSwitchMaterials, index.Value(),
                                                     element.original, pair.original);
                if (set) {
                    set = registry_->SetElementReference(access_, job.renderer,
                                                         mesh.staticSwitchMaterials, index.Value(),
                                                         element.replacement, pair.replacement);
                }
            }

            if (!set) {
                (void)registry_->ClearElements(access_, job.renderer, mesh.staticSwitchMaterials);
                return set;
            }
        }
    } else if (auto cleared =
                   registry_->ClearElements(access_, job.renderer, mesh.staticSwitchMaterials);
               !cleared) {
        return cleared;
    }

    // 쿠킹 값에서는 적용한 static bool binding을 비운다(Sprite·Ribbon과 같다).
    Array<PlumeMaterialStaticBoolParameter> bindings =
        Move(mesh.materialParameters.staticBoolParameters);
    mesh.materialParameters.staticBoolParameters = Move(job.bindings);
    job.bindings = Move(bindings);
    job.exchanged = !job.exchanged;
    return Result<void>::Success();
#else
    (void)job;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> PlumeStaticSwitchCook::SwapOne(PlumeStaticSwitchCookJob& job) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (job.mesh) {
        return SwapMesh(job);
    }

    auto borrowed = registry_->ResolveForWrite<PlumeRendererProperties>(access_, job.renderer);
    auto value = borrowed ? borrowed.Value().Get()
                          : Result<PlumeRendererProperties*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    // Mesh가 아니면 모으기가 Sprite·Ribbon만 job으로 만든다.
    ObjectRef<MaterialBase>* material = PlumeSingleMaterialRefOf(*value.Value());
    PlumeRendererMaterialParameters* parameters = PlumeRendererMaterialParametersOf(*value.Value());
    if (material == nullptr || parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const ObjectHandle held = material->Handle();
    if (auto set = registry_->SetReference(access_, job.renderer, *material, job.material); !set) {
        return set;
    }

    job.material = held;
    // 쿠킹 값에서는 적용한 static bool binding을 비운다(실행 중 "적용되지 않음" 경고는 바꾸지 못한
    // 렌더러에만 — 10.21.6절). 되돌리면 편집 값이 돌아온다.
    Array<PlumeMaterialStaticBoolParameter> bindings = Move(parameters->staticBoolParameters);
    parameters->staticBoolParameters = Move(job.bindings);
    job.bindings = Move(bindings);
    job.exchanged = !job.exchanged;
    return Result<void>::Success();
#else
    (void)job;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> PlumeStaticSwitchCook::RestoreExchanged() noexcept {
    Result<void> first = Result<void>::Success();
    bool remaining = false;
    for (PlumeStaticSwitchCookJob& job : jobs_) {
        if (!job.exchanged) {
            continue;
        }

        if (auto restored = SwapOne(job); !restored) {
            remaining = true;
            if (first) {
                first = Move(restored);
            }
        }
    }

    exchanged_ = remaining;
    return first;
}

Result<void> PlumeStaticSwitchCook::Exchange(const CookContext& context) noexcept {
    for (PlumeStaticSwitchCookJob& job : jobs_) {
        if (auto exchanged = SwapOne(job); !exchanged) {
            exchanged_ = true;
            (void)RestoreExchanged();
            return StaticSwitchFail(context, AssetDiagnosticCode::None, exchanged.Error());
        }
    }

    exchanged_ = !jobs_.IsEmpty();
    return Result<void>::Success();
}

Result<void> PlumeStaticSwitchCook::Restore(const CookContext& context) noexcept {
    if (!exchanged_) {
        return Result<void>::Success();
    }

    if (auto restored = RestoreExchanged(); !restored) {
        return StaticSwitchFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks
