#include "MaterialCookLog.h"

#include <Base/Compiler.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAtlas/ColorCurveAtlas.generated.h>
#include <CurveAtlas/ColorCurveAtlas.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialGraphReferences.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/ParameterCollectionFlatten.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <MaterialCompiler/MaterialColorCurveSnapshot.h>
#include <MaterialCompiler/MaterialCurveAtlasSnapshot.h>
#include <MaterialCompiler/MaterialGraphSnapshot.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialAggregate.h>
#include <Material/MaterialAggregateAttribute.generated.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialFunctionChain.h>
#include <MaterialCook/ReadMaterialTextureFacts.h>
#include <NodeGraph/GraphClone.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

// 번역 입력 모으기다(Docs/Design/MaterialSystem 12.8절 MS3c).
namespace rocks {

using material::MaterialAssetReferenceRole;

// 소유한 그래프 snapshot이다(함수·머티리얼).
struct MaterialCookSources::OwnedGraph {
    explicit OwnedGraph(Allocator& allocator) noexcept
        : name(allocator), document(allocator), overrides(allocator), callPaths(allocator) {
    }

    bool material = false;
    String name;
    nodegraph::GraphDocument document;
    // 함수 인스턴스 사슬의 override 테이블과 그 callPath 저장이다(12.9절 MS6c 1항 — 항목의
    // callPath는 callPaths 원소를 빌린다, 원소 버퍼는 바깥 배열이 옮겨져도 그대로다).
    Array<material::MaterialFunctionParameterOverride> overrides;
    Array<Array<Guid>> callPaths;
    material::MaterialGraphSnapshot snapshot;
};

// 소유한 색 커브다.
struct MaterialCookSources::OwnedCurve {
    explicit OwnedCurve(Allocator& allocator) noexcept
        : r(allocator), g(allocator), b(allocator), a(allocator) {
    }

    Guid asset;
    TangentCurve r;
    TangentCurve g;
    TangentCurve b;
    TangentCurve a;
    material::MaterialColorCurveSnapshot snapshot;
};

// 소유한 atlas 행 목록이다.
struct MaterialCookSources::OwnedAtlas {
    explicit OwnedAtlas(Allocator& allocator) noexcept : rows(allocator) {
    }

    Guid asset;
    Array<Guid> rows;
    material::MaterialCurveAtlasSnapshot snapshot;
};

// 소유한 컬렉션 layout 항목이다.
struct MaterialCookSources::OwnedCollection {
    explicit OwnedCollection(Allocator& allocator) noexcept
        : entries(allocator), values(allocator) {
    }

    Guid asset;
    Array<material::MaterialCollectionEntry> entries;
    // 자리 순 기본값이다. 크기가 layout의 float4 수다.
    Array<Vec4> values;
};

// 소유한 글꼴의 페이지 목록이다.
struct MaterialCookSources::OwnedFont {
    explicit OwnedFont(Allocator& allocator) noexcept : pages(allocator) {
    }

    Array<Guid> pages;
};

// 소유한 사용자 aggregate다(칸 이름은 text 한 버퍼에 이어 담고 snapshot이 빌린다).
struct MaterialCookSources::OwnedAggregate {
    explicit OwnedAggregate(Allocator& allocator) noexcept
        : name(allocator), text(allocator), attributes(allocator) {
    }

    Guid asset;
    String name;
    String text;
    Array<material::MaterialAggregateSnapshotAttribute> attributes;
    material::MaterialAggregateSnapshot snapshot;
};

namespace {

// 참조 사슬(컬렉션의 base) 깊이 상한이다(순환 방어 — 정상 사슬은 몇 단계다).
// 넘으면 그 참조는 열지 못한 것으로 둔다(번역이 진단한다).
constexpr uint32 MaxReferenceChain = 64;

bool ReferenceLess(const MaterialCookReference& left, const MaterialCookReference& right) noexcept {
    if (left.role != right.role) {
        return static_cast<uint8>(left.role) < static_cast<uint8>(right.role);
    }

    if (!(left.asset == right.asset)) {
        return GuidLess(left.asset.value, right.asset.value);
    }

    return left.page < right.page;
}

// 사실을 에셋 순으로 늘어놓는다.
template <typename Facts>
void SortFactsByAsset(Array<Facts>& facts) noexcept {
    for (usize index = 1; index < facts.Size(); ++index) {
        for (usize at = index; at > 0 && GuidLess(facts[at].asset, facts[at - 1].asset); --at) {
            const Facts swap = facts[at];
            facts[at] = facts[at - 1];
            facts[at - 1] = swap;
        }
    }
}

// 대표 에셋 handle의 패키지 AssetId다(null이면 null). 오류: Registry 조회 오류.
Result<AssetId> AssetOfObject(const MaterialCookGatherContext& context,
                              ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return Result<AssetId>::Success(AssetId{});
    }

    auto outermost = context.registry->GetOutermost(context.access, object);
    if (!outermost) {
        return Result<AssetId>::Failure(outermost.Error());
    }

    auto package = context.registry->Resolve<Package>(context.access, outermost.Value());
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    auto pointer = package.Value().Get();
    if (!pointer) {
        return Result<AssetId>::Failure(pointer.Error());
    }

    return Result<AssetId>::Success(pointer.Value()->Id());
}

} // namespace

MaterialCookSources::MaterialCookSources(Allocator& allocator) noexcept
    : allocator_(&allocator), graphs_(allocator), curves_(allocator), atlases_(allocator),
      ownedCollections_(allocator), aggregates_(allocator), ownedFonts_(allocator),
      textures_(allocator), sparseVolumeTextures_(allocator), virtualTextures_(allocator),
      fonts_(allocator), collections_(allocator), references_(allocator), bases_(allocator) {
}

MaterialCookSources::~MaterialCookSources() = default;

void MaterialCookSources::Clear() noexcept {
    graphs_.Clear();
    curves_.Clear();
    atlases_.Clear();
    ownedCollections_.Clear();
    aggregates_.Clear();
    ownedFonts_.Clear();
    textures_.Clear();
    sparseVolumeTextures_.Clear();
    virtualTextures_.Clear();
    fonts_.Clear();
    collections_.Clear();
    references_.Clear();
    bases_.Clear();
}

Result<void> MaterialCookSources::Gather(const MaterialCookGatherContext& context,
                                         const nodegraph::GraphDocument& root,
                                         Span<const MaterialCookReference> extra) noexcept {
    // opener가 없으면 참조를 열 수 없다(열린 패키지만으로 모으면 참조 동기화가 필드를 지운다).
    if (context.registry == nullptr || context.registry->Names() == nullptr ||
        context.opener == nullptr || context.nodes == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Clear();
    Array<MaterialCookReference> pending(*allocator_);
    {
        Array<MaterialGraphReference> found(*allocator_);
        if (auto collected = CollectMaterialGraphReferences(
                *context.nodes, *context.registry->Names(), root, found);
            !collected) {
            return collected;
        }

        for (const MaterialGraphReference& item : found) {
            if (auto pushed = pending.TryPushBack(
                    MaterialCookReference{item.role, item.asset, {}, item.page});
                !pushed) {
                return pushed;
            }
        }

        // 그래프 밖 참조(인스턴스 유효 레이어 스택의 함수 — 12.10절 MS7a 4항)다.
        if (auto appended = pending.TryAppend(extra); !appended) {
            return appended;
        }
    }

    // 닫힘을 연다(깊이 우선 — 같은 (역할, AssetId, 글꼴 페이지)는 한 번).
    while (!pending.IsEmpty()) {
        auto popped = pending.TryPopBack();
        if (!popped) {
            return Result<void>::Failure(popped.Error());
        }

        MaterialCookReference reference = popped.Value();
        bool seen = false;
        for (const MaterialCookReference& existing : references_) {
            seen = seen || (existing.role == reference.role && existing.asset == reference.asset &&
                            existing.page == reference.page);
        }

        if (seen) {
            continue;
        }

        if (auto visited = Visit(context, reference, pending); !visited) {
            return visited;
        }

        if (auto pushed = references_.TryPushBack(reference); !pushed) {
            return pushed;
        }
    }

    // 결정적 순서다(번역 키·참조 동기화가 쓴다).
    for (usize index = 1; index < references_.Size(); ++index) {
        for (usize at = index; at > 0 && ReferenceLess(references_[at], references_[at - 1]);
             --at) {
            const MaterialCookReference swap = references_[at];
            references_[at] = references_[at - 1];
            references_[at - 1] = swap;
        }
    }

    SortFactsByAsset(textures_);
    SortFactsByAsset(sparseVolumeTextures_);
    SortFactsByAsset(virtualTextures_);
    SortFactsByAsset(fonts_);
    for (usize index = 1; index < ownedCollections_.Size(); ++index) {
        for (usize at = index;
             at > 0 && GuidLess(ownedCollections_[at]->asset, ownedCollections_[at - 1]->asset);
             --at) {
            UniquePtr<OwnedCollection> swap = Move(ownedCollections_[at]);
            ownedCollections_[at] = Move(ownedCollections_[at - 1]);
            ownedCollections_[at - 1] = Move(swap);
        }
    }

    for (const UniquePtr<OwnedCollection>& owned : ownedCollections_) {
        if (auto pushed = collections_.TryPushBack(material::MaterialCollectionLayout{
                owned->asset, owned->entries.View(), static_cast<uint32>(owned->values.Size())});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialCookSources::Visit(const MaterialCookGatherContext& context,
                                        MaterialCookReference& reference,
                                        Array<MaterialCookReference>& pending) noexcept {
    AssetDiagnostic failure;
    auto package = context.opener->Open(reference.asset, &failure);
    if (!package) {
        // 열지 못한 참조는 없는 에셋이다(번역이 진단한다).
        return package.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(package.Error())
                                                         : Result<void>::Success();
    }

    auto object = context.registry->FindChild(context.access, package.Value(), "");
    if (!object) {
        return object.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(object.Error())
                                                        : Result<void>::Success();
    }

    auto type = context.registry->AcquireType(context.access, object.Value());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const Guid asset = reference.asset.value;
    switch (reference.role) {
    case MaterialAssetReferenceRole::Function:
        if (!type.Value().IsA(TypeIdOf<MaterialFunctionBase>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddGraph(context, asset, object.Value(), false, pending);
    case MaterialAssetReferenceRole::Material:
        if (!type.Value().IsA(TypeIdOf<Material>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddGraph(context, asset, object.Value(), true, pending);
    case MaterialAssetReferenceRole::ColorCurve:
        if (!type.Value().IsA(TypeIdOf<ColorCurveAsset>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddCurve(context, asset, object.Value());
    case MaterialAssetReferenceRole::CurveAtlas:
        if (!type.Value().IsA(TypeIdOf<ColorCurveAtlas>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddAtlas(context, asset, object.Value());
    case MaterialAssetReferenceRole::Texture:
        if (!type.Value().IsA(TypeIdOf<Texture>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddTexture(context, asset, object.Value());
    case MaterialAssetReferenceRole::Collection:
        if (!type.Value().IsA(TypeIdOf<ParameterCollection>())) {
            return Result<void>::Success();
        }

        return AddCollection(context, asset, object.Value(), reference);
    case MaterialAssetReferenceRole::Aggregate:
        if (!type.Value().IsA(TypeIdOf<MaterialAggregate>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddAggregate(context, asset, object.Value(), pending);
    case MaterialAssetReferenceRole::SubsurfaceProfile:
        // profile 내용은 번역에 들지 않는다(IR은 asset id만 — 행은 등록이 정한다,
        // Renderer 32.6.5절).
        if (!type.Value().IsA(TypeIdOf<SubsurfaceProfile>())) {
            // 테이블에 넣지 않으므로 쿠킹이 "not in the material's subsurface profiles"로 실패한다
            // — 원인(클래스 불일치)을 먼저 남긴다.
            Log::Warning(LogMaterialCook,
                         "Subsurface profile reference {Asset} is not a SubsurfaceProfile asset",
                         reference.asset);
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return Result<void>::Success();
    case MaterialAssetReferenceRole::ToonProfile:
        // 규칙은 SubsurfaceProfile과 같다(ToonShading 4.2절).
        if (!type.Value().IsA(TypeIdOf<ToonProfile>())) {
            Log::Warning(LogMaterialCook,
                         "Toon profile reference {Asset} is not a ToonProfile asset",
                         reference.asset);
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return Result<void>::Success();
    case MaterialAssetReferenceRole::SpecularProfile:
        // 규칙은 SubsurfaceProfile과 같다(LayeredSurface 12.3절).
        if (!type.Value().IsA(TypeIdOf<SpecularProfile>())) {
            Log::Warning(LogMaterialCook,
                         "Specular profile reference {Asset} is not a SpecularProfile asset",
                         reference.asset);
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return Result<void>::Success();
    case MaterialAssetReferenceRole::SparseVolumeTexture:
        // SparseVolumeTexture 파생이 아니면 테이블에 넣지 않는다(Texture 역할과 같다 — 6.14절 1항).
        if (!type.Value().IsA(TypeIdOf<SparseVolumeTexture>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddSparseVolumeTexture(context, asset, object.Value());
    case MaterialAssetReferenceRole::VirtualTexture:
        // 다른 클래스면 테이블에 넣지 않는다(Texture 역할과 같다). 번역이 그 노드에서 진단한다.
        if (!type.Value().IsA(TypeIdOf<RuntimeVirtualTexture>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddVirtualTexture(context, asset, object.Value());
    case MaterialAssetReferenceRole::Font:
        // 다른 클래스면 사실이 없다. 번역이 그 노드에서 진단한다.
        if (!type.Value().IsA(TypeIdOf<Font>())) {
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return AddFont(context, reference, pending);
    case MaterialAssetReferenceRole::PhysicalMaterial:
        // 번역은 내용을 읽지 않는다. object가 없는 것은 출력마다의 물리 재질을 주는 노드에서 번역이
        // 진단한다(HasPhysicalMaterial). 지형의 출력은 목록을 주지 않으므로 여기서 알린다.
        if (!type.Value().IsA(TypeIdOf<PhysicalMaterial>())) {
            Log::Warning(LogMaterialCook,
                         "Physical material reference {Asset} is not a PhysicalMaterial asset",
                         reference.asset);
            return Result<void>::Success();
        }

        reference.object = object.Value();
        return Result<void>::Success();
    case MaterialAssetReferenceRole::Opaque:
        // 이 모듈이 모르는 클래스다. 읽는 쪽이 확인한다.
        reference.object = object.Value();
        return Result<void>::Success();
    }

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// override 항목 순서다(parameterId → callPath 사전 순, 앞이 같으면 짧은 쪽 → 종류).
bool OverrideLess(const material::MaterialFunctionParameterOverride& left,
                  const material::MaterialFunctionParameterOverride& right) noexcept {
    if (!(left.parameterId == right.parameterId)) {
        return GuidLess(left.parameterId, right.parameterId);
    }

    const usize common =
        left.callPath.Size() < right.callPath.Size() ? left.callPath.Size() : right.callPath.Size();
    for (usize index = 0; index < common; ++index) {
        if (!(left.callPath[index] == right.callPath[index])) {
            return GuidLess(left.callPath[index], right.callPath[index]);
        }
    }

    if (left.callPath.Size() != right.callPath.Size()) {
        return left.callPath.Size() < right.callPath.Size();
    }

    return static_cast<uint8>(left.type) < static_cast<uint8>(right.type);
}

// 객체가 든 패키지의 AssetId다(찾지 못하면 null).
AssetId PackageOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                  ObjectHandle object) noexcept {
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return AssetId{};
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    auto pointer = package ? package.Value().Get() : Result<Package*>::Failure(package.Error());
    return pointer ? pointer.Value()->Id() : AssetId{};
}

} // namespace
#endif

Result<void>
MaterialCookSources::CollectFunctionOverrides(const MaterialCookGatherContext& context,
                                              Span<const ObjectHandle> instances, OwnedGraph& graph,
                                              Array<MaterialCookReference>& pending) noexcept {
#if !ROCKS_WITH_EDITOR_DATA
    (void)context;
    (void)instances;
    (void)graph;
    (void)pending;
    return Result<void>::Success();
#else
    ObjectRegistry& registry = *context.registry;
    // (key, type)가 아직 없으면 넣는다(부른 인스턴스 → 부모 순이라 처음 것이 가장 가깝다).
    const auto add = [&](const material::ParameterKey& key, material::MaterialParameterType type,
                         const double* values, usize count, Guid texture,
                         int32 fontPage = 0) noexcept {
        const Span<const Guid> path = key.scope.callPath.View();
        if (material::FindMaterialFunctionParameterOverride(graph.overrides.View(), key.parameterId,
                                                            path, type) != nullptr) {
            return Result<void>::Success();
        }

        Array<Guid> owned(*allocator_);
        if (auto copied = owned.TryAppend(path); !copied) {
            return copied;
        }

        if (auto pushed = graph.callPaths.TryPushBack(Move(owned)); !pushed) {
            return pushed;
        }

        material::MaterialFunctionParameterOverride entry;
        entry.parameterId = key.parameterId;
        entry.callPath = graph.callPaths[graph.callPaths.Size() - 1].View();
        entry.type = type;
        for (usize index = 0; index < count; ++index) {
            entry.values[index] = values[index];
        }

        entry.texture = texture;
        entry.fontPage = fontPage;
        usize at = graph.overrides.Size();
        while (at > 0 && OverrideLess(entry, graph.overrides[at - 1])) {
            --at;
        }

        return graph.overrides.TryInsert(entry, at);
    };

    for (const ObjectHandle handle : instances) {
        auto lease = registry.Resolve<MaterialFunctionInstance>(context.access, handle);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const MaterialFunctionInstance& instance = *value.Value();
        using material::MaterialParameterType;
        // 한 인스턴스 안의 같은 키는 처음 것이 이긴다(add가 이미 있으면 넘긴다).
        for (const auto& item : instance.scalarOverrides) {
            const double values[] = {static_cast<double>(item.value)};
            if (auto added = add(item.key, MaterialParameterType::Scalar, values, 1, Guid{});
                !added) {
                return added;
            }
        }

        for (const auto& item : instance.vectorOverrides) {
            const double values[] = {item.value.r, item.value.g, item.value.b, item.value.a};
            if (auto added = add(item.key, MaterialParameterType::Vector, values, 4, Guid{});
                !added) {
                return added;
            }
        }

        for (const auto& item : instance.doubleVectorOverrides) {
            const double values[] = {item.x, item.y, item.z, item.w};
            if (auto added = add(item.key, MaterialParameterType::DoubleVector, values, 4, Guid{});
                !added) {
                return added;
            }
        }

        for (const auto& item : instance.staticSwitchOverrides) {
            const double values[] = {item.value ? 1.0 : 0.0};
            if (auto added = add(item.key, MaterialParameterType::StaticSwitch, values, 1, Guid{});
                !added) {
                return added;
            }
        }

        for (const auto& item : instance.staticComponentMaskOverrides) {
            const double values[] = {item.r ? 1.0 : 0.0, item.g ? 1.0 : 0.0, item.b ? 1.0 : 0.0,
                                     item.a ? 1.0 : 0.0};
            if (auto added =
                    add(item.key, MaterialParameterType::StaticComponentMask, values, 4, Guid{});
                !added) {
                return added;
            }
        }

        // 값이 없는 텍스처 override는 건너뛴다(UE IsValid — 부모 값으로 내려간다). 대상은 Texture
        // 역할 참조로 연다(쿠킹 참조 동기화가 머티리얼 referencedTextures에 넣는다).
        for (usize at = 0; at < instance.textureOverrides.Size(); ++at) {
            const TextureParameterOverride& item = instance.textureOverrides[at];
            if (item.value.Handle().IsNull()) {
                continue;
            }

            const AssetId texture = PackageOf(registry, context.access, item.value.Handle());
            if (texture == AssetId{}) {
                Log::Warning(LogMaterialCook,
                             "Material function instance {Asset}: the texture override of "
                             "parameter {Parameter} has no package; it is not applied",
                             instance.Id(), item.key.parameterId);
                continue;
            }

            if (auto added =
                    add(item.key, MaterialParameterType::Texture, nullptr, 0, texture.value);
                !added) {
                return added;
            }

            if (auto pushed = pending.TryPushBack(MaterialCookReference{
                    material::MaterialAssetReferenceRole::Texture, texture, {}});
                !pushed) {
                return pushed;
            }
        }

        // SVT override도 같은 규칙이다(6.14절 3항 — 대상은 SparseVolumeTexture 역할 참조로 열어
        // 머티리얼 referencedSparseVolumeTextures에 넣는다).
        for (usize at = 0; at < instance.sparseVolumeTextureOverrides.Size(); ++at) {
            const SparseVolumeTextureParameterOverride& item =
                instance.sparseVolumeTextureOverrides[at];
            if (item.value.Handle().IsNull()) {
                continue;
            }

            const AssetId volume = PackageOf(registry, context.access, item.value.Handle());
            if (volume == AssetId{}) {
                Log::Warning(LogMaterialCook,
                             "Material function instance {Asset}: the sparse volume texture "
                             "override of parameter {Parameter} has no package; it is not applied",
                             instance.Id(), item.key.parameterId);
                continue;
            }

            if (auto added = add(item.key, MaterialParameterType::SparseVolumeTexture, nullptr, 0,
                                 volume.value);
                !added) {
                return added;
            }

            if (auto pushed = pending.TryPushBack(MaterialCookReference{
                    material::MaterialAssetReferenceRole::SparseVolumeTexture, volume, {}});
                !pushed) {
                return pushed;
            }
        }

        // 가상 텍스처 override도 같은 규칙이다(VirtualTexture 7.5절 4).
        for (usize at = 0; at < instance.virtualTextureOverrides.Size(); ++at) {
            const RuntimeVirtualTextureParameterOverride& item =
                instance.virtualTextureOverrides[at];
            if (item.value.Handle().IsNull()) {
                continue;
            }

            const AssetId texture = PackageOf(registry, context.access, item.value.Handle());
            if (texture == AssetId{}) {
                Log::Warning(LogMaterialCook,
                             "Material function instance {Asset}: the virtual texture override of "
                             "parameter {Parameter} has no package; it is not applied",
                             instance.Id(), item.key.parameterId);
                continue;
            }

            if (auto added = add(item.key, MaterialParameterType::RuntimeVirtualTexture, nullptr, 0,
                                 texture.value);
                !added) {
                return added;
            }

            if (auto pushed = pending.TryPushBack(MaterialCookReference{
                    material::MaterialAssetReferenceRole::VirtualTexture, texture, {}});
                !pushed) {
                return pushed;
            }
        }

        // 글꼴 override는 글꼴과 페이지 번호를 그대로 넘긴다. 쓸 수 없는 번호는 그 노드를 번역할 때
        // 진단한다(닿지 않는 노드의 값이 쿠킹을 막지 않는다 — 6.15절 3항).
        for (usize at = 0; at < instance.fontOverrides.Size(); ++at) {
            const FontParameterOverride& item = instance.fontOverrides[at];
            if (item.font.Handle().IsNull()) {
                continue;
            }

            const AssetId font = PackageOf(registry, context.access, item.font.Handle());
            if (font == AssetId{}) {
                Log::Warning(LogMaterialCook,
                             "Material function instance {Asset}: the font override of parameter "
                             "{Parameter} has no package; it is not applied",
                             instance.Id(), item.key.parameterId);
                continue;
            }

            if (auto added =
                    add(item.key, MaterialParameterType::Font, nullptr, 0, font.value, item.page);
                !added) {
                return added;
            }

            if (auto pushed = pending.TryPushBack(MaterialCookReference{
                    material::MaterialAssetReferenceRole::Font, font, {}, item.page});
                !pushed) {
                return pushed;
            }
        }

        // 아직 적용하지 않는 종류다(조용히 버리지 않는다 — MS6a와 같은 대기 종류).
        const struct {
            usize count;
            StringView kind;
        } pendingKinds[] = {{instance.textureCollectionOverrides.Size(), "texture collection"},
                            {instance.collectionOverrides.Size(), "parameter collection"},
                            {instance.staticEnumOverrides.Size(), "static enum"}};
        for (const auto& kind : pendingKinds) {
            if (kind.count != 0) {
                Log::Warning(
                    LogMaterialCook,
                    "Material function instance {Asset} overrides {Count} {Kind} "
                    "parameters, which are not applied yet; the function defaults are used",
                    instance.Id(), static_cast<uint64>(kind.count), kind.kind);
            }
        }
    }

    return Result<void>::Success();
#endif
}

Result<void> MaterialCookSources::AddGraph(const MaterialCookGatherContext& context, Guid asset,
                                           ObjectHandle object, bool material,
                                           Array<MaterialCookReference>& pending) noexcept {
    ObjectRegistry& registry = *context.registry;
    // 함수 인스턴스는 기반 함수 그래프와 사슬의 override 테이블이다(12.9절 MS6c 1항).
    ObjectHandle source = object;
    MaterialFunctionChain chain;
    if (!material) {
        const Result<void> read = ReadMaterialFunctionChain(context, object, chain);
        if (!read && read.Error() != ErrorCode::CorruptData) {
            return Result<void>::Failure(read.Error());
        }

        // 부모와 기반 함수다. 자기 자신은 참조 선언에 있다.
        for (usize index = 1; index < chain.count; ++index) {
            if (auto added = AddBase(context, chain.instances[index]); !added) {
                return added;
            }
        }

        if (!read) {
            // 기반 함수가 없다(번역이 Unavailable로 진단한다 — 모으기도 원인을 남긴다).
            Log::Warning(LogMaterialCook,
                         "Material function instance {Asset}: the parent chain exceeds {Limit} "
                         "steps or loops; the function is not gathered",
                         AssetId{asset}, static_cast<uint64>(MaterialFunctionChain::MaxInstances));
            return Result<void>::Success();
        }

        source = chain.function;
        if (source.IsNull()) {
            return Result<void>::Success();
        }

        if (chain.count != 0) {
            if (auto added = AddBase(context, source); !added) {
                return added;
            }
        }
    }

    auto owned = UniquePtr<OwnedGraph>::TryMake(*allocator_, *allocator_);
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    OwnedGraph& graph = *owned.Value();
    graph.material = material;
    material::MaterialFunctionUsage usage = material::MaterialFunctionUsage::General;
#if ROCKS_WITH_EDITOR_DATA
    if (material) {
        auto borrow = registry.Resolve<Material>(context.access, source);
        auto pointer = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        if (auto cloned = nodegraph::CloneGraphDocument(pointer.Value()->graph, graph.document);
            !cloned) {
            return cloned;
        }
    } else {
        auto borrow = registry.Resolve<MaterialFunction>(context.access, source);
        auto pointer =
            borrow ? borrow.Value().Get() : Result<MaterialFunction*>::Failure(borrow.Error());
        if (!pointer) {
            // 기반이 MaterialFunction이 아니면(다른 파생) 공급하지 않는다.
            return pointer.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(pointer.Error())
                       : Result<void>::Success();
        }

        if (auto cloned = nodegraph::CloneGraphDocument(pointer.Value()->graph, graph.document);
            !cloned) {
            return cloned;
        }

        usage = pointer.Value()->usage;
    }
#endif

    // 진단 접두 이름은 패키지 이름의 마지막 조각이다(UE GetName — 에셋 이름).
    auto package = registry.GetOutermost(context.access, object);
    if (package) {
        String full(*allocator_);
        if (registry.GetName(context.access, package.Value(), full)) {
            const StringView text = full.View();
            usize start = 0;
            for (usize at = 0; at < text.ByteCount(); ++at) {
                start = text.Data()[at] == '/' ? at + 1 : start;
            }

            if (auto assigned =
                    graph.name.TryAssign(StringView(text.Data() + start, text.ByteCount() - start));
                !assigned) {
                return assigned;
            }
        }
    }

    if (auto collected = CollectFunctionOverrides(context, chain.Instances(), graph, pending);
        !collected) {
        return collected;
    }

    graph.snapshot = material::MaterialGraphSnapshot{asset, graph.name.View(),      &graph.document,
                                                     usage, graph.overrides.View(), Guid{}};
#if ROCKS_WITH_EDITOR_DATA
    // 함수 인스턴스면 기반 함수 id다(레이어 scope 파라미터 소유 — 12.10절 MS7a 6항).
    if (chain.count != 0) {
        const AssetId base = PackageOf(registry, context.access, source);
        if (base == AssetId{}) {
            // 레이어 파라미터 키 소유를 정할 수 없다(조용히 인스턴스로 바꾸지 않는다).
            Log::Error(LogMaterialCook,
                       "Material function instance {Asset}: the base function has no package",
                       AssetId{asset});
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        graph.snapshot.baseAsset = base.value;
    }
#endif
    Array<MaterialGraphReference> found(*allocator_);
    if (auto collected = CollectMaterialGraphReferences(*context.nodes, *registry.Names(),
                                                        graph.document, found);
        !collected) {
        return collected;
    }

    for (const MaterialGraphReference& item : found) {
        if (auto pushed =
                pending.TryPushBack(MaterialCookReference{item.role, item.asset, {}, item.page});
            !pushed) {
            return pushed;
        }
    }

    return graphs_.TryPushBack(Move(owned.Value()));
}

Result<void> MaterialCookSources::AddCurve(const MaterialCookGatherContext& context, Guid asset,
                                           ObjectHandle object) noexcept {
    auto borrow = context.registry->Resolve<ColorCurveAsset>(context.access, object);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<ColorCurveAsset*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    auto owned = UniquePtr<OwnedCurve>::TryMake(*allocator_, *allocator_);
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    OwnedCurve& curve = *owned.Value();
    const ColorCurveAsset& source = *pointer.Value();
    curve.asset = asset;
    if (auto copied = curve.r.TryCopyFrom(source.r); !copied) {
        return copied;
    }

    if (auto copied = curve.g.TryCopyFrom(source.g); !copied) {
        return copied;
    }

    if (auto copied = curve.b.TryCopyFrom(source.b); !copied) {
        return copied;
    }

    if (auto copied = curve.a.TryCopyFrom(source.a); !copied) {
        return copied;
    }

    curve.snapshot = material::MaterialColorCurveSnapshot{&curve.r, &curve.g, &curve.b, &curve.a,
                                                          source.Adjustments()};
    return curves_.TryPushBack(Move(owned.Value()));
}

Result<void> MaterialCookSources::AddAggregate(const MaterialCookGatherContext& context, Guid asset,
                                               ObjectHandle object,
                                               Array<MaterialCookReference>& pending) noexcept {
    auto owned = UniquePtr<OwnedAggregate>::TryMake(*allocator_, *allocator_);
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    OwnedAggregate& aggregate = *owned.Value();
    aggregate.asset = asset;
    ObjectRegistry& registry = *context.registry;
    // 진단 이름은 패키지 이름의 마지막 조각이다(UE GetName — 그래프 snapshot과 같다).
    auto package = registry.GetOutermost(context.access, object);
    if (package) {
        String full(*allocator_);
        if (registry.GetName(context.access, package.Value(), full)) {
            const StringView text = full.View();
            usize start = 0;
            for (usize at = 0; at < text.ByteCount(); ++at) {
                start = text.Data()[at] == '/' ? at + 1 : start;
            }

            if (auto assigned = aggregate.name.TryAssign(
                    StringView(text.Data() + start, text.ByteCount() - start));
                !assigned) {
                return assigned;
            }
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    auto borrow = registry.Resolve<MaterialAggregate>(context.access, object);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialAggregate*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    const MaterialAggregate& source = *pointer.Value();
    NamePool& names = *registry.Names();
    // 이름은 한 버퍼에 이어 담고 버퍼가 다 찬 뒤에 view를 만든다(버퍼가 옮겨질 수 있다).
    Array<usize> offsets(*allocator_);
    for (usize index = 0; index < source.attributes.Size(); ++index) {
        const MaterialAggregateAttribute& attribute = source.attributes[index];
        if (auto pushed = offsets.TryPushBack(aggregate.text.View().ByteCount()); !pushed) {
            return pushed;
        }

        if (!attribute.name.IsNone()) {
            auto text = names.Acquire(attribute.name);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            if (auto appended = aggregate.text.TryAppend(text.Value().View()); !appended) {
                return appended;
            }
        }

        material::MaterialAggregateSnapshotAttribute entry;
        entry.type = attribute.type;
        entry.defaultValue[0] = attribute.defaultValue.x;
        entry.defaultValue[1] = attribute.defaultValue.y;
        entry.defaultValue[2] = attribute.defaultValue.z;
        entry.defaultValue[3] = attribute.defaultValue.w;
        if (attribute.type == material::MaterialAggregateAttributeType::Aggregate) {
            auto nested = AssetOfObject(context, attribute.aggregate.Handle());
            if (!nested) {
                return Result<void>::Failure(nested.Error());
            }

            entry.aggregate = nested.Value().value;
            if (!nested.Value().IsNull()) {
                const MaterialCookReference reference{
                    material::MaterialAssetReferenceRole::Aggregate, nested.Value(), {}};
                if (auto pushed = pending.TryPushBack(reference); !pushed) {
                    return pushed;
                }
            }
        }

        if (auto pushed = aggregate.attributes.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    const StringView text = aggregate.text.View();
    for (usize index = 0; index < aggregate.attributes.Size(); ++index) {
        const usize end = index + 1 < offsets.Size() ? offsets[index + 1] : text.ByteCount();
        aggregate.attributes[index].name =
            StringView(text.Data() + offsets[index], end - offsets[index]);
    }
#else
    (void)pending;
#endif

    aggregate.snapshot =
        material::MaterialAggregateSnapshot{aggregate.name.View(), aggregate.attributes.View()};
    return aggregates_.TryPushBack(Move(owned.Value()));
}

Result<void> MaterialCookSources::AddAtlas(const MaterialCookGatherContext& context, Guid asset,
                                           ObjectHandle object) noexcept {
    auto owned = UniquePtr<OwnedAtlas>::TryMake(*allocator_, *allocator_);
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    OwnedAtlas& atlas = *owned.Value();
    atlas.asset = asset;
    {
        auto borrow = context.registry->Resolve<ColorCurveAtlas>(context.access, object);
        auto pointer =
            borrow ? borrow.Value().Get() : Result<ColorCurveAtlas*>::Failure(borrow.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        Array<ObjectHandle> handles(*allocator_);
        for (usize index = 0; index < pointer.Value()->curves.Size(); ++index) {
            if (auto pushed = handles.TryPushBack(pointer.Value()->curves[index]); !pushed) {
                return pushed;
            }
        }

        // 행마다 커브 AssetId다(null 원소는 Guid{} — ColorCurveAtlas::RowOf와 같은 순서).
        for (ObjectHandle handle : handles) {
            auto id = AssetOfObject(context, handle);
            if (!id) {
                return Result<void>::Failure(id.Error());
            }

            if (auto pushed = atlas.rows.TryPushBack(id.Value().value); !pushed) {
                return pushed;
            }
        }
    }

    atlas.snapshot = material::MaterialCurveAtlasSnapshot{atlas.rows.View()};
    if (auto pushed = atlases_.TryPushBack(Move(owned.Value())); !pushed) {
        return pushed;
    }

    // atlas는 샘플하는 2D 텍스처이기도 하다(6.10절 MS2c5).
    return AddTexture(context, asset, object);
}

Result<void> MaterialCookSources::AddTexture(const MaterialCookGatherContext& context, Guid asset,
                                             ObjectHandle object) noexcept {
    for (const material::MaterialTextureFacts& existing : textures_) {
        if (existing.asset == asset) {
            return Result<void>::Success();
        }
    }

    material::MaterialTextureFacts facts;
    auto read = ReadMaterialTextureFacts(*context.registry, context.access, asset, object, facts);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!read.Value()) {
        return Result<void>::Success();
    }

    return textures_.TryPushBack(facts);
}

Result<void> MaterialCookSources::AddSparseVolumeTexture(const MaterialCookGatherContext& context,
                                                         Guid asset, ObjectHandle object) noexcept {
    // 참조 닫힘이 (역할, asset)마다 한 번만 부르므로 겹치지 않는다.
    auto borrow = context.registry->Resolve<SparseVolumeTexture>(context.access, object);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<SparseVolumeTexture*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    material::MaterialSparseVolumeTextureFacts facts;
    facts.asset = asset;
    facts.address[0] = pointer.Value()->addressX;
    facts.address[1] = pointer.Value()->addressY;
    facts.address[2] = pointer.Value()->addressZ;
    return sparseVolumeTextures_.TryPushBack(facts);
}

Result<void> MaterialCookSources::AddVirtualTexture(const MaterialCookGatherContext& context,
                                                    Guid asset, ObjectHandle object) noexcept {
    // 참조 닫힘이 (역할, asset)마다 한 번만 부르므로 겹치지 않는다.
    auto borrow = context.registry->Resolve<RuntimeVirtualTexture>(context.access, object);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<RuntimeVirtualTexture*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return virtualTextures_.TryPushBack(
        material::MaterialVirtualTextureFacts{.asset = asset,
                                              .content = pointer.Value()->content,
                                              .isAdaptive = pointer.Value()->isAdaptive});
}

Result<void> MaterialCookSources::AddFont(const MaterialCookGatherContext& context,
                                          const MaterialCookReference& reference,
                                          Array<MaterialCookReference>& pending) noexcept {
    const Guid asset = reference.asset.value;
    if (FindFont(asset) == nullptr) {
        auto owned = UniquePtr<OwnedFont>::TryMake(*allocator_, *allocator_);
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        material::MaterialFontFacts facts;
        facts.asset = asset;
        Array<ObjectHandle> handles(*allocator_);
        {
            auto borrow = context.registry->Resolve<Font>(context.access, reference.object);
            auto font = borrow ? borrow.Value().Get() : Result<Font*>::Failure(borrow.Error());
            if (!font) {
                return Result<void>::Failure(font.Error());
            }

            facts.isPrebaked = font.Value()->cacheType == FontCacheType::Prebaked;
            if (facts.isPrebaked) {
                if (auto copied = handles.TryAppend(font.Value()->prebaked.pages.View()); !copied) {
                    return copied;
                }
            }
        }

        for (const ObjectHandle handle : handles) {
            auto page = AssetOfObject(context, handle);
            if (!page) {
                return Result<void>::Failure(page.Error());
            }

            if (auto pushed = owned.Value()->pages.TryPushBack(page.Value().value); !pushed) {
                return pushed;
            }
        }

        facts.pages = owned.Value()->pages.View();
        if (auto pushed = ownedFonts_.TryPushBack(Move(owned.Value())); !pushed) {
            return pushed;
        }

        if (auto pushed = fonts_.TryPushBack(facts); !pushed) {
            return pushed;
        }
    }

    // 고른 페이지 하나만 연다. 나머지 페이지는 머티리얼과 무관하다.
    const Guid page = material::MaterialFontPage(*FindFont(asset), reference.page);
    return page == Guid{} ? Result<void>::Success()
                          : pending.TryPushBack(MaterialCookReference{
                                material::MaterialAssetReferenceRole::Texture, AssetId{page}, {}});
}

Result<void> MaterialCookSources::AddBase(const MaterialCookGatherContext& context,
                                          ObjectHandle object) noexcept {
#if !ROCKS_WITH_EDITOR_DATA
    (void)context;
    (void)object;
    return Result<void>::Success();
#else
    const AssetId base = PackageOf(*context.registry, context.access, object);
    if (base == AssetId{}) {
        return Result<void>::Success();
    }

    for (const AssetId& seen : bases_) {
        if (seen == base) {
            return Result<void>::Success();
        }
    }

    return bases_.TryPushBack(base);
#endif
}

Result<void> MaterialCookSources::AddCollectionBases(const MaterialCookGatherContext& context,
                                                     ObjectHandle collection) noexcept {
    ObjectHandle current = collection;
    for (uint32 depth = 0; depth < MaxReferenceChain; ++depth) {
        auto borrow = context.registry->Resolve<ParameterCollection>(context.access, current);
        auto pointer =
            borrow ? borrow.Value().Get() : Result<ParameterCollection*>::Failure(borrow.Error());
        if (!pointer || pointer.Value()->base.Handle().IsNull()) {
            break;
        }

        current = pointer.Value()->base.Handle();
        if (auto added = AddBase(context, current); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialCookSources::AddCollection(const MaterialCookGatherContext& context,
                                                Guid asset, ObjectHandle object,
                                                MaterialCookReference& reference) noexcept {
    if (auto added = AddCollectionBases(context, object); !added) {
        return added;
    }

    // layout은 에셋 쪽 공용 함수가 펼친다. 값은 미리보기만 쓴다(semantic hash 밖).
    FlattenedParameterCollection flat(*allocator_);
    auto flattened = FlattenParameterCollection(*context.registry, context.access, object, flat);
    if (!flattened) {
        // base 순환·너무 깊은 사슬·손상된 참조는 열지 못한 참조다(번역이 컬렉션 없음으로 진단한다).
        if (flattened.Error() == ErrorCode::CorruptData) {
            return Result<void>::Success();
        }

        return flattened;
    }

    auto owned = UniquePtr<OwnedCollection>::TryMake(*allocator_, *allocator_);
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    OwnedCollection& collection = *owned.Value();
    collection.asset = asset;
    if (auto copied = collection.values.TryAppend(flat.vectors.View()); !copied) {
        return copied;
    }

    if (auto copied = collection.entries.TryAppend(flat.entries.View()); !copied) {
        return copied;
    }

    reference.object = object;
    return ownedCollections_.TryPushBack(Move(owned.Value()));
}

usize MaterialCookSources::GraphCount() const noexcept {
    return graphs_.Size();
}

const material::MaterialGraphSnapshot& MaterialCookSources::Graph(usize index) const noexcept {
    return graphs_[index]->snapshot;
}

const material::MaterialTextureFacts* MaterialCookSources::FindTexture(Guid asset) const noexcept {
    for (const material::MaterialTextureFacts& facts : textures_) {
        if (facts.asset == asset) {
            return &facts;
        }
    }

    return nullptr;
}

const material::MaterialSparseVolumeTextureFacts*
MaterialCookSources::FindSparseVolumeTexture(Guid asset) const noexcept {
    for (const material::MaterialSparseVolumeTextureFacts& facts : sparseVolumeTextures_) {
        if (facts.asset == asset) {
            return &facts;
        }
    }

    return nullptr;
}

const material::MaterialVirtualTextureFacts*
MaterialCookSources::FindVirtualTexture(Guid asset) const noexcept {
    for (const material::MaterialVirtualTextureFacts& facts : virtualTextures_) {
        if (facts.asset == asset) {
            return &facts;
        }
    }

    return nullptr;
}

const material::MaterialFontFacts* MaterialCookSources::FindFont(Guid asset) const noexcept {
    for (const material::MaterialFontFacts& facts : fonts_) {
        if (facts.asset == asset) {
            return &facts;
        }
    }

    return nullptr;
}

bool MaterialCookSources::HasPhysicalMaterial(Guid asset) const noexcept {
    for (const MaterialCookReference& reference : references_) {
        if (reference.role == MaterialAssetReferenceRole::PhysicalMaterial &&
            reference.asset.value == asset) {
            return !reference.object.IsNull();
        }
    }

    return false;
}

const material::MaterialCollectionLayout*
MaterialCookSources::FindCollection(Guid asset) const noexcept {
    for (const material::MaterialCollectionLayout& layout : collections_) {
        if (layout.asset == asset) {
            return &layout;
        }
    }

    return nullptr;
}

Span<const Vec4> MaterialCookSources::CollectionValues(Guid asset) const noexcept {
    for (const UniquePtr<OwnedCollection>& collection : ownedCollections_) {
        if (collection->asset == asset) {
            return collection->values.View();
        }
    }

    return {};
}

const material::MaterialGraphSnapshot*
MaterialCookSources::FindFunction(Guid asset) const noexcept {
    for (const UniquePtr<OwnedGraph>& graph : graphs_) {
        if (!graph->material && graph->snapshot.asset == asset) {
            return &graph->snapshot;
        }
    }

    return nullptr;
}

const material::MaterialGraphSnapshot*
MaterialCookSources::FindMaterial(Guid asset) const noexcept {
    for (const UniquePtr<OwnedGraph>& graph : graphs_) {
        if (graph->material && graph->snapshot.asset == asset) {
            return &graph->snapshot;
        }
    }

    return nullptr;
}

const material::MaterialColorCurveSnapshot*
MaterialCookSources::FindColorCurve(Guid asset) const noexcept {
    for (const UniquePtr<OwnedCurve>& curve : curves_) {
        if (curve->asset == asset) {
            return &curve->snapshot;
        }
    }

    return nullptr;
}

const material::MaterialAggregateSnapshot*
MaterialCookSources::FindAggregate(Guid asset) const noexcept {
    for (const UniquePtr<OwnedAggregate>& aggregate : aggregates_) {
        if (aggregate->asset == asset) {
            return &aggregate->snapshot;
        }
    }

    return nullptr;
}

const material::MaterialCurveAtlasSnapshot*
MaterialCookSources::FindCurveAtlas(Guid asset) const noexcept {
    for (const UniquePtr<OwnedAtlas>& atlas : atlases_) {
        if (atlas->asset == asset) {
            return &atlas->snapshot;
        }
    }

    return nullptr;
}

} // namespace rocks
