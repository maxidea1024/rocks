#pragma once

#include <AnimationRuntime/PoseChannels.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class RequiredBones;

// 다른 컴포넌트가 스켈레탈 메시에 준 pose다(Docs/Design/ControlRig 12.4절). 메시가 복사해 두므로
// 주는 쪽이 먼저 없어져도 된다. pose를 받는 동안에만 만든다. WorldIntegration 비공개 타입이다.
//
// 사용 예:
//   if (auto given = pose.Give(local, channels); !given) { return given; }
//   if (pose.HasPose()) { pose.CopyTo(required, out); }
//
// 스레드: World의 게임 스레드 전용이다.
class SkeletalMeshGivenPose {
public:
    SkeletalMeshGivenPose(Allocator& allocator, ObjectHandle source) noexcept;

    // 주는 컴포넌트다.
    ObjectHandle Source() const noexcept {
        return source_;
    }

    // 스크립트를 다시 읽어 주는 쪽이 새 객체가 되면 부른다.
    void SetSource(ObjectHandle source) noexcept {
        source_ = source;
    }

    // 본마다의 local과 함께 나르는 값을 복사한다. 오류: 할당 실패. 그때는 앞서 준 pose가 남는다.
    Result<void> Give(Span<const Transform3f> local, const PoseChannels& channels) noexcept;

    // 메시가 바뀌어 준 pose가 맞지 않는다. 주는 쪽은 그대로다.
    void Drop() noexcept {
        hasPose_ = false;
    }

    // 준 pose가 있는지다. 참일 때만 CopyTo와 Channels를 쓴다.
    bool HasPose() const noexcept {
        return hasPose_;
    }

    // required가 계산할 본만 out에 쓴다. 계약: out의 길이는 메시의 본 수다.
    void CopyTo(const RequiredBones& required, Span<Transform3f> out) const noexcept;

    const PoseChannels& Channels() const noexcept {
        return channels_;
    }

private:
    ObjectHandle source_;
    Array<Transform3f> local_;
    PoseChannels channels_;
    bool hasPose_ = false;
};

} // namespace rocks
