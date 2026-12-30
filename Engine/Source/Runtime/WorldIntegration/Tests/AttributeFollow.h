#pragma once

#include "GivenPoseRig.h"

#include <Animation/ClipPlaybackAttribute.h>
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <Core/Move.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>

// 메시가 자세와 함께 나르는 애니메이션 속성을 보는 시험이 함께 쓴다(Docs/Design/AnimationRuntime
// 10.4절). 클립의 본마다 이동의 x와 값이 같은 속성 Follow를 넣는다. 수의 섞기는 이동의 섞기와
// 같으므로 어디를 지나도 보이는 속성은 보이는 자세를 따른다.
namespace rocks::test::attribute_follow {

using namespace given_pose_fixture;

inline constexpr float FollowTolerance = 1.0e-3f;

// 이동이 기준 pose와의 차이인 클립이면 arm의 값은 armShift만큼 다르다.
template <class RigType>
bool AddFollow(RigType& rig, AnimationClipData& data, float armShift = 0.0f) noexcept {
    ClipPlayback& playback = data.playback;
    for (usize index = 0; index < playback.tracks.Size(); ++index) {
        const bool isArm = playback.trackToBone[index] == static_cast<int32>(Arm);
        const Array<Vec3>& keys = playback.tracks[index].translation;
        ClipPlaybackAttribute attribute(rig.fixture.allocator);
        attribute.bone = rig.N(isArm ? "arm" : "root");
        attribute.name = rig.N("Follow");
        attribute.type = AnimationAttributeType::Float;
        for (usize key = 0; key < keys.Size(); ++key) {
            const float part = keys.Size() > 1
                                   ? static_cast<float>(key) / static_cast<float>(keys.Size() - 1)
                                   : 0.0f;
            if (!attribute.times.TryPushBack(part * data.playLength) ||
                !attribute.numbers.TryPushBack(keys[key].x + (isArm ? armShift : 0.0f))) {
                return false;
            }
        }

        if (!playback.attributes.TryPushBack(Move(attribute))) {
            return false;
        }
    }

    return true;
}

template <class Base>
struct FollowRig : Base {
    using Base::Base;

    using ClipData = SharedPtr<const AnimationClipShared>;

    // arm x가 10 + 30 × 초로 움직이는 1초짜리 클립이다. 커브 m0은 0.75다.
    ClipData MovingClip() noexcept {
        ClipData clip = mesh_fixture::MakeAnimatedClip(this->fixture.allocator,
                                                       this->assets.skeleton, this->N("m0"));
        // 방금 만든 것이라 원래 const가 아닌 객체다.
        return clip && AddFollow(*this, const_cast<AnimationClipShared&>(*clip)) ? clip
                                                                                 : ClipData{};
    }

    bool PlayFollowing(const ClipData& clip) noexcept {
        SoftObjectRef<AnimationAsset> reference(this->fixture.allocator);
        return clip && reference.TryAssign(mesh_fixture::ClipAsset, {}) &&
               this->With([&](SkeletalMeshComponent& c) noexcept {
                   return c.PlayAnimation(reference, true).IsOk() &&
                          c.ApplyLoadedClip(mesh_fixture::ClipAsset, clip).IsOk();
               });
    }

    bool PlayFollowing() noexcept {
        return PlayFollowing(MovingClip());
    }

    // SlotRig::Pose에 Follow를 넣은 것이다.
    MutableComposition Following(StringView slot, float rootX, float armX,
                                 float morph = -1.0f) noexcept {
        MutableComposition made = this->Pose("Body", slot, rootX, armX, morph);
        return made && AddFollow(*this, EditClip(made->clips[0])) ? Move(made)
                                                                  : MutableComposition{};
    }

    uint32 AttributeCount() noexcept {
        uint32 count = 0;
        (void)this->With([&](SkeletalMeshComponent& c) noexcept {
            const SkeletalMeshPoseView view = c.PoseView();
            count = view.attributes != nullptr ? view.attributes->Size() : 0;
            return true;
        });
        return count;
    }

    uint32 CurveCount() noexcept {
        uint32 count = 0;
        (void)this->With([&](SkeletalMeshComponent& c) noexcept {
            const SkeletalMeshPoseView view = c.PoseView();
            count = view.curves != nullptr ? view.curves->Size() : 0;
            return true;
        });
        return count;
    }

    // 보이는 속성이다. 없으면 missing이다.
    float Shown(uint32 bone, float missing = -1.0f) noexcept {
        float value = missing;
        const Name name = this->N("Follow");
        (void)this->With([&](SkeletalMeshComponent& c) noexcept {
            const SkeletalMeshPoseView view = c.PoseView();
            const AnimationAttributeValue* const found =
                view.attributes != nullptr ? view.attributes->Find({static_cast<uint16>(bone), name,
                                                                    AnimationAttributeType::Float})
                                           : nullptr;
            value = found != nullptr ? found->Get<float>() : missing;
            return true;
        });
        return value;
    }

    // 두 본의 속성이 보이는 자세의 local 이동과 같은지다.
    bool FollowsPose() noexcept {
        Vec3 places[2];
        const bool isRead = this->With([&](SkeletalMeshComponent& c) noexcept {
            const Span<const Transform3f> pose = c.ComponentSpaceTransforms();
            for (uint32 bone = 0; bone < 2 && bone < pose.Size(); ++bone) {
                places[bone] = pose[bone].translation;
            }

            return pose.Size() == 2;
        });
        return isRead && Near(Shown(Root), places[Root].x, FollowTolerance) &&
               Near(Shown(Arm), places[Arm].x - places[Root].x, FollowTolerance);
    }
};

using AttributeRig = FollowRig<PlayRig>;

} // namespace rocks::test::attribute_follow
