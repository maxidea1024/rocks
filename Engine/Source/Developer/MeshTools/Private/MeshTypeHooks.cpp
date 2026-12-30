#include <MeshTools/MeshTypeHooks.h>

#include "MeshSourceBounds.h"

#include <AnimationTools/AnimationTypeHooks.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshTools/MorphTargetEditing.h>
#include <MeshTools/SkeletalMeshBakePose.h>
#include <Object/ObjectRegistry.h>

// 메시 에셋 정점 입력 태그 hook이다(Docs/Design/MeshAnimationAssets 5.6절 MA8, MaterialSystem
// 12.8절 MS3g). StaticMesh는 complex 충돌 메시 Build 의존도 선언한다(PhysicsModule 7.1.30절
// PH6e5a).
namespace rocks {
namespace {

// 등록 수다(StaticMesh·SkeletalMesh의 hook과 bounds 확장, SkeletalMeshLodSettings의 hook).
constexpr usize MeshHookCount = 5;

struct MeshTypeHookRow {
    TypeId type;
    AssetTypeHooks hooks;
};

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

// 다른 에셋(메시의 EditorOnly 참조, 높이 그림, 스켈레톤)의 패키지를 Build 의존으로 더한다. 비었거나
// 같은 패키지(자기 참조 포함 — 쿠킹은 이 패키지 bulk로 읽는다)면 없다. 같은 패키지는 바깥 끝 객체로
// 판정한다(복제 사본의 context.asset은 사본 id다).
Result<void> AddObjectBuildDependency(const AssetTypeHookContext& context, ObjectHandle other,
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

// 조립 메시의 부품을 모은다. 빈 handle도 넣는다.
Result<void> ListAssemblyParts(const MeshAssembly& assembly, Array<ObjectHandle>& out) noexcept {
    for (usize part = 0; part < assembly.parts.Size(); ++part) {
        if (!out.TryPushBack(assembly.parts[part].staticMesh.Handle()) ||
            !out.TryPushBack(assembly.parts[part].skeletalMesh.Handle())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 쿠킹이 삼각형을 읽는 다른 메시다: complex 충돌 메시(그 충돌 LOD를 굽는다 — UE
// GetPhysicsTriMeshDataCheckComplex)와 거리장 대체 메시(Docs/Design/Renderer 37.5a절). 메시를 미는
// 높이 그림과 조립 메시의 부품도 원본을 읽는다(Docs/Design/Polyte 9.8.4절·11.7절).
Result<void> StaticMeshBuildDependencies(const AssetTypeHookContext& context,
                                         AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    ObjectHandle complex;
    ObjectHandle replacement;
    Array<ObjectHandle> polyteInputs(context.registry.ObjectAllocator());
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
        if (mesh.virtualGeometry.enabled) {
            for (usize slot = 0; slot < mesh.displacementMaps.Size(); ++slot) {
                const ObjectHandle texture = mesh.displacementMaps[slot].texture.Handle();
                if (auto pushed = polyteInputs.TryPushBack(texture); !pushed) {
                    return pushed;
                }
            }

            if (auto listed = ListAssemblyParts(mesh.assembly, polyteInputs); !listed) {
                return listed;
            }
        }
    }

    if (auto added = AddObjectBuildDependency(context, complex, sink); !added) {
        return added;
    }

    for (const ObjectHandle input : polyteInputs) {
        if (auto added = AddObjectBuildDependency(context, input, sink); !added) {
            return added;
        }
    }

    return AddObjectBuildDependency(context, replacement, sink);
}

// 본을 빼면서 굽는 클립과, 그 클립을 메시 본으로 푸는 데 쓰는 스켈레톤이다(Docs/Design/
// MeshAnimationAssets 6.8.7절 5). 굽는 LOD가 없는 메시는 스켈레톤이 바뀌어도 다시 쿠킹하지 않는다.
// LOD 설정 에셋을 쓰면 뺄 본은 쿠킹이 에셋에서 다시 정하므로(6.9.3절 4), 굽는지 따지지 않고 메시의
// 클립을 모두 더한다. 에셋의 클립은 에셋의 hook이 더한다.
// 조립 메시의 부품도 원본을 읽는다(Docs/Design/Polyte 11.7절).
Result<void> SkeletalMeshBuildDependencies(const AssetTypeHookContext& context,
                                           AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    ObjectHandle skeleton;
    ObjectHandle settings;
    Array<ObjectHandle> parts(context.registry.ObjectAllocator());
    {
        auto borrowed = context.registry.Resolve<SkeletalMesh>(context.access, context.object);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const SkeletalMesh& mesh = *value.Value();
        settings = mesh.lodSettings.Handle();
        if (mesh.virtualGeometry.enabled) {
            if (auto listed = ListAssemblyParts(mesh.assembly, parts); !listed) {
                return listed;
            }
        }

        for (uint32 lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
            if (settings.IsNull() && !SkeletalMeshLodBakesPose(mesh, lod)) {
                continue;
            }

            skeleton = mesh.skeleton.Handle();
            const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
            const AssetId clips[] = {source.bakePoseOverride.asset, source.bakePose.asset};
            for (const AssetId clip : clips) {
                if (clip.IsNull() || clip == context.asset) {
                    continue;
                }

                if (auto added = sink.Add(clip); !added) {
                    return added;
                }
            }
        }
    }

    if (auto added = AddObjectBuildDependency(context, settings, sink); !added) {
        return added;
    }

    for (const ObjectHandle part : parts) {
        if (auto added = AddObjectBuildDependency(context, part, sink); !added) {
            return added;
        }
    }

    return AddObjectBuildDependency(context, skeleton, sink);
}

// 에셋이 고른 굽는 클립이다. 이 에셋을 쓰는 메시의 쿠킹이 읽는다. 클립의 스켈레톤은 클립의 hook이
// 더하고, 쿠킹 키는 Build 의존을 따라 이어진다.
Result<void> SkeletalMeshLodSettingsBuildDependencies(const AssetTypeHookContext& context,
                                                      AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrowed =
        context.registry.Resolve<SkeletalMeshLodSettings>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    for (const SkeletalMeshLodPreset& preset : value.Value()->lods) {
        const AssetId clip = preset.bakePose.asset;
        if (clip.IsNull() || clip == context.asset) {
            continue;
        }

        if (auto added = sink.Add(clip); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RegisterMeshTypeHooks(void* state, AssetTypeHookTable& table,
                                   Array<AssetTypeHookRegistration>& tokens) noexcept {
    (void)state;
    if (auto reserved = tokens.TryReserve(tokens.Size() + MeshHookCount); !reserved) {
        return reserved;
    }

    AssetTypeHooks staticHooks;
    staticHooks.tags = &StaticMeshTags;
    staticHooks.buildDependencies = &StaticMeshBuildDependencies;
    AssetTypeHooks staticBounds;
    staticBounds.extension = &mesh_source_bounds::StaticMeshBoundsHook;
    staticBounds.extensionKind = AssetBoundsExtension;
    AssetTypeHooks skeletalHooks;
    skeletalHooks.tags = &SkeletalMeshTags;
    skeletalHooks.buildDependencies = &SkeletalMeshBuildDependencies;
    AssetTypeHooks skeletalBounds;
    skeletalBounds.extension = &mesh_source_bounds::SkeletalMeshBoundsHook;
    skeletalBounds.extensionKind = AssetBoundsExtension;
    AssetTypeHooks lodSettingsHooks;
    lodSettingsHooks.buildDependencies = &SkeletalMeshLodSettingsBuildDependencies;
    const MeshTypeHookRow rows[MeshHookCount] = {
        {TypeIdOf<StaticMesh>(), staticHooks},
        {TypeIdOf<StaticMesh>(), staticBounds},
        {TypeIdOf<SkeletalMesh>(), skeletalHooks},
        {TypeIdOf<SkeletalMesh>(), skeletalBounds},
        {TypeIdOf<SkeletalMeshLodSettings>(), lodSettingsHooks},
    };

    // 하나라도 실패하면 앞 등록은 여기서 소멸하며 표에서 지워진다(tokens에 더한 것이 없다).
    AssetTypeHookRegistration added[MeshHookCount];
    for (usize index = 0; index < MeshHookCount; ++index) {
        auto registered = table.Register(rows[index].type, rows[index].hooks);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        added[index] = Move(registered.Value());
    }

    for (AssetTypeHookRegistration& token : added) {
        (void)tokens.TryPushBack(Move(token));
    }

    return Result<void>::Success();
}

} // namespace rocks
