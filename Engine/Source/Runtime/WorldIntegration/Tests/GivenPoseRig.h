#pragma once

#include "AnimationPostProcessRig.h"
#include "PoseUpdateRig.h"

#include <AnimationRuntime/PoseChannels.h>

#include <Base/InitializerList.h>

// 다른 컴포넌트가 메시에 pose를 주는 시험이 함께 쓰는 장면이다(Docs/Design/ControlRig 12.4절). 주는
// 쪽은 다른 Actor의 메시 컴포넌트다. 타입은 상관없다.
namespace rocks::test::given_pose_fixture {

using namespace pose_update_fixture;
using graph_component_fixture::CalmArm;
using graph_component_fixture::GraphAsset;
using graph_component_fixture::GraphSpec;
using graph_component_fixture::PostArm;
using graph_component_fixture::PostAsset;

// 주는 pose의 root와 arm 이동, 커브 m0이다. 재생하는 어느 pose와도 다르다.
inline constexpr float GivenRoot = 3.0f;
inline constexpr float GivenArm = 80.0f;
inline constexpr float GivenMorph = 0.25f;

template <class Base>
struct GivenRig : StepRig<Base> {
    GivenRig() noexcept {
        source = this->ready ? this->fixture.AddMesh() : ObjectHandle{};
        this->ready = !source.IsNull();
    }

    ErrorCode TakeError(ObjectHandle from) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)this->Edit(
            [&](SkeletalMeshComponent& c) noexcept { error = ErrorOf(c.TakePose(from)); });
        return error;
    }

    bool Take() noexcept {
        return TakeError(source) == ErrorCode::None && Source() == source;
    }

    ErrorCode GiveError(ObjectHandle from, float root, float arm, float morph = GivenMorph,
                        uint32 bones = 2) noexcept {
        Transform3f local[3];
        for (Transform3f& bone : local) {
            bone = Transform3f::Identity();
        }

        local[Root].translation.x = root;
        local[Arm].translation.x = arm;
        PoseChannels channels(this->fixture.allocator);
        if (morph >= 0.0f && !channels.curves.TrySet(this->N("m0"), morph)) {
            return ErrorCode::OutOfMemory;
        }

        ErrorCode error = ErrorCode::OutOfMemory;
        (void)this->Edit([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.GivePose(from, Span<const Transform3f>(local, bones), channels));
        });
        return error;
    }

    bool Give(float root = GivenRoot, float arm = GivenArm, float morph = GivenMorph) noexcept {
        return GiveError(source, root, arm, morph) == ErrorCode::None;
    }

    bool Release() noexcept {
        return this->Edit([&](SkeletalMeshComponent& c) noexcept { c.ReleasePose(source); });
    }

    ObjectHandle Source() noexcept {
        ObjectHandle found;
        (void)this->Edit([&](SkeletalMeshComponent& c) noexcept { found = c.PoseSource(); });
        return found;
    }

    bool IsGiven() noexcept {
        return this->IsPose(GivenRoot, GivenArm) && this->IsMorph(GivenMorph);
    }

    // 다른 Actor의 메시 컴포넌트다.
    ObjectHandle source;
};

using PlayRig = GivenRig<graph_component_fixture::PostRig>;

} // namespace rocks::test::given_pose_fixture
