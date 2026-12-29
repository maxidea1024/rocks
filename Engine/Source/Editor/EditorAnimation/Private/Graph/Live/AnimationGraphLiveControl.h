#pragma once

#include "AnimationGraphLiveTaken.h"
#include "AnimationGraphLiveTarget.h"
#include "AnimationGraphTargetFinder.h"
#include "AnimationGraphTracedPlace.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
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
//   (void)control->Start({.live = &live, .finder = {...}, .visit = ..., .redraw = ...,
//                         .targetChanged = ...});
//   ... 프레임마다: control->Update(); live.Update();
//   (void)control->MovePlayback(clipNode, 0.5f);   // 클립의 가운데로
//   control->Stop();   // live와 대상을 놓기 전
class AnimationGraphLiveControl final {
public:
    using Visitor = Delegate<void(SkeletalMeshComponent&, SkeletalMeshGraphRole)>;
    using TakenHandler = Delegate<void(SkeletalMeshComponent&, SkeletalMeshGraphRole,
                                       const AnimationGraphLiveTaken&)>;

    struct Args {
        // Stop까지 산다.
        AnimationGraphLive* live = nullptr;
        // 다른 대상을 찾는 재료다. window는 있어야 한다. Stop까지 산다.
        AnimationGraphTargetFinder::Args finder{};
        // 이 창의 미리 보기 캐릭터와 볼 그래프를 처리기에 준다. 장면이 없으면 오류다.
        Delegate<Result<void>(const Visitor&)> visit{};
        // 멈춰 있어도 이 창의 미리 보기를 한 번 진행하고 그리게 한다.
        Delegate<void()> redraw{};
        // 고른 대상이 바뀌었다.
        Delegate<void()> targetChanged{};
        // Tryout이나 Window의 대상을 모을 때마다 부른다. 미리 보기가 그 모습을 따라 한다. 없어도
        // 된다.
        Delegate<void(const SkeletalMeshComponent&)> follow{};
        // Tryout이나 Window의 대상을 모은 바로 뒤에 부른다. 지켜보는 자세를 옮겨 적는다. 없어도
        // 된다.
        TakenHandler taken{};
    };

    explicit AnimationGraphLiveControl(Allocator& allocator) noexcept
        : allocator_(allocator), target_(allocator), trace_(allocator) {
    }

    AnimationGraphLiveControl(const AnimationGraphLiveControl&) = delete;
    AnimationGraphLiveControl& operator=(const AnimationGraphLiveControl&) = delete;

    // 처음 대상은 Preview다. 한 번만 부른다. 오류: 빠진 재료 InvalidArgument, 두 번 AlreadyExists,
    // 할당 실패.
    Result<void> Start(Args&& args) noexcept;
    void Stop() noexcept;

    bool IsStarted() const noexcept {
        return args_.live != nullptr;
    }

    // Stop 뒤에는 None이다.
    AnimationGraphLiveTargetKind TargetKind() const noexcept {
        return target_.kind;
    }

    const AnimationGraphLiveTarget& Target() const noexcept {
        return target_;
    }

    // 사용자가 대상을 고른다. 사라진 대상을 다시 고르려고 기억한 것은 잊는다.
    void ChooseTarget(AnimationGraphLiveTarget&& target) noexcept;
    // None이나 Preview를 고른다.
    void ChooseTarget(AnimationGraphLiveTargetKind kind) noexcept;

    // 지금 고를 수 있는 Tryout과 Window의 대상을 out의 뒤에 더한다. 메뉴를 열 때 부른다. 오류:
    // Stop 뒤 NotReady, AnimationGraphTargetFinder::List의 오류.
    Result<void> ListTargets(Array<AnimationGraphLiveTarget>& out) noexcept;

    // Tryout과 Window의 대상을 모아 live에 준다. 대상이 사라졌으면 Preview로 돌아간다. 사라진
    // 게임의 캐릭터는 이름을 기억했다가 다음 게임에 같은 이름의 것이 하나 있으면 다시 고른다.
    // 프레임마다 live의 Update 앞에 부른다.
    void Update() noexcept;
    // 대상이 스스로 알리지 않아 프레임마다 보아야 하는지다.
    bool NeedsUpdate() const noexcept {
        return target_.kind == AnimationGraphLiveTargetKind::Tryout ||
               target_.kind == AnimationGraphLiveTargetKind::Window;
    }

    // 대상의 도는 그래프들 가운데 창의 그래프가 있는 자리다. 다음에 부르거나 대상을 바꿀 때까지
    // 쓴다.
    AnimationGraphTracedPlace Place() const noexcept;

    // 대상의 컴포넌트를 visitor에 준다. 오류: 대상이 없거나 사라짐 NotReady, 지금은 볼 수 없음
    // Busy.
    Result<void> VisitTarget(const Visitor& visitor) noexcept;

    // 멈춰 있어도 대상을 한 번 더 그리게 한다. 멈춘 게임은 다시 돌 때 진행한다. 대상이 없으면 이
    // 창의 미리 보기다. Stop 뒤에는 아무 일도 하지 않는다. 진행하는 가운데에는 부르지 않는다.
    void RedrawTarget() noexcept;

    // 마지막 Update에 대상의 게임이 멈춰 있었는지다. 옮긴 재생 위치와 상태는 다시 돌 때 바뀐다.
    bool IsTargetPaused() const noexcept {
        return isPaused_;
    }

    // Tryout이나 Window의 대상이 이 창에서 검사한 적이 없는 판의 그래프를 재생하는지다. 노드와 이을
    // 수 없어 표시가 없다. 창을 열고 첫 검사가 성공하기 전에는 거짓이다.
    bool IsTargetOlder() const noexcept;

    // node가 재생하는 클립을 길이의 ratio(0–1)로 옮긴다. 다음 갱신에 옮겨진다. 옮길 수 없으면
    // 거짓이다. 그 사이에 노드가 멈춘 것은 흔하므로 조용하고, 나머지 까닭은 로그에 남긴다.
    bool MovePlayback(Guid node, float ratio) noexcept;

    // 지금 조작한 것이 자료에 나타나기 전의 Take의 수다. 이보다 뒤의 Take가 조작한 뒤의 것이다.
    // 다른 창의 미리 보기는 이 창의 Take 뒤에 진행하므로, 다음 Take는 아직 앞의 자리다. 게임과 이
    // 창의 미리 보기는 진행한 뒤에 모은다.
    uint64 TakesBeforeChange() const noexcept;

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
    // graph_는 그 그래프의 번호다.
    Result<void> VisitShown(const Visitor& visitor) noexcept;
    void SetTarget(AnimationGraphLiveTarget&& target) noexcept;
    // 기억한 이름의 캐릭터가 새 게임에 있으면 고른다.
    void FindRemembered() noexcept;
    // 도는 그래프를 바꾼 결과를 알린다. 성공했으면 참이다.
    bool Finish(const Result<void>& changed, StringView action) noexcept;

    Allocator& allocator_;
    Args args_{};
    // Start와 Stop 사이에만 있다.
    UniquePtr<AnimationGraphTargetFinder> finder_;
    AnimationGraphLiveTarget target_;
    // 사라진 게임의 캐릭터다. 다음 게임에서 찾는다.
    Optional<AnimationGraphLiveTarget> remembered_;
    // 찾던 게임과, 다음에 찾을 때까지 남은 Update의 수, 그 간격이다.
    uint32 searchedSession_ = 0;
    uint32 searchWait_ = 0;
    uint32 searchInterval_ = 0;
    bool isPaused_ = false;
    AnimationGraphTrace trace_;
    uint32 graph_ = 0;
};

} // namespace rocks::editor
