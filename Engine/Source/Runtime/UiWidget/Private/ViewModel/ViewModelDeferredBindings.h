#pragma once

#include <Core/Containers/Array.h>
#include "ViewModelBindingGuard.h"
#include <Core/Memory/SharedPtr.h>
#include <UiCore/UiHostServices.h>
#include <UiWidget/ViewModel/ViewModelExecution.h>

namespace rocks::ui {

// WidgetViewModels의 지연·매 프레임 실행 상태다(53.5.2절 8항). 구독 delegate가 이것을 직접
// 잡는다 — 통지 안에서 WidgetViewModels를 다시 빌리지 않는다(배치 전 처리 중 결합이 같은 인스턴스
// 통지를 부를 수 있다). 키는 결합 번호 * 2 + 방향(1이 역방향)이다.
struct ViewModelDeferredBindings {
    explicit ViewModelDeferredBindings(Allocator& allocator) noexcept
        : forward(allocator), reverse(allocator), pending(allocator), executed(allocator),
          emptyWarned(allocator) {
    }

    // 결합마다 방향별 실행이다(그 방향이 없으면 null). ConnectBindings가 새로 만든다 — 실행 중인
    // 쪽은 사본 참조로 산다.
    Array<SharedPtr<ViewModelBindingGuard>> forward;
    Array<SharedPtr<ViewModelBindingGuard>> reverse;
    // 실행을 기다리는 키다(넣은 순서, 같은 키는 한 번 — UE AddDelayedBinding).
    Array<usize> pending;
    // executedPass 배치(또는 지금 FlushDelayed 한 번)에 이미 실행한 키다.
    Array<usize> executed;
    uint64 executedPass = 0;
    // Tick 결합을 마지막으로 실행한 배치다.
    uint64 tickedPass = 0;
    // 처리를 건 호스트 묶음이다. 비었으면 트리 밖이라 기다린다.
    WeakPtr<UiHostServices> host;
    // 처리 세대다. 붙기·Destruct가 올리고, 옛 세대의 대기열 항목은 아무것도 하지 않는다.
    uint64 generation = 0;
    // 지금 세대의 배치 전 항목·프레임 시작 항목이 대기열에 있는지다.
    bool layoutQueued = false;
    bool frameQueued = false;
    // 대기 목록을 도는 중이다(그 사이 든 키는 도는 쪽이 줍는다 — 대기열에 따로 넣지 않는다).
    bool flushing = false;
    // 결합마다 빈 소스·빈 경로 끝 Warning을 냈는지다(53.5.4절 11항 — 결합마다 한 번, 한 곳).
    // WidgetViewModels·경로 감시자·변환 실행이 함께 본다. Reset(Destruct)과 그 결합 소스 교체가
    // 지운다.
    Array<bool> emptyWarned;
    // 활성 Tick 결합이 있는지다.
    bool hasTick = false;
    ObjectRegistry* objects = nullptr;
    // 이 상태를 가진 WidgetViewModels handle이다.
    ObjectHandle self{};
    // 자기 약한 참조다 — 대기열 항목이 WidgetViewModels를 빌리지 못했을 때 대기 표시를 내린다
    // (53.5.4절 7항).
    WeakPtr<ViewModelDeferredBindings> weakSelf;

    // key를 대기 목록에 넣고(이미 있으면 그대로) 처리를 건다.
    void Queue(usize key) noexcept;
    // 지금 세대의 배치 전 처리를 건다(트리 밖이거나 이미 걸렸으면 아무 일도 없다).
    void Schedule() noexcept;
    // 다음 프레임의 배치 전 처리를 건다(프레임 시작 대기열을 거친다 — 같은 배치 바퀴에 다시 들지
    // 않게).
    void ScheduleNextFrame() noexcept;
    // 처리를 host에 새로 건다(세대를 올린다). host가 null이면 트리 밖으로 둔다.
    void Rebind(const SharedPtr<UiHostServices>& host) noexcept;
    // 대기 목록·세대·호스트를 비운다(Destruct — UE RemoveDelayedBindings).
    void Reset() noexcept;
    // binding의 빈 소스·빈 끝을 이번에 처음 만났으면 표시하고 참이다(이미 알렸거나 범위 밖이면
    // 거짓 — 표시 칸이 모자라면 늘린다).
    bool FirstEmpty(usize binding) noexcept;
    // binding의 표시를 지운다(소스가 바뀌어 다시 알릴 수 있다).
    void ClearEmpty(usize binding) noexcept;
    // 구독 delegate다. 즉시 결합은 통지 값을 guard로 바로 쓰고, 지연 결합은 key를 state 대기
    // 목록에 넣는다(값은 실행 때 다시 읽는다 — 53.5.2절 8항).
    static WidgetFieldBindings::Setter
    NotifySetter(const SharedPtr<ViewModelBindingGuard>& guard,
                 const SharedPtr<ViewModelDeferredBindings>& state, ViewModelExecution execution,
                 usize key) noexcept;
};

} // namespace rocks::ui
