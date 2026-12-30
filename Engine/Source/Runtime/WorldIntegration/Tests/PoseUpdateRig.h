#pragma once

#include "SlotLayerRig.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <WorldIntegration/Components/PoseUpdateStep.h>

// pose를 몇 Tick에 한 번만 계산하는 시험이 함께 쓰는 준비 코드다(Docs/Design/AnimationBudget 2.4,
// 5.1절). 움직이는 단일 클립의 arm 이동은 10 + 30 × 초다.
namespace rocks::test::pose_update_fixture {

using namespace composition_component_fixture;
using StepMode = PoseUpdateMode;

inline constexpr double Step = 0.125;
inline constexpr float ArmPerStep = 30.0f * static_cast<float>(Step);
inline constexpr float PlayedRoot = 2.0f;
inline constexpr float PlayedArm = 30.0f;
inline constexpr float Tolerance = 1.0e-3f;
// 세 Tick에 한 번 계산한다.
inline constexpr uint32 Interval = 3;

// SetPoseUpdateStep은 파생 컴포넌트가 쓴다.
struct StepAccess : SkeletalMeshComponent {
    using SkeletalMeshComponent::SetPoseUpdateStep;
};

inline PoseUpdateStep MakeStep(StepMode mode, bool evaluates, float blend = 1.0f) noexcept {
    PoseUpdateStep step;
    step.mode = mode;
    step.evaluatesPose = evaluates;
    step.blend = blend;
    return step;
}

// 간격이 Interval일 때 tick(0부터)번째 Tick의 step이다.
inline PoseUpdateStep StepOf(StepMode mode, uint32 tick) noexcept {
    const uint32 left = Interval - tick % Interval;
    return MakeStep(mode, left == Interval,
                    mode == StepMode::Interpolate ? 1.0f / static_cast<float>(left) : 1.0f);
}

template <class Base>
struct StepRig : Base {
    using Base::Base;

    void Next(const PoseUpdateStep& step) noexcept {
        (void)this->With([&](SkeletalMeshComponent& c) noexcept {
            (c.*(&StepAccess::SetPoseUpdateStep))(step);
            return true;
        });
    }

    bool TickWith(double delta, const PoseUpdateStep& step) noexcept {
        Next(step);
        return this->Tick(delta);
    }

    template <class Change>
    bool Edit(Change&& change) noexcept {
        return this->With([&](SkeletalMeshComponent& c) noexcept {
            change(c);
            return true;
        });
    }

    bool PlayMoving(bool withEvents = false) noexcept {
        auto clip = mesh_fixture::MakeAnimatedClip(
            this->fixture.allocator, this->assets.skeleton, this->N("m0"),
            withEvents ? this->N("step") : Name{}, withEvents ? this->N("swing") : Name{});
        SoftObjectRef<AnimationAsset> reference(this->fixture.allocator);
        return clip && reference.TryAssign(ClipAsset, {}) &&
               this->With([&](SkeletalMeshComponent& c) noexcept {
                   return c.PlayAnimation(reference, true).IsOk() &&
                          c.ApplyLoadedClip(ClipAsset, clip).IsOk();
               });
    }

    float ArmX() noexcept {
        float x = -1.0f;
        (void)this->With([&](SkeletalMeshComponent& c) noexcept {
            x = c.ComponentSpaceTransforms()[Arm].translation.x;
            return true;
        });
        return x;
    }

    bool IsArm(float x) noexcept {
        return Near(ArmX(), x, Tolerance);
    }

    float ClipTime() noexcept {
        float seconds = -1.0f;
        (void)this->With([&](SkeletalMeshComponent& c) noexcept {
            seconds = c.Position();
            return true;
        });
        return seconds;
    }

    // 렌더러에 넘길 이전 행렬과 현재 행렬이 같은지다.
    bool IsStill() noexcept {
        return this->With([](SkeletalMeshComponent& c) noexcept {
            const Span<const SkinningMatrix> current = c.SkinningHistory().Current();
            const Span<const SkinningMatrix> previous = c.SkinningHistory().Previous();
            return current.Size() == 2 && previous.Size() == 2 &&
                   mesh_fixture::SameMatrix(current[Arm], previous[Arm]);
        });
    }

    uint64 SkinnedFrame() noexcept {
        uint64 skinned = 0;
        (void)this->With([&](SkeletalMeshComponent& c) noexcept {
            skinned = c.SkinningFrame();
            return true;
        });
        return skinned;
    }

    bool CountFinalized(uint32& count) noexcept {
        return this->With([&](SkeletalMeshComponent& c) noexcept {
            return c
                .RegisterOnBoneTransformsFinalized(
                    Delegate<void()>::CreateLambda([&count]() noexcept { ++count; }))
                .IsOk();
        });
    }
};

using PoseRig = StepRig<SlotRig>;

// 두 기록이 이벤트의 종류, 차례, 이름까지 같은지다. 이름의 번호와 핸들은 rig마다 다르다.
template <class Left, class Right>
bool SameRecords(Left& left, Right& right, std::initializer_list<StringView> names) noexcept {
    if (left.recorder.seen.Size() != right.recorder.seen.Size()) {
        return false;
    }

    for (usize index = 0; index < left.recorder.seen.Size(); ++index) {
        Seen first = left.recorder.seen[index];
        Seen second = right.recorder.seen[index];
        for (const StringView name : names) {
            if ((first.name == left.N(name)) != (second.name == right.N(name))) {
                return false;
            }
        }

        first.name = Name{};
        second.name = Name{};
        first.handle = 0;
        second.handle = 0;
        if (!(first == second)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::test::pose_update_fixture
