#include "AnimationPostProcessRig.h"

#include <Base/Compiler.h>

#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

// 다른 캐릭터에서 읽은 자세를 그대로 보인다(Docs/Design/AnimationGraph 26.6절).
namespace rocks::test {
namespace skeletal_mesh_debug_pose_tests_file {

using namespace graph_component_fixture;

constexpr float ShownRoot = 3.0f;
constexpr float ShownArm = 55.0f;
constexpr float ShownMorph = 0.5f;
constexpr AssetId OtherMesh{Guid{0x53484f574eull, 1}};

struct ShownRig : PostRig {
    explicit ShownRig(WorldKind kind = WorldKind::Preview) noexcept : PostRig(kind) {
    }

    // 두 본의 자세를 준다. arm은 component 공간이다.
    ErrorCode ShowError(float root, float arm, Span<const float> morphs, int32 lod = 0,
                        AssetId mesh = HeroAsset) noexcept {
        Transform3f pose[2]{Transform3f::Identity(), Transform3f::Identity()};
        pose[Root].translation.x = root;
        pose[Arm].translation.x = arm;
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.DebugShowPose(mesh, lod, pose, morphs));
            return true;
        });
        return error;
    }

    bool Show(float arm = ShownArm) noexcept {
        const float morphs[] = {ShownMorph};
        return ShowError(ShownRoot, arm, morphs) == ErrorCode::None;
    }

    bool IsShown(float arm = ShownArm) noexcept {
        return IsPose(ShownRoot, arm - ShownRoot);
    }

    bool StopShowing() noexcept {
        return With([](SkeletalMeshComponent& c) noexcept {
            c.DebugStopShowingPose();
            return true;
        });
    }

    bool Advance(double seconds) noexcept {
        return With(
            [&](SkeletalMeshComponent& c) noexcept { return c.AdvanceInEditor(seconds).IsOk(); });
    }
};

// 재생하는 것이 없으면 받은 자세와 morph를 보이고, 그만두면 참조 자세다.
TEST(SkeletalMeshDebugPose_OverNothing) {
    ShownRig rig;
    REQUIRE(rig.ready && rig.Show());
    CHECK(rig.IsShown());
    REQUIRE(rig.Advance(0.0));
    CHECK(rig.IsShown() && rig.IsMorph(ShownMorph));
    // 다시 줄 때까지 그대로다.
    REQUIRE(rig.Advance(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.IsShown() && rig.IsMorph(ShownMorph));
    REQUIRE(rig.Show(ShownArm + 1.0f) && rig.Advance(0.0));
    CHECK(rig.IsShown(ShownArm + 1.0f));

    REQUIRE(rig.StopShowing());
    CHECK(rig.IsReference() && rig.IsMorph(0.0f));
    REQUIRE(rig.Advance(ShortFrame));
    CHECK(rig.IsReference());
    REQUIRE(rig.StopShowing());
    CHECK(rig.IsReference());
}

// 보이는 동안 자기 그래프와 후처리의 시간이 멈추고, 그만두면 멈춘 데서 이어진다.
TEST(SkeletalMeshDebugPose_HoldsTheOwnPlayback) {
    ShownRig rig;
    GraphSpec main;
    main.withEvents = true;
    main.moves = true;
    PostSpec post;
    post.withEvents = true;
    REQUIRE(rig.ready && rig.SetMode(RootMotionMode::Everything) &&
            rig.UseGraph(rig.NewGraph(main)) && rig.UsePost(post) && rig.Advance(ShortFrame));
    float before = 0.0f;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        before = c.ComponentSpaceTransforms()[Arm].translation.x;
        return true;
    }));
    Vec3d place{};
    const auto isAtPlace = [&]() noexcept {
        return rig.With(
            [&](SkeletalMeshComponent& c) noexcept { return c.WorldLocation() == place; });
    };
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        place = c.WorldLocation();
        return true;
    }));

    const usize seen = rig.recorder.seen.Size();
    REQUIRE(rig.Show());
    for (uint32 frame = 0; frame < 16; ++frame) {
        REQUIRE(rig.Advance(ShortFrame));
    }

    // 파라미터와 그 밖의 다시 계산하는 길도 받은 자세를 덮지 않는다.
    REQUIRE(rig.Set("Speed", 1.0f) && rig.With([](SkeletalMeshComponent& c) noexcept {
        c.RefreshBoneTransforms();
        return true;
    }));
    CHECK(rig.IsShown() && rig.recorder.seen.Size() == seen && isAtPlace());

    REQUIRE(rig.Set("Speed", 0.0f) && rig.StopShowing() && rig.Advance(0.0));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return Near(c.ComponentSpaceTransforms()[Arm].translation.x, before, GraphTolerance);
    }));
    CHECK(rig.recorder.seen.Size() == seen && isAtPlace());
    // step은 0.25초에 있다. 앞에서 0.0625초를 갔다.
    REQUIRE(rig.Advance(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 0);
    REQUIRE(rig.Advance(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
}

// 받은 morph의 차례가 그리는 LOD와 달라도 같은 이름에 들어간다. 자기 override는 쓰지 않는다.
TEST(SkeletalMeshDebugPose_MorphsFollowNames) {
    ShownRig rig;
    REQUIRE(rig.ready && rig.assets.AllowEveryLod() && rig.UseMeshPost({}, -1, 2));
    const Name first = rig.N("m0");
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetMorphTarget(first, 1.0f).IsOk() && c.SetForcedLodModel(1).IsOk();
    }) && rig.Advance(0.0) &&
            rig.IsMorph(1.0f));

    // LOD 1에는 m0과 m1이 있다. LOD 0에는 m0뿐이다.
    const float morphs[] = {0.25f, 0.75f};
    REQUIRE(rig.ShowError(ShownRoot, ShownArm, morphs, 1) == ErrorCode::None && rig.Advance(0.0));
    CHECK(rig.IsMorph(0.25f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SetForcedLodModel(2).IsOk();
    }) && rig.Advance(0.0));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.RenderLod() == 1 && c.MorphWeights().Size() == 2 && c.MorphWeights()[0] == 0.25f &&
               c.MorphWeights()[1] == 0.75f;
    }));

    REQUIRE(rig.StopShowing());
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.MorphWeights()[0] == 1.0f && c.MorphWeights()[1] == 0.0f;
    }));
}

// 받을 수 없으면 앞의 자세가 그대로다.
TEST(SkeletalMeshDebugPose_Errors) {
    ShownRig rig;
    REQUIRE(rig.ready && rig.Show() && rig.Advance(0.0));
    const float morphs[] = {1.0f, 1.0f};
    const Span<const float> one(morphs, 1);
    CHECK(rig.ShowError(0.0f, 0.0f, one, 0, OtherMesh) == ErrorCode::NotReady);
    CHECK(rig.ShowError(0.0f, 0.0f, one, 0, AssetId{}) == ErrorCode::NotReady);
    CHECK(rig.ShowError(0.0f, 0.0f, one, 1) == ErrorCode::NotReady);
    CHECK(rig.ShowError(0.0f, 0.0f, one, -1) == ErrorCode::NotReady);
    CHECK(rig.ShowError(0.0f, 0.0f, morphs) == ErrorCode::NotReady);
    CHECK(rig.ShowError(0.0f, 0.0f, {}) == ErrorCode::NotReady);
    const Transform3f pose[1]{Transform3f::Identity()};
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return ErrorOf(c.DebugShowPose(HeroAsset, 0, pose, one)) == ErrorCode::NotReady;
    }));
    REQUIRE(rig.Advance(0.0));
    CHECK(rig.IsShown() && rig.IsMorph(ShownMorph));

    // 메시의 참조를 바꾸면 새 메시를 로드할 때까지 보일 수 없다.
    REQUIRE(rig.SetMesh(OtherMesh));
    CHECK(rig.ShowError(0.0f, 0.0f, one, 0, OtherMesh) == ErrorCode::NotReady);
    REQUIRE(rig.StopShowing());
    REQUIRE(rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsReference() && rig.Show() && rig.IsShown());
}

// 이벤트의 처리기 안에서는 바꾸지 않는다.
TEST(SkeletalMeshDebugPose_RefusesInsideEvents) {
    ShownRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewGraph(spec)) && rig.Advance(ShortFrame));
    uint32 refused = 0;
    auto show = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent&) noexcept {
        const Transform3f pose[2]{Transform3f::Identity(), Transform3f::Identity()};
        const float morphs[] = {0.0f};
        refused += ErrorOf(c.DebugShowPose(HeroAsset, 0, pose, morphs)) == ErrorCode::Busy ? 1 : 0;
    };
    REQUIRE(rig.OnEvent(show) && rig.Advance(0.25));
    CHECK(refused == 1 && rig.IsArm(CalmArm));
}

// 보이는 동안 메시를 다시 읽어도 재생이 받은 자세를 덮지 않는다. leader를 따르면 버린다.
TEST(SkeletalMeshDebugPose_MeshAndLeader) {
    ShownRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Advance(ShortFrame) && rig.Show());
    REQUIRE(rig.ApplyMesh(HeroAsset) && rig.Advance(ShortFrame));
    CHECK(rig.IsReference());
    REQUIRE(rig.Show() && rig.Advance(ShortFrame));
    CHECK(rig.IsShown());

    const ObjectHandle leader = rig.fixture.AddMesh();
    REQUIRE(!leader.IsNull() && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(leader).IsOk();
    }));
    CHECK(rig.ShowError(0.0f, 0.0f, {}) == ErrorCode::Unsupported);
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(ObjectHandle{}).IsOk();
    }) && rig.Advance(ShortFrame));
    CHECK(rig.IsArm(CalmArm));
}

} // namespace skeletal_mesh_debug_pose_tests_file
} // namespace rocks::test

#endif
