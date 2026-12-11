#include "SkinnedMeshTestSupport.h"

// Poseable 메시 컴포넌트 시험이다(Docs/Design/EngineRuntime 38.14절 8).
namespace rocks::test::skinned_mesh_component_tests_file {

// PoseableMeshComponent 시험이다(38.11절 CM7f — 38.14절 8): 쓰기·읽기(component·world 공간, 부모
// 기준 상대, 성분 쓰기), Tick 전 합성 읽기·Tick 뒤 component 공간, 되돌리기, 오류, 메시 교체(같은
// 본 수는 pose 유지, 다른 본 수는 참조 local).
TEST(PoseableMesh_SetAndGet) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto mesh = assets.Read(allocator);
    auto sameCount = assets.Read(allocator);
    REQUIRE(mesh && sameCount);
    {
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* source = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr);
        REQUIRE(assets.AddBone(*source, "cape", 1, rocks::Vec3d(0.0, 0.0, 5.0)));
    }

    auto threeBones = assets.Read(allocator);
    REQUIRE(threeBones);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddPoseable();
    REQUIRE(!handle.IsNull());
    using rocks::BoneSpace;
    using rocks::PoseableMeshComponent;
    const rocks::Name root = assets.Intern("root");
    const rocks::Name arm = assets.Intern("arm");
    auto with = [&](auto&& body) noexcept {
        return world.With<PoseableMeshComponent>(handle, body).IsOk();
    };
    auto near3 = [](const rocks::Result<rocks::Vec3d>& value, double x, double y,
                    double z) noexcept { return value && PoseClose(value.Value(), x, y, z); };
    CHECK(with([&](PoseableMeshComponent& c) noexcept {
        // 사본이 없으면 쓰기·읽기는 InvalidArgument다.
        CHECK(ErrorOf(c.SetBoneLocationByName(arm, rocks::Vec3d::Zero(), BoneSpace::Component)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.GetBoneTransformByName(arm, BoneSpace::Component)) ==
              ErrorCode::InvalidArgument);
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        REQUIRE(c.BoneLocalTransforms().Size() == 2);
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 10.0, 0.0, 0.0));
        // 쓰기는 바로 읽히고 component 공간은 Tick 뒤다.
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(0.0, 20.0, 0.0), BoneSpace::Component));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 0.0, 20.0, 0.0));
        CHECK(c.IsPoseRefreshPending() &&
              PoseClose(c.BoneComponentTransform(1).Value().translation, 10.0, 0.0, 0.0));
        rocks::TickContext context;
        context.frameIndex = 1;
        c.OnTick(context);
        CHECK(!c.IsPoseRefreshPending() &&
              PoseClose(c.BoneComponentTransform(1).Value().translation, 0.0, 20.0, 0.0));
        // 부모를 돌리면 자식 local은 그대로라 component 값이 따라 돈다(yaw 90: (0, 20) → (−20, 0)).
        REQUIRE(c.SetBoneRotationByName(root, rocks::Rotator<double>(0.0, 90.0, 0.0),
                                        BoneSpace::Component));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), -20.0, 0.0, 0.0));
        auto yaw = c.GetBoneRotationByName(root, BoneSpace::Component);
        CHECK(yaw && fabs(yaw.Value().yaw - 90.0) < PoseTolerance);
        // 자식 쓰기는 부모 기준 상대로 local에 들어간다.
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(0.0, 30.0, 0.0), BoneSpace::Component));
        CHECK(PoseClose(c.BoneLocalTransforms()[1].ToTransform().translation, 30.0, 0.0, 0.0));
        REQUIRE(c.SetBoneScaleByName(arm, rocks::Vec3d(2.0, 2.0, 2.0), BoneSpace::Component));
        CHECK(near3(c.GetBoneScaleByName(arm, BoneSpace::Component), 2.0, 2.0, 2.0));
        // 월드 공간: 컴포넌트를 x 100으로 옮긴다.
        REQUIRE(c.SetRelativeLocation(rocks::Vec3d(100.0, 0.0, 0.0)));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::World), 100.0, 30.0, 0.0));
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(105.0, 0.0, 0.0), BoneSpace::World));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 5.0, 0.0, 0.0));
        // 월드 왕복은 컴포넌트 회전·scale을 거쳐도 같은 값이다.
        REQUIRE(c.SetRelativeRotation(rocks::Rotator<double>(0.0, 30.0, 0.0).ToQuaternion()));
        REQUIRE(c.SetRelativeScale(rocks::Vec3d(2.0, 2.0, 2.0)));
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(50.0, 60.0, 7.0), BoneSpace::World));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::World), 50.0, 60.0, 7.0));
        REQUIRE(c.SetRelativeRotation(rocks::Quatd::Identity()));
        REQUIRE(c.SetRelativeScale(rocks::Vec3d::One()));
        // 되돌리기는 참조 local이다(부모는 돈 그대로 — (10, 0) → (0, 10)).
        REQUIRE(c.ResetBoneTransformByName(arm));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 0.0, 10.0, 0.0));
        // 오류: 없는 이름, 유효하지 않은 변환.
        const rocks::Name nope = assets.Intern("nope");
        CHECK(ErrorOf(c.ResetBoneTransformByName(nope)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.GetBoneScaleByName(nope, BoneSpace::World)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetBoneLocationByName(arm, rocks::Vec3d(NAN, 0.0, 0.0),
                                              BoneSpace::Component)) == ErrorCode::InvalidArgument);
        // 같은 본 수 메시로 바꾸면 local을 둔다(UE AllocateTransformData).
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, sameCount));
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 0.0, 10.0, 0.0));
        CHECK(PoseClose(c.BoneComponentTransform(1).Value().translation, 0.0, 10.0, 0.0));
        // 다른 본 수면 참조 local이다.
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, threeBones));
        REQUIRE(c.BoneLocalTransforms().Size() == 3);
        CHECK(near3(c.GetBoneLocationByName(arm, BoneSpace::Component), 10.0, 0.0, 0.0));
        CHECK(near3(c.GetBoneLocationByName(assets.Intern("cape"), BoneSpace::Component), 10.0, 0.0,
                    5.0));
    }));
}

// PoseableMeshComponent 복사·leader 시험이다(38.11절 CM7f): 같은 사본은 통째로, 다른 메시는 같은
// 이름 본만, SkeletalMeshComponent가 아닌 source는 오류, leader 중 쓰기 거부·읽기는 leader 값.
TEST(PoseableMesh_CopyAndLeader) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto mesh = assets.ReadWithLods(allocator, 1, 0, SkeletonAsset);
    auto clip = MakeAnimatedClip(allocator, assets.skeleton, assets.Intern("m0"));
    REQUIRE(mesh && clip);
    {
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* source = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr);
        REQUIRE(assets.AddBone(*source, "cape", 1, rocks::Vec3d(0.0, 0.0, 5.0)));
    }

    auto threeBones = assets.Read(allocator);
    REQUIRE(threeBones);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle skeletal = fixture.AddMesh();
    const ObjectHandle poseable = fixture.AddPoseable();
    const ObjectHandle other = fixture.AddPoseable();
    REQUIRE(!skeletal.IsNull() && !poseable.IsNull() && !other.IsNull());
    using rocks::BoneSpace;
    using rocks::PoseableMeshComponent;
    const rocks::Name arm = assets.Intern("arm");
    SoftObjectRef<SkinnedAsset> hero(allocator);
    REQUIRE(hero.TryAssign(HeroAsset, {}));
    // 단일 클립 0.5초에 멈춘 pose다(시작 평가 — arm x = 25).
    CHECK(world.With<SkeletalMeshComponent>(skeletal, [&](SkeletalMeshComponent& c) noexcept {
        SoftObjectRef<rocks::AnimationAsset> animation(allocator);
        REQUIRE(animation.TryAssign(ClipAsset, {}));
        REQUIRE(c.SetAnimationToPlay(animation) && c.SetInitialPosition(0.5f));
        c.SetInitialPlaying(false);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh) &&
                c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(PoseClose(c.BoneComponentTransform(1).Value().translation, 25.0, 0.0, 0.0));
    }));
    CHECK(world.With<PoseableMeshComponent>(poseable, [&](PoseableMeshComponent& c) noexcept {
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        REQUIRE(c.CopyPoseFromSkeletalComponent(skeletal));
        CHECK(c.IsPoseRefreshPending());
        auto location = c.GetBoneLocationByName(arm, BoneSpace::Component);
        CHECK(location && PoseClose(location.Value(), 25.0, 0.0, 0.0));
        // SkeletalMeshComponent가 아닌 source는 World 조회 오류다.
        CHECK(!c.CopyPoseFromSkeletalComponent(other));
    }));
    CHECK(world.With<PoseableMeshComponent>(other, [&](PoseableMeshComponent& c) noexcept {
        CHECK(ErrorOf(c.CopyPoseFromSkeletalComponent(skeletal)) == ErrorCode::InvalidArgument);
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, threeBones));
        // 다른 메시는 같은 이름 본만 덮고 나머지는 참조 local이다.
        REQUIRE(c.CopyPoseFromSkeletalComponent(skeletal));
        auto location = c.GetBoneLocationByName(arm, BoneSpace::Component);
        CHECK(location && PoseClose(location.Value(), 25.0, 0.0, 0.0));
        auto cape = c.GetBoneLocationByName(assets.Intern("cape"), BoneSpace::Component);
        CHECK(cape && PoseClose(cape.Value(), 25.0, 0.0, 5.0));
    }));
    // leader pose 중: 쓰기는 거부, 읽기는 leader 값이다.
    CHECK(world.With<PoseableMeshComponent>(poseable, [&](PoseableMeshComponent& c) noexcept {
        REQUIRE(c.ResetBoneTransformByName(arm));
        REQUIRE(c.SetBoneLocationByName(arm, rocks::Vec3d(0.0, 40.0, 0.0), BoneSpace::Component));
        REQUIRE(c.SetLeaderPoseComponent(skeletal));
        CHECK(ErrorOf(c.SetBoneLocationByName(arm, rocks::Vec3d::Zero(), BoneSpace::Component)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.ResetBoneTransformByName(arm)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.CopyPoseFromSkeletalComponent(skeletal)) == ErrorCode::InvalidArgument);
        auto location = c.GetBoneLocationByName(arm, BoneSpace::Component);
        CHECK(location && PoseClose(location.Value(), 25.0, 0.0, 0.0));
        // 떼면 local과 보이는 pose가 모두 참조 pose다(UE AllocateTransformData — 붙기 전 쓴 값은
        // 남지 않는다).
        REQUIRE(c.SetLeaderPoseComponent(ObjectHandle{}));
        location = c.GetBoneLocationByName(arm, BoneSpace::Component);
        CHECK(location && PoseClose(location.Value(), 10.0, 0.0, 0.0));
        CHECK(!c.IsPoseRefreshPending() &&
              PoseClose(c.BoneComponentTransform(1).Value().translation, 10.0, 0.0, 0.0));
    }));
}

} // namespace rocks::test::skinned_mesh_component_tests_file
