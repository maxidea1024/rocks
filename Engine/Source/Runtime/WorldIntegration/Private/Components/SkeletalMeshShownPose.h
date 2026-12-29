#pragma once

#include <AnimationRuntime/PoseChannels.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class RequiredBones;

// 보간하는 동안 화면에 보이는 pose다(Docs/Design/AnimationBudget 2.4절). 마지막으로 계산한 pose를
// 몇 프레임에 걸쳐 따라간다. 처음 보간할 때 만든다. WorldIntegration 비공개 타입이다.
//
// 사용 예:
//   if (auto kept = shown.Keep(local, channels); !kept) { ... }  // 새로 계산하기 전
//   ... // local과 channels를 새로 계산한다
//   shown.MoveToward(required, local, channels, 0.5f);          // 그 프레임과 다음 프레임
//
// 스레드: World의 게임 스레드 전용이다.
class SkeletalMeshShownPose {
public:
    explicit SkeletalMeshShownPose(Allocator& allocator) noexcept;

    // 뒤처져 있지 않으면 local과 channels를 보이는 pose로 기억한다. 이미 뒤처져 있으면 그대로 둔다.
    // 오류: 할당 실패. 그때는 뒤처지지 않은 채다.
    Result<void> Keep(Span<const Transform3f> local, const PoseChannels& channels) noexcept;

    // 보이는 pose를 local과 channels 쪽으로 blend만큼 옮긴다. 1이면 따라잡는다. 오류: 할당 실패.
    // 그때도 따라잡은 것으로 본다. 계약: 뒤처져 있고 local의 길이는 Keep에 준 것과 같다.
    Result<void> MoveToward(const RequiredBones& required, Span<const Transform3f> local,
                            const PoseChannels& channels, float blend) noexcept;

    // 계산한 pose가 곧 보이는 pose라고 한다.
    void CatchUp() noexcept {
        isBehind_ = false;
    }

    // 보이는 pose가 계산한 pose와 다른지다. 참일 때만 Local과 Channels를 쓴다.
    bool IsBehind() const noexcept {
        return isBehind_;
    }

    Span<Transform3f> Local() noexcept {
        return local_.View();
    }

    Span<const Transform3f> Local() const noexcept {
        return local_.View();
    }

    const PoseChannels& Channels() const noexcept {
        return channels_;
    }

private:
    Array<Transform3f> local_;
    PoseChannels channels_;
    bool isBehind_ = false;
};

} // namespace rocks
