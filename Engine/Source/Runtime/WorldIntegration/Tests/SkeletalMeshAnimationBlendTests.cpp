#include "AnimationBlendComponentRig.h"

#include <Platform/PlatformMath.h>

#include <Base/InitializerList.h>

// 컴포넌트가 애니메이션 블렌드를 재생하는 시험이다(Docs/Design/AnimationBlend 6.6, 8.2절): 입력과
// 위치, 에셋 교체, 이벤트, 컴포지션, 상태를 끝내는 경우.
namespace rocks::test {
namespace skeletal_mesh_animation_blend_tests_file {

using namespace blend_component_fixture;
using Phase = ClipEventPhase;

constexpr float PlayedArm = 60.0f;

// 로드 전에 준 입력과 위치로 시작한다. 길이는 1이고 위치는 0에서 1이다.
TEST(SkeletalMeshBlend_BeforeLoad) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    const auto reference = rig.Reference(BlendAsset);
    REQUIRE(blend && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.PlayAnimation(reference, true).IsOk() &&
               c.SetAnimationBlendInput(Vec2(0.5f, 0.0f)).IsOk() && c.SetPosition(0.25f).IsOk();
    }));
    CHECK(rig.IsReference() && !rig.HasBlend());
    // 로드하는 동안에는 시간이 흐르지 않는다.
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsAtPosition(0.25f));
    REQUIRE(rig.ApplyBlend(blend));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const Optional<float> length = c.AnimationLength();
        return length && *length == 1.0f && c.LoadedClip() == nullptr && c.HasClipBinding() &&
               c.LoadedAnimationBlend() == blend.Get() && c.CurrentClip().asset == BlendAsset &&
               c.SmoothedAnimationBlendInput().x == 0.5f;
    }));
    // 로드하자마자 평가한다.
    CHECK(rig.IsPose(0.0f, ArmAt(0.5f)) && rig.IsAtPosition(0.25f));
    REQUIRE(rig.Tick(0.375));
    CHECK(rig.IsAtPosition(0.25f + 0.375f / LengthAt(0.5f)) && rig.IsPose(0.0f, ArmAt(0.5f)));

    // 로드 전의 위치가 1을 넘으면 1로 자른다.
    BlendRig beyond;
    REQUIRE(beyond.ready);
    const auto again = beyond.Reference(BlendAsset);
    REQUIRE(beyond.With([&](SkeletalMeshComponent& c) noexcept {
        return c.PlayAnimation(again, false).IsOk() && c.SetPosition(5.0f).IsOk();
    }) && beyond.ApplyBlend(beyond.NewBlend()));
    CHECK(beyond.IsAtPosition(1.0f));
}

// 시작 설정의 입력과 위치로 시작하고, 단일 재생을 끝내면 참조 pose로 돌아간다.
TEST(SkeletalMeshBlend_InitialSettings) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    const auto reference = rig.Reference(BlendAsset);
    REQUIRE(blend && rig.With([&](SkeletalMeshComponent& c) noexcept {
        c.SetInitialPlaying(true);
        c.SetInitialLooping(true);
        const bool set = c.SetAnimationToPlay(reference).IsOk() &&
                         c.SetInitialPosition(0.5f).IsOk() &&
                         c.SetInitialBlendInput(Vec2(1.0f, 0.0f)).IsOk();
        c.SetAnimationMode(AnimationMode::AnimationSingleNode);
        return set;
    }));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(rig.ApplyBlend(blend));
        CHECK(rig.IsPose(0.0f, FastArm) && rig.IsAtPosition(0.5f) && rig.IsPlaying());
        REQUIRE(rig.SetInput(0.0f) && rig.Tick(0.25));
        CHECK(rig.IsPose(0.0f, SlowArm) && rig.IsAtPosition(0.75f));
        REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
            c.SetAnimationMode(AnimationMode::AnimationCustomMode);
            return c.LoadedAnimationBlend() == nullptr && c.Position() == 0.0f &&
                   c.AnimationBlendInput() == Vec2() && !c.AnimationLength();
        }));
        CHECK(rig.IsReference());
        REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
            c.SetAnimationMode(AnimationMode::AnimationSingleNode);
            return c.AnimationBlendInput() == Vec2(1.0f, 0.0f);
        }));
    }
}

// 시간이 흐르기 전의 입력은 완화하지 않고, 그 뒤의 입력은 완화한다.
TEST(SkeletalMeshBlend_SmoothedInput) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend);
    blend->axes[0].smoothing = AnimationBlendSmoothing::Exponential;
    blend->axes[0].smoothingTime = 0.5f;
    REQUIRE(rig.PlayBlend(blend, 1.0f) && rig.Tick(0.0));
    CHECK(rig.IsPose(0.0f, FastArm));
    REQUIRE(rig.SetInput(0.5f) && rig.Tick(0.125));
    CHECK(rig.IsPose(0.0f, ArmAt(0.5f)));

    const auto smoothed = [&]() noexcept {
        float value = -1.0f;
        (void)rig.With([&](SkeletalMeshComponent& c) noexcept {
            value = c.SmoothedAnimationBlendInput().x;
            return true;
        });
        return value;
    };
    REQUIRE(rig.SetInput(1.0f));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.AnimationBlendInput() == Vec2(1.0f, 0.0f);
    }));
    CHECK(smoothed() == 0.5f);
    REQUIRE(rig.Tick(0.125));
    const float first = smoothed();
    CHECK(first > 0.5f && first < 1.0f && rig.IsPose(0.0f, ArmAt(first)));

    // 멈춘 뒤에도 입력은 이어서 완화하고 위치는 그대로다.
    float held = 0.0f;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        c.Stop();
        held = c.Position();
        return true;
    }) && rig.Tick(0.125));
    CHECK(smoothed() > first && rig.IsAtPosition(held) && rig.IsPose(0.0f, ArmAt(smoothed())));
}

// 같은 에셋을 다시 넣으면 사본을 두고 입력, 완화, 위치만 처음으로 돌린다.
TEST(SkeletalMeshBlend_SetSameAsset) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend);
    blend->axes[0].smoothingTime = 0.5f;
    REQUIRE(rig.PlayBlend(blend, 1.0f) && rig.Tick(0.5));
    const auto reference = rig.Reference(BlendAsset);
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimation(reference).IsOk() && c.LoadedAnimationBlend() == blend.Get() &&
               !c.IsPlaying() && !c.IsLooping() && c.Position() == 0.0f &&
               c.AnimationBlendInput() == Vec2();
    }));
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsPose(0.0f, SlowArm) && rig.IsAtPosition(0.0f));
}

// 클립과 블렌드를 서로 바꾸면 앞의 활성 이벤트가 끝나고 앞 자료를 놓는다.
TEST(SkeletalMeshBlend_SwitchWithClip) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && rig.AddClipEvent(blend, 1, "trail", 0.25f, 1.0f));
    REQUIRE(rig.PlayEventClip() && rig.Tick(0.6));
    CHECK(rig.CountOf(Phase::Began, "swing") == 1 && rig.CountOf(Phase::Ended, "swing") == 0);
    REQUIRE(rig.PlayBlend(blend, 1.0f));
    CHECK(rig.CountOf(Phase::Ended, "swing") == 1);
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.LoadedClip() == nullptr && c.LoadedAnimationBlend() != nullptr;
    }));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, FastArm) && rig.CountOf(Phase::Began, "trail") == 1);

    REQUIRE(rig.PlayEventClip());
    CHECK(rig.CountOf(Phase::Ended, "trail") == 1 && !rig.HasBlend() && rig.IsAtPosition(0.0f));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, ReferenceArm + 30.0f * 0.25f) && rig.IsAtPosition(0.25f));
    // 클립에는 입력이 없지만 다음 블렌드를 위해 기억한다.
    REQUIRE(rig.SetInput(1.0f));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SmoothedAnimationBlendInput() == Vec2() &&
               c.AnimationBlendInput() == Vec2(1.0f, 0.0f);
    }));
}

// 가중이 가장 큰 표본의 이벤트만 나온다. SetPosition은 옮긴 구간의 이벤트를 바로 낸다.
TEST(SkeletalMeshBlend_Events) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && rig.AddClipEvent(blend, 0, "left", 0.25f) &&
            rig.AddClipEvent(blend, 1, "right", 0.5f) &&
            rig.AddClipEvent(blend, 1, "trail", 1.0f, 0.5f));
    REQUIRE(rig.PlayBlend(blend, 0.0f) && rig.Tick(0.375));
    CHECK(rig.CountOf(Phase::Triggered, "left") == 1 && rig.recorder.seen.Size() == 1);
    // 0.375에서 0.375 + 0.375 / 2로 가면 Fast는 0.75초에서 1.125초다.
    REQUIRE(rig.SetInput(1.0f) && rig.Tick(0.375));
    CHECK(rig.CountOf(Phase::Triggered, "right") == 0 && rig.CountOf(Phase::Began, "trail") == 1 &&
          rig.CountOf(Phase::Ended, "trail") == 0);

    rig.recorder.Clear();
    REQUIRE(rig.With(
        [](SkeletalMeshComponent& c) noexcept { return c.SetPosition(0.0f, false).IsOk(); }));
    CHECK(rig.recorder.seen.IsEmpty());
    REQUIRE(rig.With(
        [](SkeletalMeshComponent& c) noexcept { return c.SetPosition(0.375f, true).IsOk(); }));
    CHECK(rig.CountOf(Phase::Triggered, "right") == 1 && rig.CountOf(Phase::Ended, "trail") == 1);
    // SetPosition으로 지난 구간을 다음 Tick이 다시 내지 않는다.
    rig.recorder.Clear();
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.recorder.seen.IsEmpty());

    // 발행을 끄면 구간을 버린다.
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetSuppressNotifyEventDispatch(true);
        return true;
    }) && rig.Tick(0.375));
    CHECK(rig.recorder.seen.IsEmpty());
}

// 이벤트 처리기가 에셋을 바꾸면 이번 목록을 다 낸 뒤 활성 이벤트를 끝낸다.
TEST(SkeletalMeshBlend_SwitchInsideHandler) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && rig.AddClipEvent(blend, 1, "trail", 0.25f, 1.0f));
    const auto clip = rig.EventClip();
    const auto reference = rig.Reference(ClipAsset);
    SkeletalMeshComponent* target = nullptr;
    bool swaps = true;
    REQUIRE(clip && rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                if (swaps && event.phase == Phase::Began) {
                    swaps = false;
                    CHECK(target->PlayAnimation(reference, true).IsOk() &&
                          target->ApplyLoadedClip(ClipAsset, clip).IsOk());
                }
            })
            .IsOk();
    }));
    REQUIRE(rig.PlayBlend(blend, 1.0f) && rig.Tick(0.5));
    const Name trail = rig.N("trail");
    CHECK(rig.recorder.Are({Fired({}, Phase::Began, trail), Fired({}, Phase::Ticked, trail),
                            Fired({}, Phase::Ended, trail)}));
    CHECK(!rig.HasBlend() && rig.IsAtPosition(0.0f));
    REQUIRE(rig.Tick(0.4));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
}

// 처리기 안에서 옮긴 구간의 이벤트는 이번 목록 뒤에 이어 나온다. 처리기가 준 입력은 다음
// 진행부터 쓴다.
TEST(SkeletalMeshBlend_ControlsInsideHandler) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && rig.AddClipEvent(blend, 0, "left", 0.25f) &&
            rig.AddClipEvent(blend, 0, "middle", 0.625f) &&
            rig.AddClipEvent(blend, 1, "right", 1.6f));
    const Name left = rig.N("left");
    SkeletalMeshComponent* target = nullptr;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                if (event.name == left) {
                    CHECK(target->SetPosition(0.75f, true).IsOk() &&
                          target->SetAnimationBlendInput(Vec2(1.0f, 0.0f)).IsOk());
                }
            })
            .IsOk();
    }));
    REQUIRE(rig.PlayBlend(blend, 0.0f) && rig.Tick(0.5));
    CHECK(rig.recorder.Are(
        {Fired({}, Phase::Triggered, left), Fired({}, Phase::Triggered, rig.N("middle"))}));
    // 자세는 이벤트보다 먼저 구했다.
    CHECK(rig.IsAtPosition(0.75f) && rig.IsPose(0.0f, SlowArm));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsAtPosition(0.75f + 0.25f / FastLength) && rig.IsPose(0.0f, FastArm) &&
          rig.CountOf(Phase::Triggered, "right") == 1);
}

// 처리기가 컴포넌트를 없애도 진행 중인 구간 이벤트가 한 번 끝난다.
TEST(SkeletalMeshBlend_DestroyInsideHandler) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && rig.AddClipEvent(blend, 0, "trail", 0.25f, 0.5f));
    bool destroyed = false;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                if (event.phase == Phase::Began) {
                    destroyed = rig.fixture.world->DestroyComponent(rig.component).IsOk();
                }
            })
            .IsOk();
    }));
    REQUIRE(rig.PlayBlend(blend, 0.0f));
    REQUIRE(rig.Tick(0.5) && rig.fixture.world->Tick(0.0));
    CHECK(destroyed && rig.CountOf(Phase::Began, "trail") == 1 &&
          rig.CountOf(Phase::Ended, "trail") == 1);
}

// 첫 Tick 전의 SetPosition도 옮긴 구간의 이벤트를 낸다. 새 사본이 오면 앞 사본의 구간 이벤트가
// 끝난다.
TEST(SkeletalMeshBlend_EventsAroundLoad) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && rig.AddClipEvent(blend, 0, "left", 0.125f) &&
            rig.AddClipEvent(blend, 0, "trail", 0.25f, 0.5f) && rig.PlayBlend(blend, 0.0f));
    REQUIRE(rig.With(
        [](SkeletalMeshComponent& c) noexcept { return c.SetPosition(0.5f, true).IsOk(); }));
    CHECK(rig.CountOf(Phase::Triggered, "left") == 1 && rig.CountOf(Phase::Began, "trail") == 1 &&
          rig.CountOf(Phase::Ended, "trail") == 0);
    REQUIRE(rig.ApplyBlend(rig.NewBlend()));
    CHECK(rig.CountOf(Phase::Ended, "trail") == 1 && rig.IsAtPosition(0.5f));
}

// 저장 값을 새로 쓰면 앞 에셋의 입력으로 시작하지 않는다.
TEST(SkeletalMeshBlend_OverrideData) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const auto reference = rig.Reference(BlendAsset);
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialBlendInput(Vec2(1.0f, 0.0f)).IsOk() &&
               c.OverrideAnimationData(reference, true, true, 0.25f).IsOk() &&
               c.InitialBlendInput() == Vec2() && c.AnimationBlendInput() == Vec2();
    }) && rig.ApplyBlend(rig.NewBlend()));
    CHECK(rig.IsPose(0.0f, SlowArm) && rig.IsAtPosition(0.25f) && rig.IsPlaying());
}

// 반복하지 않으면 끝에서 멈추고, 그다음 프레임에 재생이 끝난다. 거꾸로도 같다.
TEST(SkeletalMeshBlend_StopsAtEnd) {
    for (const float rate : {1.0f, -1.0f}) {
        BlendRig rig;
        REQUIRE(rig.ready && rig.PlayBlend(rig.NewBlend(), 0.0f, false));
        const float start = rate > 0.0f ? 0.0f : 1.0f;
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetPlayRate(rate).IsOk() && c.SetPosition(start, false).IsOk();
        }));
        REQUIRE(rig.Tick(0.5));
        CHECK(rig.IsAtPosition(0.5f) && rig.IsPlaying());
        REQUIRE(rig.Tick(0.75));
        CHECK(rig.IsAtPosition(1.0f - start) && rig.IsPlaying());
        REQUIRE(rig.Tick(0.25));
        CHECK(rig.IsAtPosition(1.0f - start) && !rig.IsPlaying() && rig.IsPose(0.0f, SlowArm));
    }
}

// 일시정지하면 위치와 입력이 그대로다.
TEST(SkeletalMeshBlend_Paused) {
    BlendRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(rig.NewBlend(), 0.0f) && rig.Tick(0.25));
    REQUIRE(rig.SetInput(1.0f) && rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(true);
        return true;
    }) && rig.Tick(0.25));
    CHECK(rig.IsAtPosition(0.25f) && rig.IsPose(0.0f, SlowArm));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(false);
        return c.SetGlobalAnimRateScale(0.5f).IsOk();
    }) && rig.Tick(0.5));
    CHECK(rig.IsAtPosition(0.25f + 0.25f / FastLength) && rig.IsPose(0.0f, FastArm));
}

// 가산 블렌드는 참조 pose에 더한다.
TEST(SkeletalMeshBlend_Additive) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend);
    blend->additiveType = AdditiveType::LocalSpace;
    for (usize index = 0; index < blend->clips.Size(); ++index) {
        AnimationClipData& data = BlendRig::ClipOf(blend, index);
        data.additiveType = AdditiveType::LocalSpace;
        data.additiveBasePose = AdditiveBasePose::RefPose;
    }

    // 기준 pose에 더한 결과가 클립의 원래 pose다.
    REQUIRE(rig.PlayBlend(blend, 0.5f) && rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, ArmAt(0.5f)));
}

// 섞인 길이는 입력에 따라 바뀌고 재생 배율과 상관없다. 바퀴 수는 처음부터 재생할 때만 0이 된다.
TEST(SkeletalMeshBlend_LengthAndLoops) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const auto isLoops = [&](int64 expected) noexcept {
        return rig.With(
            [&](SkeletalMeshComponent& c) noexcept { return c.AnimationBlendLoops() == expected; });
    };
    const auto isLength = [&](float expected) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return Near(static_cast<float>(c.AnimationBlendLength()), expected, BlendTolerance);
        });
    };
    CHECK(isLength(0.0f) && isLoops(0));
    REQUIRE(rig.PlayBlend(rig.NewBlend(), 0.0f));
    CHECK(isLength(SlowLength) && isLoops(0));
    REQUIRE(rig.Tick(3.25));
    CHECK(rig.IsAtPosition(0.25f) && isLoops(3));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SetPlayRate(-1.0f).IsOk();
    }) && rig.Tick(0.5));
    CHECK(rig.IsAtPosition(0.75f) && isLoops(2) && isLength(SlowLength));
    REQUIRE(rig.Tick(4.0));
    CHECK(isLoops(-2));

    // 위치를 옮기거나 멈추거나 새 판을 받아도 그대로다.
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.Stop();
        return c.SetPosition(0.1f, false).IsOk();
    }) && rig.SetInput(0.5f) &&
            rig.Tick(1.0) && rig.ApplyBlend(rig.NewBlend()));
    CHECK(isLoops(-2) && isLength(LengthAt(0.5f)));
    REQUIRE(rig.PlayBlend(rig.NewBlend(), 1.0f));
    CHECK(isLoops(0) && isLength(FastLength));

    // 모두 한 장이면 길이가 없고 돌지 않는다.
    const MutableBlend still = rig.NewBlend();
    REQUIRE(still);
    for (AnimationBlendSample& sample : still->samples) {
        sample.useSingleFrame = true;
    }

    REQUIRE(rig.PlayBlend(still, 0.5f) && rig.Tick(3.0));
    CHECK(isLength(0.0f) && isLoops(0));
    REQUIRE(rig.PlayEventClip() && rig.Tick(3.5));
    CHECK(isLength(0.0f) && isLoops(0));
}

// 컴포지션이 덮는 동안에도 블렌드의 시간은 흐르고, 끝나면 블렌드로 돌아간다.
TEST(SkeletalMeshBlend_UnderComposition) {
    BlendRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(rig.NewBlend(), 0.0f) &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm)));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, (SlowArm + PlayedArm) * 0.5f));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, PlayedArm) && rig.IsAtPosition(0.625f));
    REQUIRE(rig.SetInput(1.0f) && rig.Tick(CompositionLength));
    CHECK(!rig.Status(handle) && rig.IsPose(0.0f, FastArm));
}

// 스켈레톤이 다르면 참조 pose다. 잘못된 값과 늦은 사본은 거절한다.
TEST(SkeletalMeshBlend_Rejects) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend foreign = rig.NewBlend();
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(foreign && blend);
    foreign->skeleton = ClipAsset;
    REQUIRE(rig.PlayBlend(foreign, 1.0f) && rig.Tick(0.25));
    CHECK(rig.IsReference());
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const float NaN = platform::PlatformMath::QuietNaN<float>();
        const float Infinity = platform::PlatformMath::Infinity<float>();
        return !c.HasClipBinding() &&
               ErrorOf(c.SetAnimationBlendInput(Vec2(NaN, 0.0f))) == ErrorCode::InvalidArgument &&
               ErrorOf(c.SetInitialBlendInput(Vec2(0.0f, Infinity))) ==
                   ErrorCode::InvalidArgument &&
               c.AnimationBlendInput() == Vec2(1.0f, 0.0f) && c.InitialBlendInput() == Vec2() &&
               ErrorOf(c.ApplyLoadedAnimationBlend(ClipAsset, blend)) ==
                   ErrorCode::InvalidArgument &&
               ErrorOf(c.ApplyLoadedAnimationBlend(BlendAsset, {})) == ErrorCode::InvalidArgument &&
               c.LoadedAnimationBlend() == foreign.Get();
    }));
    // 새 사본이 오면 처음부터 다시 연결한다.
    REQUIRE(rig.ApplyBlend(blend));
    CHECK(rig.IsPose(0.0f, FastArm) && rig.IsAtPosition(0.125f));

    // 단일 재생이 아니면 입력을 받지 않는다.
    BlendRig idle;
    REQUIRE(idle.ready && idle.SetInput(1.0f));
    CHECK(idle.With(
        [](SkeletalMeshComponent& c) noexcept { return c.AnimationBlendInput() == Vec2(); }));
}

// 컴포넌트를 없애면 진행 중인 구간 이벤트가 끝난다.
TEST(SkeletalMeshBlend_Destroy) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && rig.AddClipEvent(blend, 0, "trail", 0.25f, 0.5f) &&
            rig.PlayBlend(blend, 0.0f) && rig.Tick(0.5));
    CHECK(rig.CountOf(Phase::Began, "trail") == 1 && rig.CountOf(Phase::Ended, "trail") == 0);
    // 끝은 파괴를 처리하는 월드 갱신에서 난다.
    REQUIRE(rig.fixture.world->DestroyComponent(rig.component));
    REQUIRE(rig.fixture.world->Tick(0.0));
    CHECK(rig.CountOf(Phase::Ended, "trail") == 1);
}

// 메시를 다시 넣으면 새 메시에 연결하고 위치와 입력을 이어 간다.
TEST(SkeletalMeshBlend_MeshReload) {
    BlendRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(rig.NewBlend(), 0.5f) && rig.Tick(0.375) &&
            rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsPose(0.0f, ArmAt(0.5f)) && rig.IsAtPosition(0.375f / LengthAt(0.5f)));
}

// 큰 두 배율의 곱이 float를 넘어도 시간이 흐르지 않으면 단일 클립의 위치가 그대로다.
TEST(SkeletalMeshBlend_ClipHugeRates) {
    constexpr float Huge = 1.0e30f;
    BlendRig rig;
    REQUIRE(rig.ready && rig.PlayEventClip(true, Huge) &&
            rig.With([](SkeletalMeshComponent& c) noexcept {
                return c.SetPlayRate(Huge).IsOk() && c.SetPosition(0.25f, false).IsOk();
            }) &&
            rig.Tick(0.0));
    CHECK(rig.IsAtPosition(0.25f) && rig.IsPlaying());
}

// 단일 클립도 한 번에 여러 바퀴를 돌면 바퀴마다 이벤트가 나온다.
TEST(SkeletalMeshBlend_ClipManyLaps) {
    BlendRig rig;
    REQUIRE(rig.ready && rig.PlayEventClip() && rig.Tick(3.5));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 4 && rig.IsAtPosition(0.5f));
}

} // namespace skeletal_mesh_animation_blend_tests_file
} // namespace rocks::test
