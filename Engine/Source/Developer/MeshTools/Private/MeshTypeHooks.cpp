#include <MeshTools/MeshTypeHooks.h>

#include <AnimationTools/AnimationTypeHooks.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshTools/MorphTargetEditing.h>
#include <Object/ObjectRegistry.h>

// 메시 에셋 정점 입력 태그 hook이다(Docs/Design/MeshAnimationAssets 5.6절 MA8, MaterialSystem
// 12.8절 MS3g). StaticMesh는 complex 충돌 메시 Build 의존도 선언한다(PhysicsModule 7.1.30절
// PH6e5a).
namespace rocks {
namespace {

// 타입 hook 수다(StaticMesh·SkeletalMesh).
constexpr usize MeshHookTypes = 2;

// data의 속성 레코드 가운데 morph 속성(Morph-·MorphNormal- 접두 — 빌드 FindMorphTargets와 같은
// 판정)이 있는지다. 이름 원문은 pool에서 읽는다.
Result<bool> HasMorphAttribute(NamePool& names, const MeshSourceData& data) noexcept {
    for (const MeshAttributeRecord& record : data.attributes) {
        auto text = names.Acquire(record.name);
        if (!text) {
            return Result<bool>::Failure(text.Error());
        }

        const StringView name = text.Value().View();
        if (MatchesMeshAttributePrefix(name, MeshAttributeName::MorphPrefix) ||
            MatchesMeshAttributePrefix(name, MeshAttributeName::MorphNormalPrefix)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 원본 LOD 가운데 하나라도 morph 속성이 있는지다(쓰는 원본만 — hasSource·hasBakedSource).
Result<bool> HasMorphTargets(NamePool& names, const SkeletalMesh& mesh) noexcept {
    for (const SkeletalMeshSourceLod& lod : mesh.sourceLods) {
        const MeshSourceData* sources[] = {lod.hasSource ? &lod.source : nullptr,
                                           lod.hasBakedSource ? &lod.bakedSource : nullptr};
        for (const MeshSourceData* source : sources) {
            if (source == nullptr) {
                continue;
            }

            auto found = HasMorphAttribute(names, *source);
            if (!found || found.Value()) {
                return found;
            }
        }
    }

    return Result<bool>::Success(false);
}

// 원본 LOD 가운데 하나라도 천 바인딩이 있는지다(쿠킹이 clothSections로 굽는다 — UE
// bUsedWithClothing, Docs/Design/Renderer 38.5e절 RS12e).
bool HasClothBindings(const SkeletalMesh& mesh) noexcept {
    for (const SkeletalMeshSourceLod& lod : mesh.sourceLods) {
        if (!lod.clothBindings.IsEmpty()) {
            return true;
        }
    }

    return false;
}

Result<void> StaticMeshTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    return sink.Add(material::VertexInputTypeTagKey, material::StaticMeshVertexInputName);
}

// 커브 정보와 morph target의 이름이다(Docs/Design/MeshEditor 17.12절 MX9h1 2). 쿠킹이 읽지 않는
// 원본의 morph도 남긴다: 이름을 바꿀 때 함께 바뀐다.
Result<void> AddNameTags(const SkeletalMesh& mesh, NamePool& names, AssetTagSink& sink) noexcept {
    if (auto added = AddCurveInfoTags(&names, mesh.curves, sink); !added) {
        return added;
    }

    Array<Name> morphs(mesh.sourceLods.GetAllocator());
    if (auto collected = CollectMorphTargetNames(mesh, names, morphs); !collected) {
        return collected;
    }

    for (const Name morph : morphs) {
        const auto text = names.Acquire(morph);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = sink.Add(MorphTargetTagKey, text.Value().View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletalMeshTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    NamePool* names = context.registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = context.registry.Resolve<SkeletalMesh>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    auto morph = HasMorphTargets(*names, *value.Value());
    if (!morph) {
        return Result<void>::Failure(morph.Error());
    }

    if (auto added =
            sink.Add(material::VertexInputTypeTagKey, material::SkinnedMeshVertexInputName);
        !added) {
        return added;
    }

    if (auto added = AddNameTags(*value.Value(), *names, sink); !added) {
        return added;
    }

    if (HasClothBindings(*value.Value())) {
        if (auto added = sink.Add(material::VertexInputTypeTagKey,
                                  material::SkinnedMeshClothVertexInputName);
            !added) {
            return added;
        }
    }

    return morph.Value() ? sink.Add(material::VertexInputTypeTagKey,
                                    material::SkinnedMeshMorphVertexInputName)
                         : Result<void>::Success();
}

// 다른 메시(EditorOnly 참조)의 패키지를 Build 의존으로 더한다. 비었거나 같은 패키지(자기 참조 포함
// — 쿠킹은 이 패키지 bulk로 읽는다)면 없다. 같은 패키지는 바깥 끝 객체로 판정한다(복제 사본의
// context.asset은 사본 id다).
Result<void> AddMeshBuildDependency(const AssetTypeHookContext& context, ObjectHandle other,
                                    AssetDependencySink& sink) noexcept {
    if (other.IsNull()) {
        return Result<void>::Success();
    }

    auto self = context.registry.GetOutermost(context.access, context.object);
    auto target = context.registry.GetOutermost(context.access, other);
    if (!self || !target) {
        return Result<void>::Failure(!self ? self.Error() : target.Error());
    }

    if (self.Value() == target.Value()) {
        return Result<void>::Success();
    }

    auto id = OutermostPackageId(context.registry, context.access, other);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    return id.Value() == context.asset || id.Value().IsNull() ? Result<void>::Success()
                                                              : sink.Add(id.Value());
}

// 쿠킹이 삼각형을 읽는 다른 메시다: complex 충돌 메시(그 충돌 LOD를 굽는다 — UE
// GetPhysicsTriMeshDataCheckComplex)와 거리장 대체 메시(Docs/Design/Renderer 37.5a절).
Result<void> StaticMeshBuildDependencies(const AssetTypeHookContext& context,
                                         AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    ObjectHandle complex;
    ObjectHandle replacement;
    {
        auto borrowed = context.registry.Resolve<StaticMesh>(context.access, context.object);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        // complex 삼각형을 쓰지 않는 메시(SimpleAsComplex에 단순 형상)는 쿠킹이 대상을 읽지 않는다.
        const StaticMesh& mesh = *value.Value();
        if (StaticMeshUsesComplexTriangles(mesh.complexity, mesh.simpleCollision)) {
            complex = mesh.complexCollisionMesh.Handle();
        }

        replacement = mesh.distanceFieldReplacementMesh.Handle();
    }

    if (auto added = AddMeshBuildDependency(context, complex, sink); !added) {
        return added;
    }

    return AddMeshBuildDependency(context, replacement, sink);
}

} // namespace

Result<void> RegisterMeshTypeHooks(void* state, AssetTypeHookTable& table,
                                   Array<AssetTypeHookRegistration>& tokens) noexcept {
    (void)state;
    if (auto reserved = tokens.TryReserve(tokens.Size() + MeshHookTypes); !reserved) {
        return reserved;
    }

    AssetTypeHooks staticHooks;
    staticHooks.tags = &StaticMeshTags;
    staticHooks.buildDependencies = &StaticMeshBuildDependencies;
    auto first = table.Register(TypeIdOf<StaticMesh>(), staticHooks);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    AssetTypeHooks skeletalHooks;
    skeletalHooks.tags = &SkeletalMeshTags;
    auto second = table.Register(TypeIdOf<SkeletalMesh>(), skeletalHooks);
    if (!second) {
        // first는 여기서 소멸하며 표에서 지워진다(실패하면 tokens에 더한 것이 없다).
        return Result<void>::Failure(second.Error());
    }

    (void)tokens.TryPushBack(Move(first.Value()));
    (void)tokens.TryPushBack(Move(second.Value()));
    return Result<void>::Success();
}

} // namespace rocks
