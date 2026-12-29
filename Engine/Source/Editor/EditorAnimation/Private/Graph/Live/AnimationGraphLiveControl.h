#pragma once

#include "AnimationGraphLiveTarget.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

namespace rocks {

class SkeletalMeshComponent;
struct AnimationSourceValue;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphLive;

// 그래프 창이 실행 상태를 보일 대상을 고르고, 도는 그래프를 조작한다(Docs/Design/AnimationGraph
// 26.4, 26.5절): 재생 위치 옮기기, 상태로 들어가기, 값 읽기. 노드 안의 슬라이더와 명령, 툴바가
// 약하게 잡고 쓴다. 창보다 오래 살 수 있고, Stop 뒤에는 아무 일도 하지 않는다. UI 스레드 전용이다.
//
// 사용 예(창):
//   (void)control->Start({.live = &live, .visit = ..., .redraw = ..., .targetChanged = ...});
//   ...
//   (void)control->MovePlayback(clipNode, 0.5f);   // 클립의 가운데로
//   control->Stop();   // live와 대상을 놓기 전
class AnimationGraphLiveControl final {
public:
    using Visitor = Delegate<void(SkeletalMeshComponent&, SkeletalMeshGraphRole)>;

    struct Args {
        // Stop까지 산다.
        AnimationGraphLive* live = nullptr;
        // 대상의 컴포넌트와 볼 그래프를 처리기에 준다. 대상이 사라졌으면 오류다.
        Delegate<Result<void>(const Visitor&)> visit{};
        // 멈춰 있어도 대상을 한 번 진행하고 그리게 한다.
        Delegate<void()> redraw{};
        // 고른 대상이 바뀌었다.
        Delegate<void()> targetChanged{};
    };

    explicit AnimationGraphLiveControl(Allocator& allocator) noexcept
        : allocator_(allocator), trace_(allocator) {
    }

    AnimationGraphLiveControl(const AnimationGraphLiveControl&) = delete;
    AnimationGraphLiveControl& operator=(const AnimationGraphLiveControl&) = delete;

    // 한 번만 부른다. 오류: 빠진 재료 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(Args&& args) noexcept;
    void Stop() noexcept;

    bool IsStarted() const noexcept {
        return args_.live != nullptr;
    }

    // Stop 뒤에는 None이다.
    AnimationGraphLiveTarget Target() const noexcept;
    void ChooseTarget(AnimationGraphLiveTarget target) noexcept;

    // node가 재생하는 클립을 길이의 ratio(0–1)로 옮긴다. 다음 갱신에 옮겨진다. 옮길 수 없으면
    // 거짓이다. 그 사이에 노드가 멈춘 것은 흔하므로 조용하고, 나머지 까닭은 로그에 남긴다.
    bool MovePlayback(Guid node, float ratio) noexcept;

    // node가 마지막 갱신에 돈 상태 기계의 상태인지다.
    bool CanSetState(Guid node) const noexcept;
    // 다음 갱신에 node의 상태로 바로 들어간다(UE Set Active State). 도는 프로그램의 이름을 쓰므로
    // 문서에서 이름을 고친 뒤에도 된다. 옮길 수 없으면 위와 같다.
    bool SetState(Guid node) noexcept;

    // 값의 지금 글이다: "Value: 0.5" 또는 마지막 갱신에 계산하지 않았으면 "Not evaluated". 도는
    // 상태를 보이고 있지 않으면 빈 Text다.
    Text DescribeValue(const AnimationSourceValue& value) noexcept;

private:
    // 대상의 그래프를 다시 모아, 화면에 보이는 프로그램이 돌 때만 visitor를 부른다. 처리기 안에서
    // trace_를 읽는다. 오류: 대상이 없거나 다른 프로그램이 돎 NotReady, 모으기의 오류.
    Result<void> VisitShown(const Visitor& visitor) noexcept;
    // 도는 그래프를 바꾼 결과를 알린다. 성공했으면 참이다.
    bool Finish(const Result<void>& changed, StringView action) noexcept;

    Allocator& allocator_;
    Args args_{};
    AnimationGraphTrace trace_;
};

} // namespace rocks::editor
