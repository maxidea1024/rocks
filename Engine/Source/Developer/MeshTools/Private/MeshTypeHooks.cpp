#include <MeshTools/MeshTypeHooks.h>

#include <Core/Text/NamePool.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshSource/MeshSourceTypes.h>
#include <Object/ObjectRegistry.h>

// 메시 에셋 정점 입력 태그 hook이다(Docs/Design/MeshAnimationAssets 5.6절 MA8, MaterialSystem
// 12.8절 MS3g).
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

Result<void> StaticMeshTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    return sink.Add(material::VertexInputTypeTagKey, material::StaticMeshVertexInputName);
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

    return morph.Value() ? sink.Add(material::VertexInputTypeTagKey,
                                    material::SkinnedMeshMorphVertexInputName)
                         : Result<void>::Success();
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
