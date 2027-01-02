#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/ClippingRowRule.h>

namespace rocks::ui {

// 넘치는 자식을 잘라 내는 가로 줄이다(Docs/Design/UiToolkit 32.3절 — UE SClippingHorizontalBox).
// 원하는 크기는 모든 항목의 합이다(넘침 버튼 제외). 합이 배정 폭을 넘으면(ceil 반올림 — subpixel
// 차이는 넘침이 아니다, UE PrioritizedResize) 우선순위가 높은 항목부터(같으면 앞에서부터) 넣고,
// 들어가지 않는 항목부터 그 뒤 순서를 모두 **잘림** 상태로 둔다. 넘침 메뉴에 나올 항목이 잘리면
// 넘침 버튼 자리를 남긴다. 잘린 자리는 왼쪽으로 당기고 남는 폭은 늘어나는 항목이 나눠 받는다
// (항목마다 ClippingRowRule — 정하지 않으면 모두 같은 우선순위라 뒤쪽부터 잘린다). 잘린 항목은
// 그리기·hit·키 경로·초점 검색에서 빠지고(ActiveChildren에서 뺀다), 보이기(visibility)는 건드리지
// 않는다 — Collapsed로 접으면 원하는 폭이 0이 되어 다음 프레임에 연쇄로 접히고, 명령 보이기
// 묶음과도 부딪친다. 잘린 항목도 배치 때 따로 재므로 넓혀지면 다시 보인다. 넘침 버튼은 넘침 메뉴에
// 나올 항목이 잘렸을 때만 오른쪽 끝(배정 폭 − 버튼 폭 − 여백 오른쪽)에 둔다.
//
// 잘린 항목(또는 그 안)이 사용자 0의 키보드 초점을 들고 있으면 다음 프레임 시작에 초점을 넘침
// 버튼으로 옮기고, 잘린 항목마다 정리 콜백(SetOnClippedCleanup — 열린 메뉴 닫기 등)을 부른다. 넘침
// 버튼이 필요 없어지면 콜백을 IndexNone으로 부른다(열린 넘침 메뉴 닫기). 배치 중에는 초점·메뉴를
// 바꾸지 않는다(다음 프레임 정리 — 메뉴 막대 R16 규칙).
//
// 사용 예:
//   auto row = SharedPtr<ClippingRow>::TryMake(allocator, allocator);
//   (void)row.Value()->TryAddItem(saveButton);
//   (void)row.Value()->SetOverflowButton(moreButton, {2, 0, 2, 0});
//   if (row.Value()->IsClipped(3)) { /* 넘침 메뉴에 3번 항목을 넣는다 */ }
class ROCKS_UIFRAMEWORK_API ClippingRow : public Element {
    ROCKS_UI_ELEMENT(ClippingRow, Element)

public:
    explicit ClippingRow(Allocator& allocator) noexcept;

    // 항목을 끝에 더한다(넘침 버튼 앞). TryAddChild도 같다. null이면 InvalidArgument다.
    Result<void> TryAddItem(const SharedPtr<Element>& item) noexcept;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    // 넘침 버튼을 정한다(옛 버튼은 뗀다). padding은 UE WrapButtonStyle
    // Padding(왼·위·오른·아래)이다: 넘침 자리는 버튼 폭 + 왼·오른 여백이고, 버튼은 배정 폭 − 버튼
    // 폭 − 오른 여백에 줄 높이로 놓이며 음수 여백만 경계를 밖으로 넓힌다(Slim (0, −6, −4, −6) —
    // 위·아래·오른쪽으로 늘어남). null이면 넘침 버튼을 없앤다(잘린 항목은 그냥 숨는다).
    // focusTarget은 잘린 항목의 초점을 옮길 요소다(넘침 칸이 구분선 + 버튼 묶음이면 그 버튼 —
    // 비우면 button 자체). 새 버튼을 먼저 넣고 옛 버튼을 떼므로 넣기가 실패하면(메모리 부족)
    // 아무것도 바뀌지 않는다.
    Result<void> SetOverflowButton(const SharedPtr<Element>& button, Vec4 padding = {},
                                   const SharedPtr<Element>& focusTarget = {}) noexcept;
    bool RemoveChild(Element& child) noexcept override;
    // index 항목을 item으로 바꾼다(같은 자리 — 옛 항목은 뗀다). 항목 수·잘림 경계·넘침 버튼은
    // 그대로이고 다음 배치가 다시 판정한다. 범위 밖·null·이미 붙은 item이면 InvalidArgument이고
    // 아무것도 바꾸지 않는다. 옛 항목이 초점을 들었으면 초점은 일반 떼기 규칙을 따른다.
    Result<void> ReplaceItem(usize index, const SharedPtr<Element>& item) noexcept;

    // index 항목의 규칙이다. 다음 배치가 받는다. 범위 밖이면 InvalidArgument다.
    Result<void> SetItemRule(usize index, const ClippingRowRule& rule) noexcept;
    // 범위 밖이면 기본 규칙이다.
    ClippingRowRule ItemRule(usize index) const noexcept;

    usize ItemCount() const noexcept;
    Element* ItemAt(usize index) const noexcept;
    Element* OverflowButton() const noexcept;
    // index 항목이 마지막 배치에서 잘렸는지다. 범위 밖이면 false다.
    bool IsClipped(usize index) const noexcept;
    // 마지막 배치에 넘침 메뉴로 간 항목이 있었는지다(넘침 버튼이 보인다).
    bool IsOverflowing() const noexcept;
    // 잘린 항목 정리 콜백이다(다음 프레임 시작 — 잘린 항목 번호마다, 넘침 버튼이 사라졌으면
    // IndexNone). 콜백 안에서 이 줄의 항목을 더하거나 빼면 안 된다.
    void SetOnClippedCleanup(Delegate<void(usize)>&& callback) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Span<const SharedPtr<Element>> ActiveChildren() const noexcept override;

protected:
    // 호스트 알림(다른 앱으로 옮김·같은 앱에 다시 붙음·루트가 팝업 층으로 감싸짐)이 오면 걸어 둔
    // 정리 예약을 버리고, 다음 배치가 바뀜 판정과 상관없이 다시 예약한다.
    void OnUiHostServicesChanged() noexcept override;

private:
    struct ItemState {
        ClippingRowRule rule{};
        bool clipped = false;
        // 우선순위 순서로 훑을 때 이번 배치에서 이미 본 항목인가다.
        bool visited = false;
    };

    // 폭 allotted에 넣을 항목을 고른다(items_의 clipped를 새로 정한다).
    void ChooseClipped(float allotted, float overflowSpace) noexcept;
    // 아직 보지 않은 항목 가운데 우선순위가 가장 높은 것이다(같으면 앞 — 없으면 IndexNone).
    usize NextByPriority() const noexcept;
    // 앞 배치에서 보이던 항목이 이번에 잘렸는지다.
    bool HasNewlyClipped() const noexcept;

    // 잘림 표시로 활성 자식 목록을 다시 만든다.
    Result<void> RebuildActive() noexcept;
    // 잘린 항목이 초점을 들었거나 넘침 버튼이 사라졌으면 다음 프레임 정리를 예약한다.
    void ScheduleCleanup() noexcept;
    void Cleanup() noexcept;
    // 활성 목록 밖 자식(잘린 항목·접힌 넘침 버튼)을 잰다 — 넓혀지면 다시 넣기 위해.
    Result<void> MeasureInactive() noexcept;

    Array<SharedPtr<Element>> active_;
    SharedPtr<Element> overflow_;
    SharedPtr<Element> overflowFocus_;
    Vec4 overflowPadding_{};
    // 항목마다 규칙과 잘림이다(항목과 같은 길이).
    Array<ItemState> items_;
    // 마지막 배치에서 넘침 버튼을 보였는지다(항목을 빼면 잘림 표시가 먼저 바뀌므로 따로 둔다).
    bool overflowShown_ = false;
    bool overflowHidden_ = false;
    Delegate<void(usize)> onClippedCleanup_;
    SharedPtr<UiTimer> cleanup_;
    // 호스트 알림으로 버린 예약이 있다(다음 배치가 다시 건다).
    bool cleanupLost_ = false;
};

} // namespace rocks::ui
