#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RelatedAssetTestBench.h"

#include <Core/FileRead.h>
#include <Platform/File.h>
#include <TestSupport/NFailAllocator.h>

// 창의 에셋과 같은 스켈레톤을 쓰는 에셋 찾기다(Docs/Design/MeshEditor 20.3절).
namespace related_asset_finder_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::related_asset_test_support;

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
    rocks::test::NFailAllocator allocator(bench.env.allocator);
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
