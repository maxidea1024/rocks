#include "SlotLayerRig.h"

#include <Animation/Composition/CompositionBlendMode.h>
#include <AnimationRuntime/InertialOffset.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 컴포넌트의 관성 블렌드 시험이다(Docs/Design/AnimationComposition 7.4절). 관성 블렌드의 시간은
// 모두 0.25초다. 차이를 줄이는 식은 PoseInertializerTests.cpp가 본다.
namespace rocks::test {
namespace skeletal_mesh_inertial_blend_tests_file {

using namespace composition_component_fixture;
namespace mesh_fixture = skinned_mesh_component_tests_file;

using mesh_fixture::HeroAsset;

// 시험에 쓰는 재생의 pose다.
constexpr float PlayedRoot = 2.0f;
constexpr float PlayedArm = 30.0f;
constexpr double WholeBlend = 0.25;

// from에서 to로 바꾸고 seconds가 지난 값이다. speed는 바꾸기 전에 초당 변하던 양이다.
float Blended(float from, float to, float speed = 0.0f, double seconds = HalfBlend) noexcept {
    const float sign = from < to ? -1.0f : 1.0f;
    return to + sign * EvaluateInertialOffset(math::Abs(from - to), speed * sign,
                                              static_cast<float>(seconds), BlendTime);
}

struct InertialRig : SlotRig {
    MutableComposition Inertial(bool in, bool out, float morph = -1.0f) noexcept {
        const MutableComposition data = Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm, morph);
        if (data && in) {
            data->blendIn.mode = CompositionBlendMode::Inertial;
        }

        if (data && out) {
            data->blendOut.mode = CompositionBlendMode::Inertial;
        }

        return data;
    }

    // 참조 pose에서 재생으로 넘어가고 seconds가 지난 pose인지다.
    bool IsPlayedFromReference(double seconds) noexcept {
        return IsPose(Blended(0.0f, PlayedRoot, 0.0f, seconds),
                      Blended(ReferenceArm, PlayedArm, 0.0f, seconds));
    }

    bool IsReturningToReference(double seconds) noexcept {
        return IsPose(Blended(PlayedRoot, 0.0f, 0.0f, seconds),
                      Blended(PlayedArm, ReferenceArm, 0.0f, seconds));
    }

    bool StopAll(const Optional<AnimationCompositionBlendOverride>& blend = {}) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.StopAllAnimationCompositions(blend).IsOk();
        });
    }
};

AnimationCompositionBlendOverride InertialOverride() noexcept {
    AnimationCompositionBlendOverride blend;
    blend.time = BlendTime;
    blend.mode = CompositionBlendMode::Inertial;
    return blend;
}

// 처음 재생: 참조 pose에서 이어진다. 가중은 바로 1이다.
TEST(SkeletalMeshInertialBlend_FromReference) {
    InertialRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Inertial(true, false)));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull());
    CHECK(rig.IsReference());
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPlayedFromReference(HalfBlend));
    const auto status = rig.Status(handle);
    CHECK(status && status->weight == 1.0f);
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(PlayedRoot, PlayedArm));
}

// 정지: 재생은 바로 끝나고, 재생이 없어도 pose는 참조 pose까지 이어진다. 그 뒤의 재생은 참조
// pose에서 다시 시작한다.
TEST(SkeletalMeshInertialBlend_ToReference) {
    InertialRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Inertial(false, true)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5) && rig.Tick(0.5));
    CHECK(rig.IsPose(PlayedRoot, PlayedArm));
    REQUIRE(rig.StopAll() && rig.Tick(HalfBlend));
    CHECK(rig.recorder.Has(AllEnded()));
    CHECK(rig.IsReturningToReference(HalfBlend));
    // 본 질의는 목표 자세를 준다.
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        constexpr uint16 Bones[] = {Arm};
        Transform3f at[1];
        return c.EvaluateAnimationBones(Bones, at).IsOk() &&
               Near(at[0].translation.x, ReferenceArm, PoseTolerance);
    }));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsReference());
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsReference());

    AnimationCompositionPlayOptions options;
    options.blendIn = InertialOverride();
    REQUIRE(!rig.Play(Attack, options).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPlayedFromReference(HalfBlend));
}

// 스스로 블렌드 아웃: 1.75초에 끝나고 참조 pose로 이어진다.
TEST(SkeletalMeshInertialBlend_AutoBlendOut) {
    InertialRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Inertial(false, true)));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && rig.Tick(0.5) && rig.Tick(1.1875));
    CHECK(rig.IsPose(PlayedRoot, PlayedArm));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(!rig.Status(handle) && rig.IsReturningToReference(HalfBlend));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsReference());
}

// 멈춘 단일 클립에서 넘어간다. 커브도 이어진다. 끝나면 단일 클립으로 이어진다.
TEST(SkeletalMeshInertialBlend_OverSingleClip) {
    constexpr float HeldArm = 25.0f;
    constexpr float PlayedMorph = 0.25f;
    InertialRig rig;
    REQUIRE(rig.ready && rig.HoldClip(0.5f) && rig.Tick(HalfBlend) &&
            rig.Apply(Attack, rig.Inertial(true, true, PlayedMorph)));
    CHECK(rig.IsPose(0.0f, HeldArm) && rig.IsMorph(ClipMorph));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(Blended(0.0f, PlayedRoot), Blended(HeldArm, PlayedArm)));
    CHECK(rig.IsMorph(Blended(ClipMorph, PlayedMorph)));
    REQUIRE(rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(PlayedRoot, PlayedArm) && rig.IsMorph(PlayedMorph));
    REQUIRE(rig.StopAll() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(Blended(PlayedRoot, 0.0f), Blended(PlayedArm, HeldArm)));
    CHECK(rig.IsMorph(Blended(PlayedMorph, ClipMorph)));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, HeldArm) && rig.IsMorph(ClipMorph));
}

// 관성 블렌드를 쓰는 에셋이 로드돼 있으면 앞의 pose를 기억하므로 움직이던 속도를 잇는다. 재생
// 설정으로만 쓰면 기억한 것이 없어 속도 없이 시작한다.
TEST(SkeletalMeshInertialBlend_KeepsSpeed) {
    // 단일 클립의 arm은 10에서 초당 30만큼 움직인다.
    constexpr float ClipSpeed = 30.0f;
    constexpr float LastArm = 17.5f;
    for (const bool isLoadedEarly : {true, false}) {
        InertialRig rig;
        REQUIRE(rig.ready && rig.HoldClip());
        REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
            c.Play(true);
            return true;
        }));
        REQUIRE(rig.Apply(Attack, rig.Inertial(isLoadedEarly, false)) && rig.Tick(HalfBlend) &&
                rig.Tick(HalfBlend));
        CHECK(rig.IsPose(0.0f, LastArm));
        AnimationCompositionPlayOptions options;
        if (!isLoadedEarly) {
            options.blendIn = InertialOverride();
        }

        REQUIRE(!rig.Play(Attack, options).IsNull() && rig.Tick(HalfBlend));
        const float speed = isLoadedEarly ? ClipSpeed : 0.0f;
        CHECK(rig.IsPose(Blended(0.0f, PlayedRoot), Blended(LastArm, PlayedArm, speed)));
        // 두 경우는 구분된다.
        CHECK(
            !rig.IsPose(Blended(0.0f, PlayedRoot), Blended(LastArm, PlayedArm, ClipSpeed - speed)));
    }
}

// Tick 밖의 평가는 시간이 흐르지 않으므로 pose가 그대로다.
TEST(SkeletalMeshInertialBlend_EvaluatesOutsideTick) {
    InertialRig rig;
    REQUIRE(rig.ready && rig.HoldClip() && rig.Tick(HalfBlend) &&
            rig.Apply(Attack, rig.Inertial(true, true)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPlayedFromReference(HalfBlend));
    // 단일 클립 모드를 끝내면 바로 다시 평가한다.
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAnimationMode(AnimationMode::AnimationBlueprint);
        return true;
    }));
    CHECK(rig.IsPlayedFromReference(HalfBlend));
    REQUIRE(rig.Tick(HalfBlend) && rig.StopAll() && rig.Tick(HalfBlend));
    CHECK(rig.IsReturningToReference(HalfBlend));
}

// Tick 밖의 평가가 끼어도 줄어들던 속도를 잇는다. 단일 클립은 arm을 10에서 초당 30씩 옮긴다.
TEST(SkeletalMeshInertialBlend_KeepsSpeedOutsideTick) {
    constexpr float ClipSpeed = 30.0f;
    constexpr float LastArm = 17.5f;
    InertialRig rig;
    REQUIRE(rig.ready && rig.HoldClip() && rig.Apply(Attack, rig.Inertial(true, false)));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.Play(true);
        return true;
    }));
    REQUIRE(rig.Tick(HalfBlend) && rig.Tick(HalfBlend) && rig.Tick(0.0) && rig.Tick(0.0));
    CHECK(rig.IsPose(0.0f, LastArm));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(Blended(0.0f, PlayedRoot), Blended(LastArm, PlayedArm, ClipSpeed)));
}

// 같은 프레임에 단일 클립이 바뀌어도 앞서 보이던 pose와 커브에서 잇는다.
TEST(SkeletalMeshInertialBlend_ClipLoadsWhileRequested) {
    constexpr float HeldArm = 25.0f;
    constexpr float PlayedMorph = 0.25f;
    InertialRig rig;
    REQUIRE(rig.ready && rig.HoldClip(0.5f) && rig.Tick(HalfBlend) &&
            rig.Apply(Attack, rig.Inertial(false, false, PlayedMorph)));
    CHECK(rig.IsPose(0.0f, HeldArm) && rig.IsMorph(ClipMorph));
    // 재생 설정으로만 쓰므로 기억한 pose가 없다.
    AnimationCompositionPlayOptions options;
    options.blendIn = InertialOverride();
    REQUIRE(!rig.Play(Attack, options).IsNull() && rig.HoldClip(0.0f) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(Blended(0.0f, PlayedRoot), Blended(HeldArm, PlayedArm)));
    CHECK(rig.IsMorph(Blended(ClipMorph, PlayedMorph)));
}

// leader를 따르다 풀면 참조 pose에서 이어진다. 따르기 전의 자기 pose는 쓰지 않는다.
TEST(SkeletalMeshInertialBlend_AfterLeader) {
    enum class Order : uint8 {
        Unticked,
        Ticked,
        // 재생하고 같은 프레임에 따른다. 요청은 풀 때까지 기다린다.
        PlayedFirst
    };
    for (const Order order : {Order::Unticked, Order::Ticked, Order::PlayedFirst}) {
        InertialRig rig;
        REQUIRE(rig.ready && rig.HoldClip(0.5f) && rig.Apply(Attack, rig.Inertial(true, true)) &&
                rig.Tick(HalfBlend));
        const ObjectHandle leader = rig.fixture.AddMesh();
        const auto follow = [&](ObjectHandle target) noexcept {
            return rig.With([&](SkeletalMeshComponent& c) noexcept {
                return c.SetLeaderPoseComponent(target).IsOk();
            });
        };
        const bool isPlayedFirst = order == Order::PlayedFirst;
        REQUIRE(!isPlayedFirst || !rig.Play(Attack).IsNull());
        REQUIRE(!leader.IsNull() && follow(leader));
        REQUIRE(order == Order::Unticked || (rig.Tick(HalfBlend) && rig.Tick(HalfBlend)));
        REQUIRE(follow(ObjectHandle{}));
        CHECK(rig.IsReference());
        REQUIRE((isPlayedFirst || !rig.Play(Attack).IsNull()) && rig.Tick(HalfBlend));
        CHECK(rig.IsPlayedFromReference(HalfBlend));
    }
}

// 보이지 않을 때 재생 중에만 pose를 계산하는 컴포넌트도 관성 블렌드를 끝까지 한다.
TEST(SkeletalMeshInertialBlend_FinishesWhenHidden) {
    InertialRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Inertial(false, true)));
    rig.fixture.world->SetDedicatedServer(true);
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetVisibilityBasedPoseTick(
            VisibilityBasedPoseTick::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying);
        return true;
    }));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5) && rig.Tick(0.5));
    CHECK(rig.IsPose(PlayedRoot, PlayedArm));
    REQUIRE(rig.StopAll() && rig.Tick(HalfBlend));
    CHECK(rig.IsReturningToReference(HalfBlend));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsReference());
}

// 새 메시나 참조 pose로 바뀌면 진행 중이던 것과 기억한 pose를 버린다.
TEST(SkeletalMeshInertialBlend_Forgets) {
    InertialRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Inertial(true, true)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsReference());
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsReference());

    const auto forceReference = [&](bool force) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetForceRefPose(force);
            return true;
        });
    };
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5) && rig.StopAll() && rig.Tick(HalfBlend));
    CHECK(rig.IsReturningToReference(HalfBlend));
    REQUIRE(forceReference(true) && rig.Tick(HalfBlend * 0.5));
    CHECK(rig.IsReference());
    REQUIRE(forceReference(false) && rig.Tick(HalfBlend * 0.25));
    CHECK(rig.IsReference());
}

// 컴포넌트가 옮겨지면: 그냥 옮기면 component 공간에서, 다른 Actor에 붙으면 월드 공간에서 root를
// 잇는다. 텔레포트하면 관성 블렌드를 하지 않는다.
TEST(SkeletalMeshInertialBlend_ComponentMoves) {
    constexpr float Moved = 100.0f;
    constexpr double Teleported = 1000.0;
    enum class Move : uint8 {
        Relative,
        Attached,
        Teleported
    };
    for (const Move move : {Move::Relative, Move::Attached, Move::Teleported}) {
        InertialRig rig;
        REQUIRE(rig.ready && rig.HoldClip() && rig.Apply(Attack, rig.Inertial(true, false)));
        World& world = *rig.fixture.world;
        const ObjectHandle vehicle = rig.fixture.AddMesh();
        for (const ObjectHandle component : {rig.component, vehicle}) {
            const auto owner = world.With<SceneComponent>(
                component, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
            REQUIRE(owner && world.With<Actor>(owner.Value(), [&](Actor& actor) noexcept {
                return actor.SetRootComponent(component);
            }));
        }

        REQUIRE(rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
        const bool isAttached = move == Move::Attached;
        const double distance = move == Move::Teleported ? Teleported : Moved;
        REQUIRE(world.With<SceneComponent>(
            isAttached ? vehicle : rig.component, [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeLocation(Vec3d(distance, 0.0, 0.0));
            }));
        if (isAttached) {
            REQUIRE(rig.With(
                [&](SkeletalMeshComponent& c) noexcept { return c.AttachTo(vehicle).IsOk(); }));
        }

        REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
        if (move == Move::Teleported) {
            CHECK(rig.IsPose(PlayedRoot, PlayedArm));
        } else {
            // 붙기 전의 root는 새 component 공간에서 −100에 있었다.
            CHECK(rig.IsPose(Blended(isAttached ? -Moved : 0.0f, PlayedRoot),
                             Blended(ReferenceArm, PlayedArm)));
        }
    }
}

// 할당에 실패한 프레임은 관성 블렌드 없이 목표 pose다. 다음 프레임도 정상이다.
TEST(SkeletalMeshInertialBlend_AllocationFailures) {
    constexpr uint64 MaxAttempts = 256;
    constexpr double Short = 0.0625;
    bool finished = false;
    uint32 fellBack = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        InertialRig rig;
        // 재생 설정으로만 쓰므로 평가하는 중에 처음 만든다.
        REQUIRE(rig.ready && rig.HoldClip() && rig.Tick(HalfBlend) &&
                rig.Apply(Attack, rig.Inertial(false, false, 0.25f)));
        AnimationCompositionPlayOptions options;
        options.blendIn = InertialOverride();
        const Handle handle = rig.Play(Attack, options);
        REQUIRE(!handle.IsNull());
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool ticked = rig.Tick(Short);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        REQUIRE(ticked);
        const bool isBlending = rig.IsPlayedFromReference(Short);
        CHECK(isBlending || !finished);
        fellBack += rig.IsPose(PlayedRoot, PlayedArm) ? 1 : 0;
        REQUIRE(rig.Tick(WholeBlend) && rig.Tick(WholeBlend));
        CHECK(rig.IsPose(PlayedRoot, PlayedArm) && rig.IsMorph(0.25f));
    }

    CHECK(finished && fellBack > 0);
}

} // namespace skeletal_mesh_inertial_blend_tests_file
} // namespace rocks::test
