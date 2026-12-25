#include "SkinnedMeshTestSupport.h"

// skeletal 메시 컴포넌트 시험이다(Docs/Design/EngineRuntime 38.14절 5–7): 필드·morph override·
// SkeletalMeshActor, 단일 클립 binding·재생·LOD 전환·이벤트.
namespace rocks::test::skinned_mesh_component_tests_file {

// 38.9절 CM7d: UE 생성자·헤더·FSingleAnimationPlayData 기본값, setter 검증(비유한·음수 배율), bool·
// 열거형 setter 짝.
TEST(SkeletalMesh_DefaultsAndSetters) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle mesh = fixture.AddMesh();
    REQUIRE(!mesh.IsNull());
    rocks::Allocator& allocator = fixture.allocator;
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.AnimationMode() == rocks::AnimationMode::AnimationBlueprint &&
              c.AnimationToPlay().IsNull() && c.InitialLooping() && c.InitialPlaying());
        CHECK(c.InitialPosition() == 0.0f && c.InitialPlayRate() == 1.0f &&
              c.GlobalAnimRateScale() == 1.0f);
        CHECK(!c.PausesAnims() && c.EnablesAnimation() && !c.UsesRefPoseOnInitAnim() &&
              c.AllowsAnimCurveEvaluation() && !c.PropagatesCurvesToFollowers() &&
              !c.SuppressesNotifyEventDispatch() && !c.SkipsSkeletonUpdate() && !c.ForcesRefPose());
        CHECK(c.KinematicBonesUpdateType() ==
                  rocks::KinematicBonesUpdateToPhysics::SkipSimulatingBones &&
              c.PhysicsTransformUpdateMode() ==
                  rocks::PhysicsTransformUpdateMode::SimulationUpdatesComponentTransform);
        CHECK(c.UpdatesOverlapsOnAnimationFinalize() && c.EnablesPhysicsOnDedicatedServer() &&
              !c.UpdatesMeshWhenKinematic() && !c.UpdatesJointsFromAnimation() &&
              !c.DisablesRigidBodyAnimNode() && !c.DisablesAnimDynamicsAnimNode() &&
              !c.DefersKinematicBoneUpdate() && !c.EnablesPerPolyCollision() &&
              !c.SkipsKinematicUpdateWhenInterpolating() &&
              !c.SkipsBoundsUpdateWhenInterpolating());
        CHECK(c.NumMorphTargetOverrides() == 0 && !c.GeneratesOverlapEvents());

        const float nan = NAN;
        const float infinity = INFINITY;
        CHECK(ErrorOf(c.SetInitialPosition(nan)) == ErrorCode::InvalidArgument);
        CHECK(c.SetInitialPosition(-1.5f) && c.InitialPosition() == -1.5f);
        CHECK(ErrorOf(c.SetInitialPlayRate(infinity)) == ErrorCode::InvalidArgument);
        CHECK(c.SetInitialPlayRate(-1.0f) && c.InitialPlayRate() == -1.0f);
        CHECK(ErrorOf(c.SetGlobalAnimRateScale(-0.5f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetGlobalAnimRateScale(nan)) == ErrorCode::InvalidArgument);
        CHECK(c.SetGlobalAnimRateScale(0.0f) && c.GlobalAnimRateScale() == 0.0f);
        SoftObjectRef<rocks::AnimationAsset> broken(allocator);
        REQUIRE(broken.objectPath.TryAssign("Walk"));
        CHECK(ErrorOf(c.SetAnimationToPlay(broken)) == ErrorCode::InvalidArgument);
        SoftObjectRef<rocks::AnimationAsset> walk(allocator);
        REQUIRE(walk.TryAssign(OtherAsset, {}));
        CHECK(c.SetAnimationToPlay(walk) && c.AnimationToPlay().asset == OtherAsset);
        CHECK(c.SetAnimationToPlay(walk));

        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        c.SetInitialLooping(false);
        c.SetInitialPlaying(false);
        c.SetPauseAnims(true);
        c.SetEnableAnimation(false);
        c.SetUseRefPoseOnInitAnim(true);
        c.SetAllowAnimCurveEvaluation(false);
        c.SetPropagateCurvesToFollowers(true);
        c.SetSuppressNotifyEventDispatch(true);
        c.SetNoSkeletonUpdate(true);
        c.SetForceRefPose(true);
        CHECK(c.AnimationMode() == rocks::AnimationMode::AnimationCustomMode &&
              !c.InitialLooping() && !c.InitialPlaying() && c.PausesAnims() &&
              !c.EnablesAnimation() && c.UsesRefPoseOnInitAnim() &&
              !c.AllowsAnimCurveEvaluation() && c.PropagatesCurvesToFollowers() &&
              c.SuppressesNotifyEventDispatch() && c.SkipsSkeletonUpdate() && c.ForcesRefPose());
        c.SetKinematicBonesUpdateType(rocks::KinematicBonesUpdateToPhysics::SkipAllBones);
        c.SetPhysicsTransformUpdateMode(
            rocks::PhysicsTransformUpdateMode::ComponentTransformIsKinematic);
        c.SetUpdateOverlapsOnAnimationFinalize(false);
        c.SetEnablePhysicsOnDedicatedServer(false);
        c.SetUpdateMeshWhenKinematic(true);
        c.SetUpdateJointsFromAnimation(true);
        c.SetDisableRigidBodyAnimNode(true);
        c.SetDisableAnimDynamicsAnimNode(true);
        c.SetDeferKinematicBoneUpdate(true);
        c.SetEnablePerPolyCollision(true);
        c.SetSkipKinematicUpdateWhenInterpolating(true);
        c.SetSkipBoundsUpdateWhenInterpolating(true);
        CHECK(c.KinematicBonesUpdateType() == rocks::KinematicBonesUpdateToPhysics::SkipAllBones &&
              c.PhysicsTransformUpdateMode() ==
                  rocks::PhysicsTransformUpdateMode::ComponentTransformIsKinematic);
        CHECK(!c.UpdatesOverlapsOnAnimationFinalize() && !c.EnablesPhysicsOnDedicatedServer() &&
              c.UpdatesMeshWhenKinematic() && c.UpdatesJointsFromAnimation() &&
              c.DisablesRigidBodyAnimNode() && c.DisablesAnimDynamicsAnimNode() &&
              c.DefersKinematicBoneUpdate() && c.EnablesPerPolyCollision() &&
              c.SkipsKinematicUpdateWhenInterpolating() && c.SkipsBoundsUpdateWhenInterpolating());
    }));
    REQUIRE(world.Shutdown());
}

// 38.9절 morph override: 넣기·바꾸기·0 빼기·removeZeroWeight 거짓이면 0 유지·None·비유한 거부,
// 적용(예측 LOD target 이름·없는 이름 무시·상한 clamp·하한 0·disableMorphTarget), LOD 바뀜 이름
// 옮기기(38.7절), Tick 적용, follower는 leader override 뒤 자기 override, Clear.
TEST(SkeletalMesh_MorphOverrides) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto lods = assets.ReadWithLods(allocator, 3);
    REQUIRE(lods);
    const rocks::Name m0 = assets.Intern("m0");
    const rocks::Name m1 = assets.Intern("m1");
    const rocks::Name m2 = assets.Intern("m2");
    const rocks::Name missing = assets.Intern("Frown");
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle leader = fixture.AddMesh();
    const ObjectHandle follower = fixture.AddMesh();
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    auto apply = [&](ObjectHandle handle) noexcept {
        return world
            .With<SkeletalMeshComponent>(
                handle,
                [&](SkeletalMeshComponent& c) noexcept -> rocks::Result<void> {
                    SoftObjectRef<SkinnedAsset> hero(allocator);
                    if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                        return assigned;
                    }

                    if (auto set = c.SetSkinnedAsset(hero); !set) {
                        return set;
                    }

                    return c.ApplyLoadedSkinnedMesh(HeroAsset, lods);
                })
            .IsOk();
    };
    REQUIRE(apply(leader) && apply(follower));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(ErrorOf(c.SetMorphTarget(rocks::Name{}, 1.0f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetMorphTarget(m0, NAN)) == ErrorCode::InvalidArgument);
        REQUIRE(c.SetMorphTarget(m0, 7.0f) && c.SetMorphTarget(m1, 0.25f) &&
                c.SetMorphTarget(missing, 1.0f));
        REQUIRE(c.SetMorphTarget(m1, 0.5f));
        CHECK(c.NumMorphTargetOverrides() == 3 && c.MorphTarget(m1) == 0.5f &&
              c.MorphTarget(m2) == 0.0f);
        // 0에 가까우면 뺀다, removeZeroWeight 거짓이면 0으로 남긴다.
        REQUIRE(c.SetMorphTarget(m1, 0.000001f));
        CHECK(c.NumMorphTargetOverrides() == 2);
        REQUIRE(c.SetMorphTarget(m1, 0.0f, false));
        CHECK(c.NumMorphTargetOverrides() == 3 && c.MorphTarget(m1) == 0.0f);
        REQUIRE(c.SetMorphTarget(m1, 0.5f));
        // 적용: 예측 LOD 1(메시 최소)은 m0·m1, 상한 5로 자른다, Frown은 target이 없다.
        CHECK(c.PredictedLod() == 1 && c.MorphWeights().Size() == 2);
        CHECK(c.RefreshMorphTargets() && !c.RefreshMorphTargets());
        CHECK(c.MorphWeights()[0] == 5.0f && c.MorphWeights()[1] == 0.5f);
        // LOD 바뀜: 같은 이름 값을 옮기고 새 target m2는 0이다.
        REQUIRE(c.SetForcedLodModel(3));
        CHECK(c.UpdateLodStatus() && c.MorphWeights().Size() == 3);
        CHECK(c.MorphWeights()[0] == 5.0f && c.MorphWeights()[1] == 0.5f &&
              c.MorphWeights()[2] == 0.0f);
        // 하한 이하는 0이다(removeZeroWeight 거짓으로 남긴 아주 작은 값).
        REQUIRE(c.SetMorphTarget(m2, 1.0e-9f, false));
        c.RefreshMorphTargets();
        CHECK(c.MorphWeights()[2] == 0.0f);
    }));
    // 상한 CVar와 Tick 적용.
    REQUIRE(settings.Assign("render.morph_target.max_blend_weight", "2.5"));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetMorphTarget(m2, 1.0f));
        rocks::TickContext tick;
        tick.frameIndex = 3;
        c.OnTick(tick);
        CHECK(c.MorphWeights()[0] == 2.5f && c.MorphWeights()[2] == 1.0f);
        // Tick 없이도 적용한다. 바뀐 뒤 두 프레임만 skinning을 다시 쓴다.
        for (rocks::uint64 frame = 4; c.IsSkinningRefreshPending() && frame < 8; ++frame) {
            c.ApplyMorphTargets(frame);
        }

        const rocks::uint64 settled = c.SkinningFrame();
        c.ApplyMorphTargets(settled + 1);
        CHECK(c.SkinningFrame() == settled);
        REQUIRE(c.SetMorphTarget(m2, 0.5f));
        c.ApplyMorphTargets(settled + 2);
        CHECK(c.SkinningFrame() == settled + 2 && c.MorphWeights()[2] == 0.5f);
        c.ApplyMorphTargets(settled + 3);
        c.ApplyMorphTargets(settled + 4);
        CHECK(c.SkinningFrame() == settled + 3);
        REQUIRE(c.SetMorphTarget(m2, 1.0f));
        c.SetDisableMorphTarget(true);
        c.RefreshMorphTargets();
        CHECK(c.MorphWeights()[0] == 0.0f && c.MorphWeights()[1] == 0.0f);
        c.SetDisableMorphTarget(false);
    }));
    // follower: leader override(m0 2.5·m1 0.5·m2 1) 뒤 자기 override(m2 0.25).
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetLeaderPoseComponent(leader));
        REQUIRE(c.SetMorphTarget(m2, 0.25f));
        CHECK(c.PredictedLod() == 2);
        c.RefreshMorphTargets();
        REQUIRE(c.MorphWeights().Size() == 3);
        CHECK(c.MorphWeights()[0] == 2.5f && c.MorphWeights()[1] == 0.5f &&
              c.MorphWeights()[2] == 0.25f);
    }));
    CHECK(world.With<SkeletalMeshComponent>(leader, [&](SkeletalMeshComponent& c) noexcept {
        c.ClearMorphTargets();
        c.RefreshMorphTargets();
        CHECK(c.NumMorphTargetOverrides() == 0 && c.MorphWeights()[0] == 0.0f);
    }));
    REQUIRE(world.Shutdown());
}

// 38.9절 SkeletalMeshActor: 선언 root·profile "PhysicsActor"·pose Tick AlwaysTickPose·
// shouldDoAnimNotifies 기본 참.
// 단일 클립 로드·binding 시험이다(38.10절 CM7e1 — 38.14절 5): 단일 노드 시작·끝 조건, 사본 넣기
// 대조, 메시·클립 어느 쪽이 바뀌어도 binding 다시 만들기, 스켈레톤 불일치·id 없음·가산 거부.
TEST(SkeletalMesh_SingleNodeClipBinding) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    auto mesh = assets.ReadWithLods(allocator, 1, 0, SkeletonAsset);
    auto otherMesh = assets.ReadWithLods(allocator, 1, 0, OtherSkeletonAsset);
    auto clip = MakeClip(allocator, assets.skeleton, SkeletonAsset);
    auto additive = MakeClip(allocator, assets.skeleton, SkeletonAsset, true);
    auto unnamed = MakeClip(allocator, assets.skeleton, rocks::AssetId{});
    REQUIRE(mesh && otherMesh && clip && additive && unnamed);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddMesh();
    REQUIRE(!handle.IsNull());
    CHECK(world.With<SkeletalMeshComponent>(handle, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.IsRegistered());
        // 애니메이션 그래프 모드(기본)는 단일 노드가 아니다.
        CHECK(!c.IsSingleNodeActive() && c.CurrentClip().IsNull());
        SoftObjectRef<rocks::AnimationAsset> animation(allocator);
        REQUIRE(animation.TryAssign(ClipAsset, {}));
        REQUIRE(c.SetAnimationToPlay(animation));
        CHECK(ErrorOf(c.ApplyLoadedClip(ClipAsset, clip)) == ErrorCode::InvalidArgument);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        CHECK(c.IsSingleNodeActive() && c.CurrentClip().asset == ClipAsset);
        // loader 없는 World는 대기하지 않는다(Warning).
        CHECK(!c.IsClipLoadPending() && c.IsReadyToStart());
        // 요청 참조 불일치·null 사본 거부.
        CHECK(ErrorOf(c.ApplyLoadedClip(OtherClipAsset, clip)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.ApplyLoadedClip(ClipAsset, {})) == ErrorCode::InvalidArgument);
        CHECK(c.LoadedClip() == nullptr);
        // 메시가 없으면 binding이 없고, 메시가 붙으면 만든다.
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(c.LoadedClip() == clip.Get() && !c.HasClipBinding());
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero));
        // 메시 참조가 바뀌면 단일 노드가 다시 시작해 클립 사본을 놓는다(UE InitAnim(true)).
        CHECK(c.LoadedClip() == nullptr && c.CurrentClip().asset == ClipAsset);
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        CHECK(c.HasClipBinding());
        // 다른 스켈레톤 메시·id 없는 클립·가산 클립은 binding이 없다(Warning — ERD110).
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, otherMesh));
        CHECK(!c.HasClipBinding());
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        CHECK(c.HasClipBinding());
        REQUIRE(c.ApplyLoadedClip(ClipAsset, unnamed));
        CHECK(!c.HasClipBinding());
        REQUIRE(c.ApplyLoadedClip(ClipAsset, additive));
        CHECK(!c.HasClipBinding());
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(c.HasClipBinding());
        // 메시 사본을 놓으면 binding이 없고 클립 사본은 남는다.
        c.ClearLoadedSkinnedMesh();
        CHECK(!c.HasClipBinding() && c.LoadedClip() == clip.Get());
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        CHECK(c.HasClipBinding());
        // 저장 필드를 바꿔도 지금 클립은 그대로다(UE AnimationData와 instance가 따로다).
        SoftObjectRef<rocks::AnimationAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherClipAsset, {}));
        REQUIRE(c.SetAnimationToPlay(other));
        CHECK(c.CurrentClip().asset == ClipAsset && c.HasClipBinding());
        // 애니메이션을 꺼도 단일 노드 상태는 남는다(UE SetEnableAnimation은 표지만). 끈 동안
        // 모드는 바꾸지 않는다(UE SetAnimationMode Warning).
        c.SetEnableAnimation(false);
        CHECK(c.IsSingleNodeActive() && c.LoadedClip() == clip.Get() && c.HasClipBinding() &&
              c.CurrentClip().asset == ClipAsset);
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        CHECK(c.AnimationMode() == rocks::AnimationMode::AnimationSingleNode);
        c.SetEnableAnimation(true);
        CHECK(c.IsSingleNodeActive() && c.CurrentClip().asset == ClipAsset && c.HasClipBinding());
        // 메시 참조가 바뀌면 override를 비우고 저장 값(지금은 OtherClipAsset)으로 다시 시작한다(UE
        // SetSkeletalMesh — ClearMorphTargets·InitAnim(true)).
        REQUIRE(c.SetMorphTarget(assets.Intern("m0"), 1.0f));
        SoftObjectRef<SkinnedAsset> villain(allocator);
        REQUIRE(villain.TryAssign(VillainAsset, {}));
        REQUIRE(c.SetSkinnedAsset(villain));
        CHECK(c.NumMorphTargetOverrides() == 0 && c.IsSingleNodeActive() &&
              c.CurrentClip().asset == OtherClipAsset && c.LoadedClip() == nullptr &&
              !c.HasClipBinding());
        // 같은 참조를 다시 넣으면 무동작이다.
        REQUIRE(c.ApplyLoadedClip(OtherClipAsset, clip));
        REQUIRE(c.SetSkinnedAsset(villain));
        CHECK(c.LoadedClip() == clip.Get());
        // 모드를 바꾸면 끝난다.
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        CHECK(!c.IsSingleNodeActive() && c.LoadedClip() == nullptr && !c.HasClipBinding() &&
              c.CurrentClip().IsNull());
    }));
}

// 단일 클립 재생 시험이다(38.10절 CM7e2 — 38.14절 6): 저장 값 시작, 시간 진행(rate·RateScale·
// 전역 배율·loop 감기·끝 정지·역재생), 일시정지·뼈대 갱신 건너뜀·끈 애니메이션, 위치 자르기, pose
// (평가·참조 pose·forceRefPose), 커브 → morph(override가 덮음), API 조건, SetAnimation·
// PlayAnimation·OverrideAnimationData.
TEST(SkeletalMesh_SingleNodePlayback) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    rocks::Allocator& allocator = fixture.allocator;
    const rocks::Name m0 = assets.Intern("m0");
    auto mesh = assets.ReadWithLods(allocator, 1, 0, SkeletonAsset);
    auto clip = MakeAnimatedClip(allocator, assets.skeleton, m0);
    REQUIRE(mesh && clip);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddMesh();
    REQUIRE(!handle.IsNull());
    auto with = [&](auto&& body) noexcept {
        return world.With<SkeletalMeshComponent>(handle, body).IsOk();
    };
    // 시험 World는 컴포넌트 Tick을 돌리지 않으므로 OnTick을 직접 부른다(다른 시험과 같다).
    uint64 frame = 0;
    auto tick = [&](double deltaSeconds) noexcept {
        return with([&](SkeletalMeshComponent& c) noexcept {
            rocks::TickContext context;
            context.deltaSeconds = deltaSeconds;
            context.frameIndex = ++frame;
            c.OnTick(context);
        });
    };
    auto armX = [](const SkeletalMeshComponent& c) noexcept {
        auto bone = c.BoneComponentTransform(1);
        return bone ? bone.Value().translation.x : -1.0;
    };
    SoftObjectRef<rocks::AnimationAsset> animation(allocator);
    REQUIRE(animation.TryAssign(ClipAsset, {}));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        // 단일 노드가 아니면 API는 Warning 뒤 무동작, 질의는 0·거짓이다.
        c.Play(true);
        CHECK(!c.IsPlaying() && !c.IsLooping() && c.Position() == 0.0f && c.PlayRate() == 0.0f);
        CHECK(ErrorOf(c.SetPosition(NAN)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetPlayRate(INFINITY)) == ErrorCode::InvalidArgument);
        // 저장 값: 위치 0.5, rate 2, loop 아님, 재생.
        REQUIRE(c.SetAnimationToPlay(animation) && c.SetInitialPosition(0.5f) &&
                c.SetInitialPlayRate(2.0f));
        c.SetInitialLooping(false);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        CHECK(c.IsPlaying() && !c.IsLooping() && c.Position() == 0.5f && c.PlayRate() == 2.0f);
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh) &&
                c.ApplyLoadedClip(ClipAsset, clip) && c.HasClipBinding());
        // binding이 생기면 바로 진행 0으로 평가한다(UE InitAnim — 0.5초 → x = 10 + 15).
        CHECK(Near(armX(c), 25.0));
    }));
    // 0.1초 × rate 2 = 0.7초 → arm x = 10 + 21.
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.7f) < 1e-5f && Near(armX(c), 31.0));
        // 커브 m0 = 0.75가 morph 가중치가 되고, override가 그 위를 덮는다.
        CHECK(c.MorphWeights().Size() == 1 && fabs(c.MorphWeights()[0] - 0.75f) < 1e-6f);
        REQUIRE(c.SetMorphTarget(m0, 0.25f));
    }));
    // 0.2초 × 2 = 0.4 → 1.1은 길이 1로 잘린다(loop 아님). 멈춤은 다음 프레임이다(UE는 진행 전
    // 시간으로 끝을 본다).
    REQUIRE(tick(0.2));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.Position() == 1.0f && c.IsPlaying() && Near(armX(c), 40.0));
        CHECK(fabs(c.MorphWeights()[0] - 0.25f) < 1e-6f);
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.Position() == 1.0f && !c.IsPlaying());
        c.ClearMorphTargets();
        // 위치는 [0, 길이]로 자른다.
        REQUIRE(c.SetPosition(5.0f));
        CHECK(c.Position() == 1.0f);
        REQUIRE(c.SetPosition(-1.0f));
        CHECK(c.Position() == 0.0f);
        // 역재생 loop: 0 − 0.25 → 0.75로 감는다.
        c.Play(true);
        REQUIRE(c.SetPlayRate(-1.0f));
        CHECK(c.IsPlaying() && c.IsLooping() && c.PlayRate() == -1.0f);
    }));
    REQUIRE(tick(0.25));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.75f) < 1e-5f && Near(armX(c), 32.5));
        // 전역 배율 2: 0.1 × 2 × −1 = −0.2.
        REQUIRE(c.SetGlobalAnimRateScale(2.0f));
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.55f) < 1e-5f);
        // 일시정지·뼈대 갱신 건너뜀·끈 애니메이션은 진행하지 않는다.
        c.SetPauseAnims(true);
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.55f) < 1e-5f);
        // 일시정지 중에도 지금 시간으로 평가한다(위치를 옮기면 pose가 따른다).
        REQUIRE(c.SetPosition(0.25f));
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.Position() == 0.25f && Near(armX(c), 17.5));
        // Tick 없이 지금 위치의 pose를 평가한다(에셋 썸네일).
        REQUIRE(c.SetPosition(0.5f, false));
        CHECK(Near(armX(c), 17.5));
        REQUIRE(c.SetMorphTarget(m0, 0.5f));
        CHECK(fabs(c.MorphWeights()[0] - 0.75f) < 1e-6f);
        c.RefreshBoneTransforms();
        CHECK(c.Position() == 0.5f && Near(armX(c), 25.0));
        CHECK(fabs(c.MorphWeights()[0] - 0.5f) < 1e-6f);
        c.ClearMorphTargets();
        REQUIRE(c.SetPosition(0.55f));
        c.SetPauseAnims(false);
        c.SetNoSkeletonUpdate(true);
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.55f) < 1e-5f);
        c.SetNoSkeletonUpdate(false);
        c.SetEnableAnimation(false);
        // 끈 동안 API는 무동작이다.
        c.Stop();
        CHECK(c.IsPlaying());
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.55f) < 1e-5f && c.IsPlaying());
        c.SetEnableAnimation(true);
        // 멈추면 시간은 그대로이고 pose는 평가한다.
        c.Stop();
        REQUIRE(c.SetPosition(0.5f));
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.Position() == 0.5f && !c.IsPlaying() && Near(armX(c), 25.0));
        // forceRefPose는 참조 pose다(커브도 비운다).
        c.SetForceRefPose(true);
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 10.0) && c.MorphWeights()[0] == 0.0f);
        c.SetForceRefPose(false);
        // SetAnimation: 위치 0·rate 1·loop 거짓·멈춤, 다른 클립이면 사본을 놓는다(참조 pose).
        c.Play(true);
        REQUIRE(c.SetAnimation(animation));
        CHECK(c.Position() == 0.0f && c.PlayRate() == 1.0f && !c.IsLooping() && !c.IsPlaying() &&
              c.LoadedClip() == clip.Get());
        SoftObjectRef<rocks::AnimationAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherClipAsset, {}));
        REQUIRE(c.SetAnimation(other));
        CHECK(c.CurrentClip().asset == OtherClipAsset && c.LoadedClip() == nullptr &&
              !c.HasClipBinding());
    }));
    REQUIRE(tick(0.1));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 10.0) && c.Position() == 0.0f);
        // PlayAnimation은 다른 모드에서도 단일 노드로 바꾸고 재생한다.
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        REQUIRE(c.PlayAnimation(animation, true));
        CHECK(c.IsSingleNodeActive() && c.IsPlaying() && c.IsLooping() &&
              c.CurrentClip().asset == ClipAsset);
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
        // OverrideAnimationData: 이미 단일 노드면 저장 필드만 바뀌고 실행 상태는 그대로다(UE).
        CHECK(ErrorOf(c.OverrideAnimationData(animation, true, true, NAN)) ==
              ErrorCode::InvalidArgument);
        REQUIRE(c.OverrideAnimationData(animation, false, false, 0.25f, 3.0f));
        CHECK(!c.InitialLooping() && !c.InitialPlaying() && c.InitialPosition() == 0.25f &&
              c.InitialPlayRate() == 3.0f && c.IsPlaying() && c.PlayRate() == 1.0f);
        // 진행 0으로 평가했다(위치 0 → 참조 위치와 같은 x = 10).
        CHECK(Near(armX(c), 10.0));
        // 다른 모드에서 OverrideAnimationData는 저장 값으로 시작한다.
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        REQUIRE(c.OverrideAnimationData(animation, true, true, 0.25f, 3.0f));
        CHECK(c.IsSingleNodeActive() && c.Position() == 0.25f && c.PlayRate() == 3.0f &&
              c.IsLooping() && c.IsPlaying());
    }));
}

// 단일 클립 LOD 전환·끈 애니메이션 메시 교체 시험이다(38.10절 CM7e2 — 리뷰 반영): 평가 목록에서
// 빠진 소켓 본은 기준 local로 돌아가고, 애니메이션이 꺼진 동안 메시 참조가 바뀌면 지금 클립·시간을
// 유지한다(UE InitAnim은 bEnableAnimation일 때만).
TEST(SkeletalMesh_SingleNodeLodSwitch) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    {
        // grip(arm)을 늘 애니메이션하지 않는 소켓으로 둔다(component 목록에만 남는다).
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* source = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr && source->sockets.Size() == 1);
        source->sockets[0].forceAlwaysAnimated = false;
        source->minLod.defaultValue = 0;
    }

    rocks::Allocator& allocator = fixture.allocator;
    // LOD 1은 root만 필요하다.
    auto mesh = assets.ReadWithLods(allocator, 2, 0, SkeletonAsset, true);
    auto clip = MakeAnimatedClip(allocator, assets.skeleton, assets.Intern("m0"));
    REQUIRE(mesh && clip);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddMesh();
    REQUIRE(!handle.IsNull());
    uint64 frame = 0;
    auto tick = [&]() noexcept {
        return world
            .With<SkeletalMeshComponent>(handle,
                                         [&](SkeletalMeshComponent& c) noexcept {
                                             rocks::TickContext context;
                                             context.deltaSeconds = 0.1;
                                             context.frameIndex = ++frame;
                                             c.OnTick(context);
                                         })
            .IsOk();
    };
    auto armX = [](const SkeletalMeshComponent& c) noexcept {
        auto bone = c.BoneComponentTransform(1);
        return bone ? bone.Value().translation.x : -1.0;
    };
    SoftObjectRef<rocks::AnimationAsset> animation(allocator);
    REQUIRE(animation.TryAssign(ClipAsset, {}));
    CHECK(world.With<SkeletalMeshComponent>(handle, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetAnimationToPlay(animation) && c.SetInitialPosition(0.7f));
        c.SetInitialPlaying(false);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        SoftObjectRef<SkinnedAsset> hero(allocator);
        REQUIRE(hero.TryAssign(HeroAsset, {}));
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh) &&
                c.ApplyLoadedClip(ClipAsset, clip));
    }));
    REQUIRE(tick());
    CHECK(world.With<SkeletalMeshComponent>(handle, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.PredictedLod() == 0 && Near(armX(c), 31.0));
        // LOD 1 강제(UE ForcedLodModel 2 = LOD 1).
        REQUIRE(c.SetForcedLodModel(2));
    }));
    REQUIRE(tick());
    CHECK(world.With<SkeletalMeshComponent>(handle, [&](SkeletalMeshComponent& c) noexcept {
        // arm은 평가 목록 밖이라 기준 local(x = 10)이다.
        CHECK(c.PredictedLod() == 1 && Near(armX(c), 10.0));
        REQUIRE(c.SetForcedLodModel(0));
        // 애니메이션을 끈 동안 메시 참조가 바뀌면 지금 클립·시간을 유지한다.
        c.SetEnableAnimation(false);
        SoftObjectRef<rocks::AnimationAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherClipAsset, {}));
        REQUIRE(c.SetAnimationToPlay(other));
        SoftObjectRef<SkinnedAsset> villain(allocator);
        REQUIRE(villain.TryAssign(VillainAsset, {}));
        REQUIRE(c.SetSkinnedAsset(villain));
        CHECK(c.IsSingleNodeActive() && c.CurrentClip().asset == ClipAsset &&
              c.LoadedClip() == clip.Get());
        c.SetEnableAnimation(true);
        CHECK(c.Position() == 0.7f && c.CurrentClip().asset == ClipAsset);
    }));
}

// 단일 클립 이벤트·시작 평가·숨은 본·follower 커브 시험이다(38.10절 CM7e3): 진행 구간 이벤트가
// Triggered → Ended → Began → Ticked로 나고, 발행을 끄면 그 프레임은 건너뛰며, SetPosition 이벤트,
// 클립 바뀜·단일 노드 끝은 활성 구간을 끝낸다. useRefPoseOnInitAnim·숨은 본 빼기·leader 커브.
TEST(SkeletalMesh_SingleNodeEvents) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    SettingsFixture settings(fixture);
    REQUIRE(settings.ready);
    SkinnedAssets assets(fixture);
    REQUIRE(assets.ready);
    {
        // arm 소켓을 늘 애니메이션하지 않게 둔다(숨기면 평가 목록에서 빠진다).
        auto borrowed = assets.Write();
        rocks::SkeletalMesh* source = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr && source->sockets.Size() == 1);
        source->sockets[0].forceAlwaysAnimated = false;
    }

    rocks::Allocator& allocator = fixture.allocator;
    const rocks::Name m0 = assets.Intern("m0");
    const rocks::Name step = assets.Intern("step");
    const rocks::Name swing = assets.Intern("swing");
    auto mesh = assets.ReadWithLods(allocator, 1, 0, SkeletonAsset);
    auto clip = MakeAnimatedClip(allocator, assets.skeleton, m0, step, swing);
    REQUIRE(mesh && clip && clip->events.Size() == 2);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle handle = fixture.AddMesh();
    const ObjectHandle follower = fixture.AddMesh();
    REQUIRE(!handle.IsNull() && !follower.IsNull());
    uint64 frame = 0;
    auto tickOf = [&](ObjectHandle target, double deltaSeconds) noexcept {
        return world
            .With<SkeletalMeshComponent>(target,
                                         [&](SkeletalMeshComponent& c) noexcept {
                                             rocks::TickContext context;
                                             context.deltaSeconds = deltaSeconds;
                                             context.frameIndex = ++frame;
                                             c.OnTick(context);
                                         })
            .IsOk();
    };
    auto tick = [&](double deltaSeconds) noexcept { return tickOf(handle, deltaSeconds); };
    auto with = [&](auto&& body) noexcept {
        return world.With<SkeletalMeshComponent>(handle, body).IsOk();
    };
    auto armX = [](const SkeletalMeshComponent& c) noexcept {
        auto bone = c.BoneComponentTransform(1);
        return bone ? bone.Value().translation.x : -1.0;
    };
    struct Recorded {
        rocks::ClipEventPhase phase = rocks::ClipEventPhase::Triggered;
        rocks::Name name;
        uint64 instanceId = 0;
    };
    constexpr usize RecorderCapacity = 32;
    struct Recorder {
        Recorded entries[RecorderCapacity];
        usize count = 0;
    } recorder;
    auto last = [&]() noexcept -> const Recorded& {
        return recorder.entries[recorder.count == 0 ? 0 : recorder.count - 1];
    };
    SoftObjectRef<rocks::AnimationAsset> animation(allocator);
    REQUIRE(animation.TryAssign(ClipAsset, {}));
    SoftObjectRef<SkinnedAsset> hero(allocator);
    REQUIRE(hero.TryAssign(HeroAsset, {}));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetAnimationToPlay(animation) && c.SetInitialPosition(0.2f));
        c.SetInitialPlaying(true);
        c.SetUseRefPoseOnInitAnim(true);
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh) &&
                c.ApplyLoadedClip(ClipAsset, clip));
        // useRefPoseOnInitAnim: 시작 평가를 건너뛴다(참조 pose).
        CHECK(Near(armX(c), 10.0));
    }));
    REQUIRE(tick(0.0));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 16.0));
        // 기본 Tick 옵션(AlwaysTickPoseAndRefreshBones)은 숨은 본도 평가한다(UE
        // ExcludeHiddenBones).
        REQUIRE(c.HideBone(1));
    }));
    REQUIRE(tick(0.0));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 16.0));
        // 다른 옵션이면 숨은 본은 평가에서 빠진다(기준 local).
        c.SetVisibilityBasedPoseTick(rocks::VisibilityBasedPoseTick::AlwaysTickPose);
    }));
    REQUIRE(tick(0.0));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 10.0));
        REQUIRE(c.UnHideBone(1));
        c.SetVisibilityBasedPoseTick(rocks::VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
    }));
    REQUIRE(tick(0.0));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(Near(armX(c), 16.0) && recorder.count == 0);
        REQUIRE(c.clipEvent.TryAddLambda(
            [&recorder](WeakObjectRef<SkeletalMeshComponent>,
                        const rocks::SkeletalMeshClipEvent& event) noexcept {
                if (recorder.count < RecorderCapacity) {
                    recorder.entries[recorder.count++] =
                        Recorded{event.phase, event.name, event.instanceId};
                }
            }));
    }));
    // 0.2 → 0.4: 일반 이벤트 step(0.3).
    REQUIRE(tick(0.2));
    CHECK(recorder.count == 1 && last().phase == rocks::ClipEventPhase::Triggered &&
          last().name == step && last().instanceId == 0);
    // 0.4 → 0.6: swing 시작(같은 프레임에 진행도 — UE NotifyBegin 뒤 NotifyTick), 0.6 → 0.65:
    // 진행, 0.65 → 0.85: 진행(구간과 겹침), 0.85 → 0.95: 끝.
    REQUIRE(tick(0.2));
    REQUIRE(recorder.count == 3);
    const uint64 swingId = recorder.entries[1].instanceId;
    CHECK(recorder.entries[1].phase == rocks::ClipEventPhase::Began &&
          recorder.entries[1].name == swing && swingId != 0);
    CHECK(last().phase == rocks::ClipEventPhase::Ticked && last().instanceId == swingId);
    REQUIRE(tick(0.05));
    CHECK(recorder.count == 4 && last().phase == rocks::ClipEventPhase::Ticked &&
          last().instanceId == swingId);
    REQUIRE(tick(0.2));
    CHECK(recorder.count == 5 && last().phase == rocks::ClipEventPhase::Ticked);
    REQUIRE(tick(0.1));
    CHECK(recorder.count == 6 && last().phase == rocks::ClipEventPhase::Ended &&
          last().instanceId == swingId);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        // 발행을 끄면 그 프레임 이벤트를 버린다.
        REQUIRE(c.SetPosition(0.55f, false));
        c.SetSuppressNotifyEventDispatch(true);
    }));
    REQUIRE(tick(0.1));
    CHECK(recorder.count == 6);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        CHECK(fabs(c.Position() - 0.65f) < 1e-5f);
        c.SetSuppressNotifyEventDispatch(false);
    }));
    REQUIRE(tick(0.01));
    CHECK(recorder.count == 8 && recorder.entries[6].phase == rocks::ClipEventPhase::Began);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        // 다른 클립으로 바꾸면 활성 구간이 끝난다.
        const uint64 began = last().instanceId;
        SoftObjectRef<rocks::AnimationAsset> other(allocator);
        REQUIRE(other.TryAssign(OtherClipAsset, {}));
        REQUIRE(c.SetAnimation(other));
        CHECK(recorder.count == 9 && last().phase == rocks::ClipEventPhase::Ended &&
              last().instanceId == began);
        // SetPosition(fireEvents)는 이전 → 새 위치 구간을 바로 낸다(UE
        // SetPositionWithPreviousTime).
        REQUIRE(c.SetAnimation(animation) && c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(!c.IsPlaying());
        CHECK(c.Position() == 0.0f);
        CHECK(recorder.count == 9);
        CHECK(c.LoadedClip() == clip.Get() && c.HasClipBinding());
        REQUIRE(c.SetPosition(0.4f));
        CHECK(recorder.count == 10);
        CHECK(last().phase == rocks::ClipEventPhase::Triggered && last().name == step);
        REQUIRE(c.SetPosition(0.0f, false));
        REQUIRE(c.SetPosition(0.6f, false));
    }));
    // 멈춤(진행 0)에도 걸친 구간 이벤트는 시작한다.
    REQUIRE(tick(0.1));
    CHECK(recorder.count == 12 && recorder.entries[10].phase == rocks::ClipEventPhase::Began);
    // 일시정지는 발행하지 않는다(UE ShouldTickPose 거짓 — TriggerAnimNotifies 없음).
    CHECK(with([](SkeletalMeshComponent& c) noexcept { c.SetPauseAnims(true); }));
    REQUIRE(tick(0.1));
    CHECK(recorder.count == 12);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(false);
        // 단일 노드가 끝나면(모드 바꿈) 활성 구간이 끝난다.
        c.SetAnimationMode(rocks::AnimationMode::AnimationCustomMode);
        CHECK(recorder.count == 13 && last().phase == rocks::ClipEventPhase::Ended);
        // follower 커브를 보려고 단일 노드를 다시 시작한다(위치 0.2, 재생).
        c.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
        REQUIRE(c.ApplyLoadedClip(ClipAsset, clip));
    }));
    REQUIRE(tick(0.0));
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetSkinnedAsset(hero) && c.ApplyLoadedSkinnedMesh(HeroAsset, mesh));
        REQUIRE(c.SetLeaderPoseComponent(handle));
    }));
    // leader 커브는 propagateCurvesToFollowers일 때만 follower morph로 간다.
    REQUIRE(tickOf(follower, 0.1));
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.MorphWeights().Size() == 1 && c.MorphWeights()[0] == 0.0f);
    }));
    CHECK(with([](SkeletalMeshComponent& c) noexcept { c.SetPropagateCurvesToFollowers(true); }));
    REQUIRE(tickOf(follower, 0.1));
    CHECK(world.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        CHECK(c.MorphWeights().Size() == 1 && fabs(c.MorphWeights()[0] - 0.75f) < 1e-6f);
    }));
    // 처리기 안 클립 교체: 이번 프레임 목록(시작·진행)을 다 낸 뒤 같은 instanceId로 끝을 낸다.
    struct Reentry {
        SkeletalMeshComponent* mesh = nullptr;
        const SoftObjectRef<rocks::AnimationAsset>* clip = nullptr;
        bool armed = false;
    } reentry;
    SoftObjectRef<rocks::AnimationAsset> other(allocator);
    REQUIRE(other.TryAssign(OtherClipAsset, {}));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(fabs(c.Position() - 0.2f) < 1e-6f && c.IsPlaying());
        reentry = Reentry{&c, &other, true};
        REQUIRE(c.clipEvent.TryAddLambda(
            [&reentry](WeakObjectRef<SkeletalMeshComponent>,
                       const rocks::SkeletalMeshClipEvent& event) noexcept {
                if (reentry.armed && event.phase == rocks::ClipEventPhase::Triggered) {
                    reentry.armed = false;
                    CHECK(reentry.mesh->SetAnimation(*reentry.clip));
                }
            }));
    }));
    const usize beforeReentry = recorder.count;
    // 0.2 → 0.6: step(처리기가 클립을 바꿈) → swing 시작 → 진행 → 끝.
    REQUIRE(tick(0.4));
    REQUIRE(recorder.count == beforeReentry + 4);
    CHECK(recorder.entries[beforeReentry].phase == rocks::ClipEventPhase::Triggered);
    CHECK(recorder.entries[beforeReentry + 1].phase == rocks::ClipEventPhase::Began);
    CHECK(recorder.entries[beforeReentry + 2].phase == rocks::ClipEventPhase::Ticked);
    CHECK(last().phase == rocks::ClipEventPhase::Ended &&
          last().instanceId == recorder.entries[beforeReentry + 1].instanceId);
    // 발행 밖 SetAnimation이 낸 Ended의 처리기가 클립을 바꾸면 그 요청이 남는다(바깥이 덮지
    // 않는다).
    SoftObjectRef<rocks::AnimationAsset> third(allocator);
    REQUIRE(third.TryAssign(ThirdClipAsset, {}));
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetAnimation(animation) && c.ApplyLoadedClip(ClipAsset, clip));
        REQUIRE(c.SetPosition(0.6f, false));
    }));
    REQUIRE(tick(0.0));
    REQUIRE(recorder.count == beforeReentry + 6);
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        reentry = Reentry{&c, &third, true};
        REQUIRE(c.clipEvent.TryAddLambda(
            [&reentry](WeakObjectRef<SkeletalMeshComponent>,
                       const rocks::SkeletalMeshClipEvent& event) noexcept {
                if (reentry.armed && event.phase == rocks::ClipEventPhase::Ended) {
                    reentry.armed = false;
                    CHECK(reentry.mesh->SetAnimation(*reentry.clip));
                }
            }));
        REQUIRE(c.SetAnimation(other));
        CHECK(recorder.count == beforeReentry + 7 && last().phase == rocks::ClipEventPhase::Ended);
        CHECK(c.CurrentClip().asset == ThirdClipAsset);
        // 처리기가 바꾼 뒤 늦게 온 옛 사본은 버린다.
        CHECK(ErrorOf(c.ApplyLoadedClip(OtherClipAsset, clip)) == ErrorCode::InvalidArgument);
    }));
    // 해제(파괴)도 활성 구간을 끝낸다(UE OnUnregister → UninitializeAnimation).
    CHECK(with([&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.SetAnimation(animation) && c.ApplyLoadedClip(ClipAsset, clip));
        REQUIRE(c.SetPosition(0.6f, false));
    }));
    REQUIRE(tick(0.0));
    REQUIRE(recorder.count == beforeReentry + 9);
    const uint64 destroyedId = recorder.entries[beforeReentry + 7].instanceId;
    REQUIRE(world.DestroyComponent(handle));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(recorder.count == beforeReentry + 10 && last().phase == rocks::ClipEventPhase::Ended &&
          last().instanceId == destroyedId);
}

TEST(SkeletalMesh_Actor) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    rocks::World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto placed = world.SpawnActor<rocks::SkeletalMeshActor>();
    REQUIRE(placed);
    auto root = world.With<rocks::SkeletalMeshActor>(placed.Value(),
                                                     [](rocks::SkeletalMeshActor& actor) noexcept {
                                                         CHECK(actor.ShouldDoAnimNotifies());
                                                         actor.SetShouldDoAnimNotifies(false);
                                                         CHECK(!actor.ShouldDoAnimNotifies());
                                                         return actor.SkeletalMeshComponentHandle();
                                                     });
    REQUIRE(root && !root.Value().IsNull());
    auto actorRoot = world.With<rocks::Actor>(
        placed.Value(), [](rocks::Actor& actor) noexcept { return actor.RootComponent(); });
    CHECK(actorRoot && actorRoot.Value() == root.Value());
    CHECK(world.With<SkeletalMeshComponent>(root.Value(), [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.CollisionProfileName() == rocks::StringView("PhysicsActor"));
        CHECK(c.VisibilityBasedPoseTick() == VisibilityBasedPoseTick::AlwaysTickPose);
    }));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::skinned_mesh_component_tests_file
