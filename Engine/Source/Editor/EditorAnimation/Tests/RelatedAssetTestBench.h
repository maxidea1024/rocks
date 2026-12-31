#pragma once

#include "AnimationPreviewMeshTestSupport.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphModule.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <SkeletonView/RelatedAssetFinder.h>
#include <SkeletonView/RelatedAssetHistory.h>

// 관련 에셋의 찾기와 줄의 시험이 함께 쓰는 에셋이다(Docs/Design/MeshEditor 20.6절).
namespace rocks::editor::related_asset_test_support {

using namespace animation_preview_mesh_test_support;

using Kind = RelatedAssetKind;

inline constexpr uint64 GraphId = ExtraId + 16;
inline constexpr uint64 BodyId = ExtraId + 17;
inline constexpr uint64 OtherBodyId = ExtraId + 18;
inline constexpr uint64 GallopId = ExtraId + 19;
inline constexpr uint64 PonyId = ExtraId + 20;
inline constexpr uint64 ZebraId = ExtraId + 21;
inline constexpr uint64 UnsavedId = ExtraId + 22;

inline AssetId IdOf(uint64 id) noexcept {
    return id == 0 ? AssetId{} : FixedId(id);
}

// Hero 스켈레톤: 클립 Walk·Run·Jog, 블렌드 Move, 메시 Ant·bear, 그래프 Locomotion. Horse 스켈레톤:
// 메시 Aardvark, 클립 Gallop. 물리 에셋은 Ant가 쓰는 Body와 아무도 쓰지 않는 Aloof다.
struct RelatedBench : EditsBench {
    RelatedBench() noexcept : history(env.allocator), finder(env.allocator, history) {
        ready = ready && MakePreviewMeshes(*this) &&
                RegisterAnimationGraphTypes(env.modules).IsOk() &&
                RegisterPhysicsAssetsTypes(env.modules).IsOk() && MakeGraph() && MakeBodies() &&
                MakeClip("/Game/Gallop", GallopId, OtherSkeletonId);
    }

    bool MakeGraph() noexcept {
        return Create<AnimationGraph>("/Game/Locomotion", GraphId) &&
               Change<AnimationGraph>(Asset(GraphId),
                                      [&](AnimationGraph& graph) noexcept {
                                          return Packages()
                                              .Registry()
                                              .SetReference(Packages().Access(), Asset(GraphId),
                                                            graph.skeleton, Asset(SkeletonId))
                                              .IsOk();
                                      }) &&
               Save(GraphId);
    }

    bool MakeBodies() noexcept {
        return Create<PhysicsAsset>("/Game/Body", BodyId) && Save(BodyId) &&
               Create<PhysicsAsset>("/Game/Aloof", OtherBodyId) && Save(OtherBodyId) &&
               SetBody(AntId, BodyId) && Save(AntId);
    }

    // 저장하지 않는다.
    bool SetBody(uint64 mesh, uint64 body) noexcept {
        return Change<SkeletalMesh>(Asset(mesh),
                                    [&](SkeletalMesh& value) noexcept {
                                        return Packages()
                                            .Registry()
                                            .SetReference(Packages().Access(), Asset(mesh),
                                                          value.physicsAsset, Asset(body))
                                            .IsOk();
                                    }) &&
               Packages().MarkDirty(FixedId(mesh)).IsOk();
    }

    // skeleton이 with와 호환된다고 적고 저장한다.
    bool MakeCompatible(uint64 skeleton, uint64 with) noexcept {
        return Change<Skeleton>(Asset(skeleton),
                                [&](Skeleton& value) noexcept {
                                    SoftObjectRef<Skeleton> other(
                                        Packages().Registry().ObjectAllocator());
                                    return other.TryAssign(FixedId(with), {}) &&
                                           value.compatibleSkeletons.TryPushBack(Move(other));
                                }) &&
               Save(skeleton);
    }

    bool MakeSkeleton(StringView path, uint64 id) noexcept {
        return Create<Skeleton>(path, id) && Save(id);
    }

    const AssetIndex& Index() noexcept {
        return *Packages().Index();
    }

    RelatedAssetSubject MeshSubject(uint64 mesh = AntId, uint64 body = BodyId) const noexcept {
        return {.asset = FixedId(mesh),
                .type = ObjectTypeIdOf<SkeletalMesh>(),
                .skeleton = FixedId(SkeletonId),
                .physicsAsset = IdOf(body)};
    }

    RelatedAssetSubject BlendSubject(uint64 previewMesh = 0) const noexcept {
        return {.asset = FixedId(BlendId),
                .type = ObjectTypeIdOf<AnimationBlend>(),
                .skeleton = FixedId(SkeletonId),
                .previewMesh = IdOf(previewMesh)};
    }

    bool Refresh(const RelatedAssetSubject& subject) noexcept {
        const auto changed = finder.Refresh(Index(), env.types, subject);
        CHECK(changed);
        return changed && changed.Value();
    }

    // kind 칸이 shown을 보이고 후보가 count개인지다.
    bool Shows(Kind kind, uint64 shown, usize count) const noexcept {
        for (const RelatedAssetSlot& slot : finder.Slots()) {
            if (slot.kind == kind) {
                return slot.shown == FixedId(shown) && slot.count == count &&
                       finder.IsRelated(kind, slot.shown);
            }
        }

        return false;
    }

    bool Has(Kind kind) const noexcept {
        for (const RelatedAssetSlot& slot : finder.Slots()) {
            if (slot.kind == kind) {
                return true;
            }
        }

        return false;
    }

    RelatedAssetHistory history;
    RelatedAssetFinder finder;
};

} // namespace rocks::editor::related_asset_test_support
