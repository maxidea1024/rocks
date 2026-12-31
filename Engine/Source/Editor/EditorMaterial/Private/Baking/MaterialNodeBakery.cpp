#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionOutputs.h"
#include "../Functions/MaterialFunctionStandIn.h"
#include "../Functions/MaterialSubject.h"
#include "../MaterialShaderAllocator.h"
#include "../MaterialShaderReport.h"
#include "../NodePreviews/MaterialNodePreviewBundles.h"
#include "MaterialNodeBakery.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCook/MaterialAttributeSource.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialNodePreview.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <WorldIntegration/Materials/MaterialTextureTable.h>

namespace rocks::editor {

namespace {

// 이보다 많으면 오래 묻지 않은 그림부터 놓는다.
constexpr usize MaxKeptBakes = 32;
// 쥐고 있는 화소 수의 상한이다(512 MiB). 이보다 많으면 오래 묻지 않은 그림을 놓는다.
constexpr usize MaxKeptBakeTexels = usize{32} * 1024 * 1024;
constexpr uint64 UnusedBakeUpdates = 240;
// 컴파일한 셰이더를 렌더러가 받기를 기다리며 다시 부탁하는 횟수의 상한이다.
constexpr uint32 MaxBakeAttempts = 600;

constexpr StringView NoOutputMessage = "The material has no Material Output node";
constexpr StringView NoFunctionOutputMessage = "The material function has no output";
constexpr StringView SurfaceMessage =
    "This material outputs a surface, so only its Base Color can be baked";
constexpr StringView ShaderMessage = "The shaders of this material could not be compiled";
constexpr StringView TextureMessage = "A texture that this material uses could not be loaded";

// 방향을 담은 속성이다. 노멀 맵처럼 0–1로 옮긴다.
bool IsDirection(StringView attribute) noexcept {
    return attribute == StringView("Normal") || attribute == StringView("Tangent");
}

LinearColor EncodeDirection(const LinearColor& value) noexcept {
    return {value.r * 0.5f + 0.5f, value.g * 0.5f + 0.5f, value.b * 0.5f + 0.5f, value.a};
}

Result<void> CollectAssets(const MaterialTranslationPrepared& prepared,
                           Array<AssetId>& out) noexcept {
    for (const MaterialCookReference& reference : prepared.Sources().References()) {
        if (auto added = out.TryPushBack(reference.asset); !added) {
            return added;
        }
    }

    for (const AssetId& base : prepared.Sources().BaseAssets()) {
        if (auto added = out.TryPushBack(base); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

AssetId AssetOf(EditorPackageSet& packages, ObjectHandle object) noexcept;

// 인스턴스의 부모 사슬이다. 번역의 참조 선언에는 없다.
Result<void> CollectParents(EditorPackageSet& packages, ObjectHandle instance,
                            Array<AssetId>& out) noexcept {
    for (usize step = 0; step < MaxMaterialInstanceChain && !instance.IsNull(); ++step) {
        auto borrowed = packages.Registry().Resolve<MaterialInstance>(packages.Access(), instance);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<MaterialInstance*>::Failure(borrowed.Error());
        if (!value) {
            // 사슬의 끝은 Material이다.
            break;
        }

        instance = value.Value()->parent.Handle();
        const AssetId parent = AssetOf(packages, instance);
        if (auto added = out.TryPushBack(parent); !parent.IsNull() && !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 객체가 든 에셋이다. 찾지 못하면 null이다.
AssetId AssetOf(EditorPackageSet& packages, ObjectHandle object) noexcept {
    auto outermost = packages.Registry().GetOutermost(packages.Access(), object);
    const EditorPackageInfo* info = outermost ? packages.FindByPackage(outermost.Value()) : nullptr;
    return info != nullptr ? info->id : AssetId{};
}

} // namespace

bool MaterialNodeBakery::Entry::Is(const MaterialBakeRequest& request) const noexcept {
    return asset == request.asset && output == request.output && width == request.width &&
           height == request.height && attribute.View() == request.attribute;
}

MaterialNodeBakery::MaterialNodeBakery(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), formatId_(allocator),
      textures_(allocator, args_.textures), entries_(allocator), problem_(allocator) {
}

MaterialNodeBakery::~MaterialNodeBakery() noexcept {
    Stop();
}

Result<void> MaterialNodeBakery::Initialize() noexcept {
    if (auto copied = formatId_.TryAssign(args_.formatId); !copied) {
        return copied;
    }

    args_.formatId = formatId_.View();
    started_ = true;
    return Result<void>::Success();
}

void MaterialNodeBakery::Stop() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    for (const UniquePtr<Entry>& entry : entries_) {
        ReleaseWork(*entry);
    }

    entries_.Clear();
    textures_.ReleaseRetired();
}

MaterialNodeBakery::Entry* MaterialNodeBakery::Find(const MaterialBakeRequest& request) noexcept {
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->Is(request)) {
            return entry.Get();
        }
    }

    return nullptr;
}

Result<MaterialNodeBakery::Entry*>
MaterialNodeBakery::Add(const MaterialBakeRequest& request) noexcept {
    using Added = Result<Entry*>;
    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_, args_.applied);
    if (!made) {
        return Added::Failure(made.Error());
    }

    Entry& entry = *made.Value();
    if (auto named = entry.attribute.TryAssign(request.attribute); !named) {
        return Added::Failure(named.Error());
    }

    entry.asset = request.asset;
    entry.output = request.output;
    entry.width = request.width;
    entry.height = request.height;
    auto kept = entries_.TryPushBack(Move(made.Value()));
    return kept ? Added::Success(&entry) : Added::Failure(kept.Error());
}

Result<void> MaterialNodeBakery::Bake(const MaterialBakeRequest& request,
                                      Array<LinearColor>& out) noexcept {
    problem_.Clear();
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (request.asset.IsNull() || request.width == 0 || request.height == 0 ||
        request.width > ui::UiRenderer::MaxMaterialValueSize ||
        request.height > ui::UiRenderer::MaxMaterialValueSize) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Entry* entry = Find(request);
    if (entry == nullptr) {
        auto added = Add(request);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        entry = added.Value();
    }

    entry->used = updates_;
    switch (entry->stage) {
    case Stage::Done:
        out.Clear();
        return out.TryAppend(entry->colors.View());
    case Stage::Failed:
        if (entry->problem.IsEmpty()) {
            return Result<void>::Failure(entry->error);
        }

        if (auto copied = problem_.TryAssign(entry->problem.View()); !copied) {
            return copied;
        }

        return Result<void>::Failure(ErrorCode::Unsupported);
    case Stage::New:
    case Stage::Preparing:
    case Stage::Reading:
        break;
    }

    return Result<void>::Failure(ErrorCode::NotReady);
}

void MaterialNodeBakery::Update() noexcept {
    if (!started_) {
        return;
    }

    ++updates_;
    DropUnused();
    if (textures_.Update()) {
        // 앞 텍스처로 만든 브러시는 쓸 수 없다. 읽던 것도 다시 한다.
        for (const UniquePtr<Entry>& entry : entries_) {
            if (entry->request != 0) {
                args_.renderer.CancelMaterialValues(entry->request);
                entry->request = 0;
                entry->stage = Stage::Preparing;
            }

            entry->brush.Reset();
        }
    }

    bool hasTranslated = false;
    for (const UniquePtr<Entry>& each : entries_) {
        Entry& entry = *each;
        if ((entry.stage == Stage::Done || entry.stage == Stage::Failed) &&
            entry.dependencies.HasChanges(args_.packages)) {
            entry.stage = Stage::New;
            entry.colors.Clear();
            entry.problem.Clear();
            ++revision_;
        }

        // 번역은 오래 걸릴 수 있어 한 프레임에 하나만 한다.
        if (entry.stage == Stage::New && !hasTranslated) {
            hasTranslated = true;
            if (auto translated = Translate(entry); !translated) {
                Fail(entry, translated.Error());
            }

            revision_ += entry.stage == Stage::Failed || entry.stage == Stage::Done ? 1 : 0;
        } else if ((entry.stage == Stage::Preparing || entry.stage == Stage::Reading) &&
                   Advance(entry)) {
            ++revision_;
        }
    }

    textures_.ReleaseRetired();
}

bool MaterialNodeBakery::NeedsFrames() const noexcept {
    if (!started_) {
        return false;
    }

    if (textures_.NeedsUpdate()) {
        return true;
    }

    for (const UniquePtr<Entry>& entry : entries_) {
        switch (entry->stage) {
        case Stage::New:
        case Stage::Reading:
            return true;
        case Stage::Preparing:
            if (args_.bundles.StateOf(*entry->drawing->preview.bundle) !=
                    MaterialNodeShaderState::Waiting &&
                entry->drawing->TextureState(textures_) != MaterialNodeTextureState::Waiting) {
                return true;
            }

            break;
        case Stage::Done:
        case Stage::Failed:
            if (entry->dependencies.HasChanges(args_.packages)) {
                return true;
            }

            break;
        }
    }

    return false;
}

void MaterialNodeBakery::DropUnused() noexcept {
    usize texels = 0;
    for (const UniquePtr<Entry>& entry : entries_) {
        texels += entry->colors.Size();
    }

    for (usize at = entries_.Size(); at > 0; --at) {
        if (entries_.Size() <= MaxKeptBakes && texels <= MaxKeptBakeTexels) {
            return;
        }

        Entry& entry = *entries_[at - 1];
        if (updates_ - entry.used > UnusedBakeUpdates) {
            texels -= entry.colors.Size();
            ReleaseWork(entry);
            (void)entries_.TryRemoveAt(at - 1);
        }
    }
}

Result<void> MaterialNodeBakery::Translate(Entry& entry) noexcept {
    entry.attempts = 0;
    entry.error = ErrorCode::None;
    Array<AssetId> before(allocator_);
    if (auto collected = args_.packages.CollectOpen(before); !collected) {
        return collected;
    }

    Array<AssetId> read(allocator_);
    Result<void> translated = read.TryPushBack(entry.asset);
    if (translated) {
        translated = TranslateOpened(entry, read);
    }

    if (auto closed = args_.packages.CloseTemporary(before.View()); !closed) {
        Log::Warning(LogEditorMaterial,
                     "The material {Asset} could not be closed after it was baked ({Error})",
                     entry.asset, ErrorCodeName(closed.Error()));
    }

    // 실패했어도 고치면 다시 굽게 기억한다.
    if (auto tracked = entry.dependencies.Track(args_.packages, read.View()); !tracked) {
        return tracked;
    }

    return translated;
}

Result<void> MaterialNodeBakery::TranslateOpened(Entry& entry, Array<AssetId>& read) noexcept {
    EditorPackageSet& packages = args_.packages;
    ObjectRegistry& registry = packages.Registry();
    if (registry.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, args_.applied, AssetId{});
    const MaterialCookGatherContext gather{.registry = &registry,
                                           .access = packages.Access(),
                                           .opener = &opener,
                                           .nodes = &args_.catalog.Nodes()};
    auto package = opener.Open(entry.asset, nullptr);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto object = registry.FindChild(gather.access, package.Value(), "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    Guid shown;
    {
        auto subject = MaterialSubject::Read(registry, gather.access, object.Value());
        // 머티리얼 인스턴스는 그래프가 없어 TypeMismatch다. 번역이 종류를 다시 본다.
        if (!subject || !IsFunctionSubject(subject.Value().Kind())) {
            return subject || subject.Error() == ErrorCode::TypeMismatch
                       ? TranslateObject(entry, gather, object.Value(), Guid{}, read)
                       : Result<void>::Failure(subject.Error());
        }

        Array<Guid> outputs(allocator_);
        if (auto listed = ListMaterialFunctionOutputs(
                subject.Value().Graph(), subject.Value().Layout(), *registry.Names(), outputs);
            !listed) {
            return listed;
        }

        if (outputs.IsEmpty()) {
            FailWith(entry, NoFunctionOutputMessage);
            return Result<void>::Success();
        }

        shown = entry.output < outputs.Size() ? outputs[entry.output] : outputs.Last();
    }

    MaterialFunctionStandIn standIn({.packages = packages,
                                     .catalog = args_.catalog,
                                     .function = object.Value(),
                                     .asset = entry.asset,
                                     .applied = args_.applied});
    auto material = standIn.Refresh();
    return material ? TranslateObject(entry, gather, material.Value(), shown, read)
                    : Result<void>::Failure(material.Error());
}

Result<void> MaterialNodeBakery::TranslateObject(Entry& entry,
                                                 const MaterialCookGatherContext& gather,
                                                 ObjectHandle object, Guid function,
                                                 Array<AssetId>& read) noexcept {
    // 머티리얼 읽기 borrow를 쥐므로 이 함수 안에서 끝낸다.
    MaterialTranslationPrepared prepared(allocator_);
    if (auto ready = prepared.Prepare(gather, args_.catalog, object); !ready) {
        return ready;
    }

    if (auto collected = CollectAssets(prepared, read); !collected) {
        return collected;
    }

    if (prepared.IsInstance()) {
        if (auto collected = CollectParents(args_.packages, object, read); !collected) {
            return collected;
        }
    }

    const NamePool& names = *gather.registry->Names();
    if (!HasMaterialOutput(prepared.Root()->graph, names)) {
        FailWith(entry, NoOutputMessage);
        return Result<void>::Success();
    }

    Guid node = function;
    MaterialAttributeSource source;
    if (function == Guid{}) {
        auto found =
            FindMaterialAttributeSource(allocator_, prepared.Root()->graph, prepared.Traits(),
                                        args_.catalog.Catalog(), names, entry.attribute.View());
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        source = found.Value();
        if (source.pin.IsEmpty()) {
            const LinearColor color = IsDirection(entry.attribute.View())
                                          ? EncodeDirection(source.constant)
                                          : source.constant;
            const usize count = static_cast<usize>(entry.width) * entry.height;
            if (auto sized = entry.colors.TryResize(count); !sized) {
                return sized;
            }

            for (LinearColor& each : entry.colors) {
                each = color;
            }

            entry.stage = Stage::Done;
            return Result<void>::Success();
        }

        if (source.pin == StringView("Surface") &&
            entry.attribute.View() != StringView("BaseColor")) {
            FailWith(entry, SurfaceMessage);
            return Result<void>::Success();
        }

        node = source.output;
    }

    // 셰이더 묶음은 다른 스레드가 이 객체보다 오래 쥘 수 있다.
    Allocator& lasting = MaterialShaderAllocator();
    MaterialNodePreview preview(lasting);
    if (auto built = BuildMaterialNodePreview(lasting,
                                              {.names = *gather.registry->Names(),
                                               .catalog = args_.catalog,
                                               .prepared = prepared,
                                               .formatId = formatId_.View(),
                                               .target = args_.target,
                                               .outputPin = source.pin,
                                               .attribute = entry.attribute.View()},
                                              node, preview);
        !built) {
        return built;
    }

    if (!preview.IsReady()) {
        FailWith(entry, preview.problem.View());
        return Result<void>::Success();
    }

    Array<ObjectHandle> table(allocator_);
    if (prepared.IsInstance()) {
        Array<material::MaterialParameterInfo> values(lasting);
        Array<ObjectHandle> overrides(allocator_);
        if (auto applied = ApplyMaterialInstanceOverrides(*gather.registry, gather.access, object,
                                                          preview.parameters.View(),
                                                          prepared.References(), values, overrides);
            !applied) {
            return applied;
        }

        if (auto built = BuildMaterialTextureTable(*gather.registry, gather.access,
                                                   prepared.References().textures.View(),
                                                   overrides.View(), values, table);
            !built) {
            return built;
        }

        preview.parameters = Move(values);
    }

    auto drawing = UniquePtr<MaterialNodeDrawing>::TryMake(allocator_, allocator_, Move(preview));
    if (!drawing) {
        return Result<void>::Failure(drawing.Error());
    }

    // 덧붙은 텍스처는 인스턴스가 고른 것이다.
    Array<AssetId> added(allocator_);
    for (usize at = prepared.References().textures.Size(); at < table.Size(); ++at) {
        const AssetId asset = AssetOf(args_.packages, table[at]);
        if (auto kept = added.TryPushBack(asset); !kept) {
            return kept;
        }

        if (auto kept = read.TryPushBack(asset); !asset.IsNull() && !kept) {
            return kept;
        }
    }

    if (auto held = drawing.Value()->Hold(prepared, added.View(), textures_, args_.bundles);
        !held) {
        drawing.Value()->Release(textures_, args_.bundles);
        return held;
    }

    entry.drawing = Move(drawing.Value());
    entry.stage = Stage::Preparing;
    return Result<void>::Success();
}

bool MaterialNodeBakery::Advance(Entry& entry) noexcept {
    if (entry.request != 0) {
        return Collect(entry);
    }

    const MaterialNodeShaderState shaders = args_.bundles.StateOf(*entry.drawing->preview.bundle);
    if (shaders == MaterialNodeShaderState::Failed || shaders == MaterialNodeShaderState::Stopped) {
        MaterialShaderReport report(allocator_);
        const auto read = ReadMaterialShaderReport(
            args_.bundles.Table(), entry.drawing->preview.bundle->source.View(), {}, report);
        FailWith(entry, read && !report.errors.IsEmpty() ? report.errors[0].message.View()
                                                         : ShaderMessage);
        return true;
    }

    const MaterialNodeTextureState textures = entry.drawing->TextureState(textures_);
    if (textures == MaterialNodeTextureState::Failed) {
        FailWith(entry, TextureMessage);
        return true;
    }

    if (shaders == MaterialNodeShaderState::Waiting ||
        textures == MaterialNodeTextureState::Waiting) {
        return false;
    }

    if (!entry.brush) {
        auto brush = entry.drawing->MakeBrush(allocator_, args_.renderer, textures_, true);
        if (!brush) {
            Fail(entry, brush.Error());
            return true;
        }

        entry.brush = Move(brush.Value());
    }

    auto request =
        args_.renderer.RequestMaterialValues(entry.brush->Id(), entry.width, entry.height);
    if (!request) {
        Fail(entry, request.Error());
        return true;
    }

    entry.request = request.Value();
    entry.stage = Stage::Reading;
    return false;
}

bool MaterialNodeBakery::Collect(Entry& entry) noexcept {
    auto taken = args_.renderer.TakeMaterialValues(entry.request, entry.colors);
    if (!taken && taken.Error() == ErrorCode::NotReady) {
        return false;
    }

    entry.request = 0;
    if (!taken) {
        // 렌더러가 새 셰이더를 아직 받지 않았다. 다음 프레임에 다시 한다.
        if (taken.Error() == ErrorCode::DependencyFailed && ++entry.attempts < MaxBakeAttempts) {
            entry.stage = Stage::Preparing;
            return false;
        }

        Fail(entry, taken.Error());
        return true;
    }

    if (IsDirection(entry.attribute.View())) {
        for (LinearColor& color : entry.colors) {
            color = EncodeDirection(color);
        }
    }

    ReleaseWork(entry);
    entry.stage = Stage::Done;
    return true;
}

void MaterialNodeBakery::Fail(Entry& entry, ErrorCode error) noexcept {
    Log::Warning(LogEditorMaterial, "The material {Asset} could not be baked ({Error})",
                 entry.asset, ErrorCodeName(error));
    ReleaseWork(entry);
    entry.colors.Clear();
    entry.error = error;
    entry.stage = Stage::Failed;
}

void MaterialNodeBakery::FailWith(Entry& entry, StringView problem) noexcept {
    ReleaseWork(entry);
    entry.error = ErrorCode::Unsupported;
    entry.stage = Stage::Failed;
    if (!entry.problem.TryAssign(problem)) {
        entry.problem.Clear();
    }
}

void MaterialNodeBakery::ReleaseWork(Entry& entry) noexcept {
    if (entry.request != 0) {
        args_.renderer.CancelMaterialValues(entry.request);
        entry.request = 0;
    }

    // 브러시가 텍스처를 쓰므로 먼저 놓는다.
    entry.brush.Reset();
    if (entry.drawing) {
        entry.drawing->Release(textures_, args_.bundles);
        entry.drawing.Reset();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
