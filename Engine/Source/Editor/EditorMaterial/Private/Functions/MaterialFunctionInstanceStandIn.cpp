#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionInstanceStandIn.h"

#include "MaterialFunctionOutputs.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <ContentHashing/DeriveGuid.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialFunctionChain.h>
#include <MaterialCook/MaterialFunctionInstancePreview.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 임시 인스턴스의 id를 만드는 값이다. 화면에 보이는 사본의 id와 달라야 함께 있을 수 있다.
constexpr StringView OwnStandInDomain = "rocks.material-function-instance-stand-in";
constexpr StringView ParentsStandInDomain = "rocks.material-function-instance-stand-in-parents";

// object가 든 패키지의 id다. 적용한 판의 임시 패키지여도 된다.
Result<AssetId> PackageIdOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle object) noexcept {
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Result<AssetId>::Failure(outermost.Error());
    }

    auto lease = registry.Resolve<Package>(access, outermost.Value());
    auto package = lease ? lease.Value().Get() : Result<Package*>::Failure(lease.Error());
    return package ? Result<AssetId>::Success(package.Value()->Id())
                   : Result<AssetId>::Failure(package.Error());
}

Result<AssetId> PreviewMeshOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle instance) noexcept {
    auto lease = registry.Resolve<MaterialFunctionInstance>(access, instance);
    auto source =
        lease ? lease.Value().Get() : Result<MaterialFunctionInstance*>::Failure(lease.Error());
    return source ? Result<AssetId>::Success(source.Value()->preview.mesh.assetId)
                  : Result<AssetId>::Failure(source.Error());
}

} // namespace

Result<ObjectHandle>
MaterialFunctionInstanceStandIn::ChainReader::OpenApplied(AssetId asset) noexcept {
    return asset == owner_.functionAsset_ ? Result<ObjectHandle>::Success(ObjectHandle{})
                                          : owner_.sources_.applied->OpenApplied(asset);
}

EditorPackageStamp
MaterialFunctionInstanceStandIn::ChainReader::StampApplied(AssetId asset) const noexcept {
    return owner_.sources_.applied->StampApplied(asset);
}

MaterialFunctionInstanceStandIn::MaterialFunctionInstanceStandIn(Allocator& allocator,
                                                                 const Sources& sources) noexcept
    : sources_(sources), reader_(*this), material_(sources.packages), parents_(sources.packages),
      own_(sources.packages), outputs_(allocator), assets_(allocator) {
}

MaterialFunctionInstanceStandIn::~MaterialFunctionInstanceStandIn() noexcept = default;

Result<ObjectHandle> MaterialFunctionInstanceStandIn::Refresh() noexcept {
    using Out = Result<ObjectHandle>;
    EditorPackageSet& packages = sources_.packages;
    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, sources_.applied, sources_.asset);
    const MaterialCookGatherContext gather{.registry = &packages.Registry(),
                                           .access = packages.Access(),
                                           .opener = &opener,
                                           .nodes = &sources_.catalog.Nodes()};
    MaterialFunctionChain chain;
    Result<void> done = ReadMaterialFunctionChain(gather, sources_.instance, chain);
    // 읽지 못했어도 고치면 다시 읽을 수 있게, 읽은 데까지는 기억한다.
    if (auto noted = NoteChain(chain); !noted) {
        return Out::Failure(noted.Error());
    }

    if (done && !function_.IsNull()) {
        done = FillFunction(gather);
    }

    if (done) {
        const Span<const ObjectHandle> all = chain.Instances();
        done = FillParents(gather, all.Slice(1, all.Size() - 1));
    }

    if (done) {
        done = FillOwn(gather);
    }

    return done ? Out::Success(own_.Object()) : Out::Failure(done.Error());
}

Result<ObjectHandle> MaterialFunctionInstanceStandIn::RefreshValues() noexcept {
    if (own_.Object().IsNull()) {
        return Refresh();
    }

    EditorPackageSet& packages = sources_.packages;
    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, sources_.applied, sources_.asset);
    const MaterialCookGatherContext gather{.registry = &packages.Registry(),
                                           .access = packages.Access(),
                                           .opener = &opener,
                                           .nodes = &sources_.catalog.Nodes()};
    auto filled = FillOwn(gather);
    return filled ? Result<ObjectHandle>::Success(own_.Object())
                  : Result<ObjectHandle>::Failure(filled.Error());
}

Result<void>
MaterialFunctionInstanceStandIn::NoteChain(const MaterialFunctionChain& chain) noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    assets_.Clear();
    inheritedMesh_ = {};
    function_ = {};
    outputs_.Clear();
    usage_.Reset();
    for (usize index = 1; index < chain.count; ++index) {
        auto id = PackageIdOf(registry, access, chain.instances[index]);
        auto mesh = PreviewMeshOf(registry, access, chain.instances[index]);
        if (!id || !mesh) {
            return Result<void>::Failure(id ? mesh.Error() : id.Error());
        }

        if (inheritedMesh_.IsNull()) {
            inheritedMesh_ = mesh.Value();
        }

        if (auto kept = assets_.TryPushBack(id.Value()); !kept) {
            return kept;
        }
    }

    if (chain.function.IsNull()) {
        return Result<void>::Success();
    }

    auto id = PackageIdOf(registry, access, chain.function);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    if (auto kept = assets_.TryPushBack(id.Value()); !kept) {
        return kept;
    }

    auto lease = registry.Resolve<MaterialFunction>(access, chain.function);
    auto function = lease ? lease.Value().Get() : Result<MaterialFunction*>::Failure(lease.Error());
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    // 다른 함수면 앞 함수의 id로 만든 임시 머티리얼을 쓸 수 없다.
    if (!(functionAsset_ == id.Value())) {
        if (auto discarded = DiscardAll(); !discarded) {
            return discarded;
        }

        functionAsset_ = id.Value();
    }

    if (auto listed = ListMaterialFunctionOutputs(function.Value()->graph, function.Value()->layout,
                                                  *registry.Names(), outputs_);
        !listed) {
        return listed;
    }

    function_ = chain.function;
    usage_ = function.Value()->usage;
    return Result<void>::Success();
}

Result<void>
MaterialFunctionInstanceStandIn::FillFunction(const MaterialCookGatherContext& gather) noexcept {
    if (material_.Object().IsNull()) {
        if (auto made = material_.Make(functionAsset_, GeneratedType<Material>::Id()); !made) {
            return made;
        }
    }

    return BuildFunctionPreviewMaterial(gather, function_, material_.Object());
}

Result<void>
MaterialFunctionInstanceStandIn::FillParents(const MaterialCookGatherContext& gather,
                                             Span<const ObjectHandle> parents) noexcept {
    const ObjectHandle material = function_.IsNull() ? ObjectHandle{} : material_.Object();
    if (parents.IsEmpty()) {
        ownParent_ = material;
        return Result<void>::Success();
    }

    if (parents_.Object().IsNull()) {
        const AssetId id{DeriveGuid(ParentsStandInDomain, sources_.asset.value, Guid{})};
        if (auto made = parents_.Make(id, GeneratedType<MaterialInstance>::Id()); !made) {
            return made;
        }
    }

    ownParent_ = parents_.Object();
    return Fill(gather, parents_.Object(), parents, material);
}

Result<void>
MaterialFunctionInstanceStandIn::FillOwn(const MaterialCookGatherContext& gather) noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    if (own_.Object().IsNull()) {
        const AssetId id{DeriveGuid(OwnStandInDomain, sources_.asset.value, Guid{})};
        if (auto made = own_.Make(id, GeneratedType<MaterialInstance>::Id()); !made) {
            return made;
        }
    }

    const Span<const ObjectHandle> instances(&sources_.instance, 1);
    if (auto filled = Fill(gather, own_.Object(), instances, ownParent_); !filled) {
        return filled;
    }

    const auto mesh = PreviewMeshOf(registry, access, sources_.instance);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    auto lease = registry.ResolveForWrite<MaterialInstance>(access, own_.Object());
    auto own = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
    if (!own) {
        return Result<void>::Failure(own.Error());
    }

    own.Value()->preview.mesh.assetId = mesh.Value().IsNull() ? inheritedMesh_ : mesh.Value();
    return Result<void>::Success();
}

Result<void> MaterialFunctionInstanceStandIn::Fill(const MaterialCookGatherContext& gather,
                                                   ObjectHandle target,
                                                   Span<const ObjectHandle> instances,
                                                   ObjectHandle parent) noexcept {
    if (!parent.IsNull()) {
        return BuildFunctionInstancePreview(
            gather, {.instances = instances, .parent = parent, .root = functionAsset_}, target);
    }

    ObjectRegistry& registry = *gather.registry;
    {
        auto lease = registry.ResolveForWrite<MaterialInstance>(gather.access, target);
        auto made = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto set =
                registry.SetReference(gather.access, target, made.Value()->parent, ObjectHandle{});
            !set) {
            return set;
        }
    }

    auto cleared = RemoveUnknownParameterOverrides(registry, gather.access, target, {});
    return cleared ? Result<void>::Success() : Result<void>::Failure(cleared.Error());
}

Result<void> MaterialFunctionInstanceStandIn::DiscardAll() noexcept {
    MaterialTemporaryAsset* const order[] = {&own_, &parents_, &material_};
    for (MaterialTemporaryAsset* asset : order) {
        if (auto discarded = asset->Discard(); !discarded) {
            return discarded;
        }
    }

    ownParent_ = {};
    functionAsset_ = {};
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
