#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <UiFramework/Layout/StackPanel.h>
#include <ToolElements/Drawers/DrawerDesc.h>
#include <ToolElements/Drawers/DrawerFocus.h>
#include <ToolElements/Drawers/DrawerStyle.h>
#include <ToolElements/Drawers/OutsidePressWatcher.h>

namespace rocks::ui {

class Button;
class DrawerOverlay;
class Overlay;
class TextShaper;

// 서랍 단추 줄이다(Docs/Design/RocksStrata 20.10절 STD158·STD159 — UE SWidgetDrawer). 상태 표시줄
// 같은 줄에 서랍마다 단추(아이콘·글자)를 두고, 누르면 그 서랍 몸체(DrawerOverlay)를 Attach로 받은
// 층에 붙여 아래에서 올린다. 한 번에 서랍 하나만 열린다.
//
// - 내용: 처음 열 때 DrawerDesc::makeContent로 한 번 만들고 그 뒤에는 다시 쓴다(UE 서랍 전용 내용).
//   닫힌 서랍 몸체는 층에서 뗀다(내용은 쥔다). ReleaseContents가 내용을 놓는다.
// - 닫힘: 같은 단추·Toggle·Dismiss·다른 서랍 열기·몸체 안 Esc, 그리고 열린 동안 그 창 Application의
//   누름 관찰자가 본 누름 중 몸체와 단추 줄 밖의 것(메뉴가 열려 있으면 무시 — 그 누름은 메뉴 몫).
//   누름은 삼키지 않는다(아래 부품도 받는다 — UE 초점 이동 닫기와 같은 결과).
// - 초점: 열 때 몸체가 받고, 닫을 때 초점이 아직 몸체 안에 있으면 열기 전 요소로 돌린다(UE
//   OnContentBrowserDismissed·OnOutputLogDismised). 그 요소가 없으면 초점을 비운다.
// - 높이: 서랍마다 비율을 기억한다(처음 style.initialFraction). 끌어 바꾸면 SetOnHeightChanged로
//   알린다(저장은 소유자 몫).
//
// 사용 예(셸 상태 표시줄):
//   auto bar = SharedPtr<DrawerBar>::TryMake(allocator, allocator, shaper, DefaultDrawerStyle());
//   (void)bar.Value()->Attach(drawerLayer, 0);
//   (void)bar.Value()->Register({.id = "ContentDrawer", .buttonText = ..., .makeContent = ...});
//   ... 셸 끝: bar.Value()->ReleaseContents();
//
// 수명: host Overlay는 이 줄보다 오래 살거나 함께 부서진다(소멸자가 붙인 몸체를 뗀다). UI 스레드
// 전용이다.
class ROCKS_TOOLELEMENTS_API DrawerBar final : public StackPanel {
    ROCKS_UI_ELEMENT(DrawerBar, StackPanel)

public:
    DrawerBar(Allocator& allocator, SharedPtr<TextShaper> shaper,
              const DrawerStyle& style) noexcept;
    ~DrawerBar() noexcept override;

    // 몸체를 붙일 층이다(host의 zOrder layer 슬롯). 한 번만 부른다(두 번째 AlreadyExists, 빈 host
    // InvalidArgument).
    Result<void> Attach(const SharedPtr<Overlay>& host, int32 layer) noexcept;

    // 서랍과 그 단추(있으면 곁 요소도)를 더한다(단추는 DrawerDesc::order 순, 같으면 등록 순서).
    // 오류: 빈 id·빈 단추 글·내용 함수 없음·빈 곁 요소 InvalidArgument, 같은 id AlreadyExists,
    // 단추· 곁 요소 만들기·할당 오류.
    Result<void> Register(DrawerDesc&& desc) noexcept;
    // 서랍을 뺀다(열려 있으면 바로 닫고 내용·단추를 놓는다). 모르는 id는 NotFound다.
    Result<void> Unregister(StringView id) noexcept;

    // 서랍을 연다(이미 열렸으면 그대로, 다른 서랍이 열렸으면 그것을 닫는다). 오류: 모르는 id
    // NotFound, Attach 전 NotReady, 내용 함수·몸체 만들기의 오류(열지 않는다 — Error 로그).
    Result<void> Open(StringView id) noexcept;
    // 열렸으면 닫고 아니면 연다(단추·명령). 오류는 Open과 같다.
    Result<void> Toggle(StringView id) noexcept;
    // 열린 서랍을 애니메이션으로 닫는다. 닫을 것이 없으면 거짓이다.
    bool Dismiss() noexcept;
    // 모든 서랍 몸체를 애니메이션 없이 닫고 뗀다(UE CloseDrawerImmediately).
    void CloseImmediately() noexcept;
    // 모든 서랍의 열기·닫기 애니메이션을 끝값으로 바로 끝낸다(닫힌 몸체는 층에서 떨어진다 —
    // DrawerOverlay::FinishAnimation).
    void FinishAnimations() noexcept;
    // 바로 닫고 만든 내용·몸체를 모두 놓는다(셸 끝 — 내용 코드의 모듈을 내리기 전). 다음 Open이
    // 내용을 다시 만든다.
    void ReleaseContents() noexcept;

    // id 서랍이 열렸는지다(닫히는 중이면 거짓).
    bool IsOpen(StringView id) const noexcept;
    // 열린 서랍 id다(없으면 빈 값 — 다음 등록·빼기까지 유효).
    StringView OpenedId() const noexcept;
    usize DrawerCount() const noexcept;
    // id 서랍 단추·몸체(만들기 전 null)·만든 내용(만들기 전 null)·높이 비율이다(시험·self-test).
    Button* FindButton(StringView id) const noexcept;
    DrawerOverlay* FindOverlay(StringView id) const noexcept;
    SharedPtr<Element> FindContent(StringView id) const noexcept;
    // id 서랍 단추 뒤 곁 요소다(DrawerDesc::makeBarContent가 만든 것 — 없으면 null).
    SharedPtr<Element> FindBarContent(StringView id) const noexcept;
    float Fraction(StringView id) const noexcept;
    // 서랍 높이 비율을 정한다(저장한 값 되살리기 — 0..maxFraction으로 자른다). 모르는 id는
    // NotFound, 비유한은 InvalidArgument다.
    Result<void> SetFraction(StringView id, float fraction) noexcept;

    // 줄과 몸체의 모양이다(셸 서랍 머리 단추가 같은 단추 모양을 쓴다).
    const DrawerStyle& Style() const noexcept {
        return style_;
    }

    // 높이를 끌어 바꾼 뒤 부른다(id·비율).
    void SetOnHeightChanged(Delegate<void(StringView, float)>&& callback) noexcept;

private:
    struct Entry;

    Entry* Find(StringView id) const noexcept;
    // 줄에 놓을 칸이다(style.section이 있으면 content를 구획으로 두른다).
    Result<SharedPtr<Element>> MakeCell(const SharedPtr<Element>& content, Vec4 padding,
                                        StackAlignment alignment) noexcept;
    // 칸 슬롯을 entries_ 순서로 다시 놓는다(첫 칸 앞 간격 0).
    void ArrangeButtons() noexcept;
    void RemoveCells(Entry& entry) noexcept;
    Result<SharedPtr<Button>> MakeButton(const DrawerDesc& desc) noexcept;
    // 처음 열 때 내용·몸체를 만든다.
    Result<void> EnsureOverlay(Entry& entry) noexcept;
    void FocusOpened(Entry& entry) noexcept;
    // 몸체 닫기 애니메이션이 끝났다 — 층에서 뗀다.
    void OnOverlayDismissed(Entry& entry) noexcept;
    void Detach(Entry& entry) noexcept;
    // 누름(이미 아래 요소에 감)이 막대·서랍·서랍에서 연 메뉴 밖이면 서랍을 닫는다(20.15절).
    void DismissIfOutside(Span<const SharedPtr<Element>> path) noexcept;
    void StartObserving() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    DrawerStyle style_;
    SharedPtr<Overlay> host_;
    int32 layer_ = 0;
    Array<UniquePtr<Entry>> entries_;
    Entry* opened_ = nullptr;
    DrawerFocus focus_;
    Delegate<void(StringView, float)> onHeightChanged_;
    // 열린 동안만 본다.
    OutsidePressWatcher presses_;
};

} // namespace rocks::ui
