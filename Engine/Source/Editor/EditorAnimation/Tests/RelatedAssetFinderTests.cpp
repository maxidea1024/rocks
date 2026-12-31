#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewMeshTestSupport.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphModule.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <Platform/File.h>
#include <SkeletonView/RelatedAssetFinder.h>
#include <SkeletonView/RelatedAssetHistory.h>
#include <TestSupport/NFailAllocator.h>

// 창의 에셋과 같은 스켈레톤을 쓰는 에셋 찾기다(Docs/Design/MeshEditor 20.3절).
namespace related_asset_finder_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_preview_mesh_test_support;

namespace {

using Kind = RelatedAssetKind;

constexpr uint64 GraphId = ExtraId + 16;
constexpr uint64 BodyId = ExtraId + 17;
constexpr uint64 OtherBodyId = ExtraId + 18;
constexpr uint64 GallopId = ExtraId + 19;
constexpr uint64 PonyId = ExtraId + 20;
constexpr uint64 ZebraId = ExtraId + 21;
constexpr uint64 UnsavedId = ExtraId + 22;

AssetId IdOf(uint64 id) noexcept {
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
        return Change<SkeletalMesh>(Asset(mesh), [&](SkeletalMesh& value) noexcept {
            return Packages()
                .Registry()
                .SetReference(Packages().Access(), Asset(mesh), value.physicsAsset, Asset(body))
                .IsOk();
        });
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

} // namespace

TEST(RelatedAssetFinder_MeshWindow) {
    RelatedBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.finder.Slots().IsEmpty());
    CHECK(bench.Refresh(bench.MeshSubject(BearId, 0)));
    REQUIRE(bench.finder.Slots().Size() == 4);
    for (usize at = 0; at < 4; ++at) {
        CHECK(bench.finder.Slots()[at].kind == static_cast<Kind>(at));
    }

    // 창의 에셋이 경로 순서보다 앞선다.
    CHECK(bench.Shows(Kind::Skeleton, SkeletonId, 1) && bench.Shows(Kind::SkeletalMesh, BearId, 2));
    CHECK(bench.Shows(Kind::Animation, JogId, 4) && bench.Shows(Kind::AnimationGraph, GraphId, 1));

    // 다른 스켈레톤의 에셋과 다른 칸의 에셋은 후보가 아니다.
    CHECK(bench.finder.IsRelated(Kind::SkeletalMesh, FixedId(AntId)) &&
          bench.finder.IsRelated(Kind::Animation, FixedId(BlendId)));
    CHECK(!bench.finder.IsRelated(Kind::SkeletalMesh, FixedId(HorseId)) &&
          !bench.finder.IsRelated(Kind::Animation, FixedId(GallopId)) &&
          !bench.finder.IsRelated(Kind::SkeletalMesh, FixedId(WalkId)) &&
          !bench.finder.IsRelated(Kind::PhysicsAsset, FixedId(BodyId)));

    // 창이 넘긴 물리 에셋만 보인다. 저장된 것과 달라도 그렇다.
    CHECK(bench.Refresh(bench.MeshSubject(AntId, OtherBodyId)));
    CHECK(bench.Shows(Kind::PhysicsAsset, OtherBodyId, 1));
    CHECK(bench.Refresh(bench.MeshSubject(AntId, MissingMeshId)) && !bench.Has(Kind::PhysicsAsset));
}

TEST(RelatedAssetFinder_AnimationWindow) {
    RelatedBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Refresh(bench.BlendSubject()));
    CHECK(bench.Shows(Kind::Animation, BlendId, 4) && bench.Shows(Kind::SkeletalMesh, AntId, 2));
    CHECK(bench.Shows(Kind::PhysicsAsset, BodyId, 1));

    // 미리보기 메시가 먼저다. bear에는 물리 에셋이 없다.
    CHECK(bench.Refresh(bench.BlendSubject(BearId)));
    CHECK(bench.Shows(Kind::SkeletalMesh, BearId, 2) && !bench.Has(Kind::PhysicsAsset));

    // 다른 스켈레톤의 메시는 미리보기로 적혀 있어도 후보가 아니다.
    CHECK(bench.Refresh(bench.BlendSubject(HorseId)) && bench.Shows(Kind::SkeletalMesh, AntId, 2));
}

// 스켈레톤을 쓰는 메시가 없으면 모든 물리 에셋이 후보다.
TEST(RelatedAssetFinder_PhysicsWithoutMesh) {
    RelatedBench bench;
    REQUIRE(bench.ready && bench.MakeSkeleton("/Game/Pony", PonyId));
    RelatedAssetSubject subject = bench.BlendSubject();
    subject.skeleton = FixedId(PonyId);
    CHECK(bench.Refresh(subject));
    CHECK(bench.Shows(Kind::Skeleton, PonyId, 1) && bench.Shows(Kind::Animation, BlendId, 1));
    CHECK(!bench.Has(Kind::SkeletalMesh) && bench.Shows(Kind::PhysicsAsset, OtherBodyId, 2));
}

TEST(RelatedAssetFinder_CompatibleSkeletons) {
    RelatedBench bench;
    REQUIRE(bench.ready && bench.MakeSkeleton("/Game/Pony", PonyId) &&
            bench.MakeSkeleton("/Game/Zebra", ZebraId));
    // Hero → Horse → Zebra, Pony → Hero다. 한 단계만 보므로 Zebra는 빠진다.
    REQUIRE(bench.MakeCompatible(SkeletonId, OtherSkeletonId) &&
            bench.MakeCompatible(OtherSkeletonId, ZebraId) &&
            bench.MakeCompatible(PonyId, SkeletonId));
    CHECK(bench.Refresh(bench.MeshSubject()));
    CHECK(bench.Shows(Kind::Skeleton, SkeletonId, 3) && bench.Shows(Kind::SkeletalMesh, AntId, 3));
    CHECK(bench.finder.IsRelated(Kind::Skeleton, FixedId(PonyId)) &&
          !bench.finder.IsRelated(Kind::Skeleton, FixedId(ZebraId)));
    CHECK(bench.Shows(Kind::Animation, GallopId, 5));

    // 서로 적어도 한 번만 센다.
    REQUIRE(bench.MakeCompatible(OtherSkeletonId, SkeletonId));
    CHECK(!bench.Refresh(bench.MeshSubject()) && bench.Shows(Kind::Skeleton, SkeletonId, 3));
}

TEST(RelatedAssetFinder_NoSkeleton) {
    RelatedBench bench;
    REQUIRE(bench.ready);
    // 메시는 자기 칸과 물리 에셋이다.
    RelatedAssetSubject mesh = bench.MeshSubject();
    mesh.skeleton = {};
    CHECK(bench.Refresh(mesh) && bench.finder.Slots().Size() == 2);
    CHECK(bench.Shows(Kind::SkeletalMesh, AntId, 1) && bench.Shows(Kind::PhysicsAsset, BodyId, 1));

    RelatedAssetSubject blend = bench.BlendSubject(BearId);
    blend.skeleton = {};
    CHECK(bench.Refresh(blend) && bench.finder.Slots().Size() == 1);
    CHECK(bench.Shows(Kind::Animation, BlendId, 1));

    // 줄에 없는 종류의 창이다.
    CHECK(bench.Refresh({}) && bench.finder.Slots().IsEmpty());
}

// 저장하기 전의 에셋은 색인에 없지만 자기 칸에 보인다. 지워진 스켈레톤은 칸이 없다.
TEST(RelatedAssetFinder_AssetsOutsideIndex) {
    RelatedBench bench;
    REQUIRE(bench.ready && bench.Create<AnimationBlend>("/Game/New", UnsavedId));
    RelatedAssetSubject subject = bench.BlendSubject();
    subject.asset = FixedId(UnsavedId);
    CHECK(bench.Refresh(subject) && bench.Shows(Kind::Animation, UnsavedId, 5));

    subject.skeleton = FixedId(MissingMeshId);
    CHECK(bench.Refresh(subject));
    CHECK(!bench.Has(Kind::Skeleton) && bench.Shows(Kind::Animation, UnsavedId, 1));
}

TEST(RelatedAssetFinder_RecentAsset) {
    RelatedBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Refresh(bench.BlendSubject()));
    bench.history.Record(FixedId(BearId));
    CHECK(bench.Refresh(bench.BlendSubject()) && bench.Shows(Kind::SkeletalMesh, BearId, 2));
    // 미리보기 메시가 최근 것보다 앞선다.
    CHECK(bench.Refresh(bench.BlendSubject(AntId)) && bench.Shows(Kind::SkeletalMesh, AntId, 2));

    // 후보가 아닌 것은 건너뛴다.
    bench.history.Record(FixedId(HorseId));
    CHECK(bench.Refresh(bench.BlendSubject()) && bench.Shows(Kind::SkeletalMesh, BearId, 2));

    // 기록만 바뀌고 고른 것이 같으면 달라진 것이 없다.
    bench.history.Record(FixedId(MissingMeshId));
    CHECK(!bench.Refresh(bench.BlendSubject()));

    // 최근 것이 다른 스켈레톤으로 옮겨 가면 다음 차례가 보인다.
    REQUIRE(SetMeshSkeleton(bench, BearId, OtherSkeletonId));
    CHECK(!bench.Refresh(bench.BlendSubject()));
    REQUIRE(bench.Save(BearId));
    CHECK(bench.Refresh(bench.BlendSubject()) && bench.Shows(Kind::SkeletalMesh, AntId, 1));
}

TEST(RelatedAssetFinder_SkipsCopiesAndDuplicates) {
    RelatedBench bench;
    REQUIRE(bench.ready);
    AssetIndex snapshot(bench.env.allocator, bench.Index().Layout());
    REQUIRE(bench.Index().CopyTo(snapshot) && snapshot.MarkCopy(FixedId(BearId), FixedId(AntId)));
    const auto found = bench.finder.Refresh(snapshot, bench.env.types, bench.BlendSubject());
    CHECK(found && found.Value() && bench.Shows(Kind::SkeletalMesh, AntId, 1));

    const String source = bench.assets.ContentPath("bear.rasset");
    Array<uint8> bytes(bench.env.allocator);
    bool exists = false;
    REQUIRE(
        ReadWholeFile(platform::PhysicalFileSystem(), source.View(), uint64{1} << 20, bytes,
                      exists) &&
        exists &&
        WriteContentFile(bench.env.allocator, bench.assets.project, "Twin.rasset", bytes.View()));
    AssetIndex rebuilt(bench.env.allocator, bench.Index().Layout());
    REQUIRE(rebuilt.Rebuild(platform::PhysicalFileSystem(), PackageReadOptions{}));
    RelatedAssetFinder finder(bench.env.allocator, bench.history);
    REQUIRE(finder.Refresh(rebuilt, bench.env.types, bench.BlendSubject()));
    CHECK(finder.IsRelated(Kind::SkeletalMesh, FixedId(AntId)) &&
          !finder.IsRelated(Kind::SkeletalMesh, FixedId(BearId)));
}

// 할당이 실패하면 앞 결과가 남고, 재료가 다시 바뀔 때까지 찾지 않는다.
TEST(RelatedAssetFinder_AllocationFailures) {
    RelatedBench bench;
    REQUIRE(bench.ready);
    test::NFailAllocator allocator(bench.env.allocator);
    const RelatedAssetSubject first = bench.BlendSubject();
    const RelatedAssetSubject second = bench.MeshSubject(BearId, BodyId);
    uint64 failed = 0;
    for (uint64 attempt = 1;; ++attempt) {
        RelatedAssetFinder finder(allocator, bench.history);
        REQUIRE(finder.Refresh(bench.Index(), bench.env.types, first));
        const usize before = finder.Slots().Size();
        allocator.FailOnAttempt(attempt);
        const auto changed = finder.Refresh(bench.Index(), bench.env.types, second);
        allocator.DisableFailure();
        if (changed) {
            CHECK(changed.Value());
            break;
        }

        ++failed;
        CHECK(changed.Error() == ErrorCode::OutOfMemory && finder.Slots().Size() == before &&
              finder.IsRelated(Kind::PhysicsAsset, FixedId(BodyId)));
        const auto again = finder.Refresh(bench.Index(), bench.env.types, second);
        CHECK(again && !again.Value());
        CHECK(finder.Refresh(bench.Index(), bench.env.types, first));
        const auto recovered = finder.Refresh(bench.Index(), bench.env.types, second);
        CHECK(recovered && recovered.Value() && finder.Slots()[1].shown == FixedId(BearId));
    }

    CHECK(failed > 0);
}

} // namespace related_asset_finder_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
