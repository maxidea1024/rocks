#pragma once

#include <EditorFramework/MessageLog/MessageLogListing.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ListView;
class MenuAnchor;
class Splitter;
class TextLabel;
class TextShaper;
class UiTimer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class MessageLogCategorySource;
class MessageLogMessageSource;
class MessageLogRegistry;
class SourceCodeAccess;

// Message Log 패널 내용이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D5 — UE
// SMessageLog·SMessageLogListing). 분할 막대가 왼쪽 범주 목록(머리 `Category`)과 오른쪽 listing을
// 0.28 : 0.72로 나눈다. 오른쪽 위 줄은 `SHOW` 거르기 메뉴(Errors·Warnings·Info)와 listing 상태 글,
// 그 아래 고른 listing의 보이는 메시지 목록(여럿 고름)이다. 행 두 번 누르기·Enter·위치 글은 원천을
// 열고, 오른쪽 누름은 행 메뉴(Copy·Open Source·listing 항목), Ctrl+C는 Copy다. 0.2 s마다
// 등록부·listing Version을 보고 바뀐 때만 다시 짓는다.
//
// 사용 예(패널 내용 함수):
//   auto view = SharedPtr<MessageLogView>::TryMake(allocator, allocator, shaper,
//   *context.messageLogs,
//                                                  context.sourceCode, clipboard);
//   if (auto ready = view.Value()->Initialize(); !ready) { ... }
//
// 수명: 등록부·원천 열기 서비스는 이 내용보다 오래 산다(셸 수명). UI 스레드에서만 쓴다.
class MessageLogView final : public ui::Element {
    ROCKS_UI_ELEMENT(MessageLogView, ui::Element)

public:
    // 고른 범주가 없음을 나타내는 값이다.
    static constexpr usize NoListing = IndexNone;

    MessageLogView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                   MessageLogRegistry& registry, SourceCodeAccess* sourceCode,
                   ui::Platform platform) noexcept;
    ~MessageLogView() noexcept override;

    // 부품을 만들고 첫 listing(보이기 요청이 있으면 그것)을 고른다. 오류: 할당 실패, 빈 shaper
    // InvalidArgument, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // 등록부·고른 listing의 Version이나 보이기 요청을 보고 바뀐 때만 다시 짓는다(타이머 — 시험은
    // 직접 부른다).
    void Refresh() noexcept;

    // 보이는 행·선택이 지금 등록부·고른 listing과 맞는지다(둘의 Version이 마지막으로 다시 지을 때와
    // 같다 — 37-EI6f4d.ko.md d3 리뷰 M1). 낡았으면 보이는 행의 index가 범위를 넘거나 다른 메시지를
    // 가리킬 수 있다. 읽기만 하는 것(고른 글·Open Source 활성·행 묶기)은 낡았으면 빈 값·거짓이다.
    bool IsCurrent() const noexcept;
    // 낡았으면 그 자리에서 다시 짓고 거짓이다(선택이 지워진다). 사용자 동작(Copy·Enter·Open
    // Source·행 메뉴·위치 글 누름)은 먼저 부르고, 거짓이면 아무것도 하지 않는다. 맞으면 참이다.
    bool EnsureCurrent() noexcept;

    // 고른 범주의 등록부 index다(없으면 NoListing).
    usize SelectedListing() const noexcept {
        return selectedListing_;
    }

    // 등록부 index(< 등록부 Count) 범주를 고르고 메시지 목록을 다시 짓는다(선택은 지운다). 범주
    // 목록이 낡았으면 먼저 다시 짓는다. 오류: 범위 밖 InvalidArgument.
    Result<void> SelectListing(usize index) noexcept;

    bool IsSeverityShown(MessageLogSeverity severity) const noexcept;
    // 심각도 거르기를 바꾸고 메시지 목록을 다시 짓는다(SHOW 메뉴).
    void SetSeverityShown(MessageLogSeverity severity, bool shown) noexcept;

    // 범주 목록의 범주 수다(등록부 수와 같다 — 마지막 다시 짓기 때).
    usize CategoryCount() const noexcept;
    const Text& CategoryName(usize index) const noexcept;

    // 보이는 메시지 수와 보이는 자리 row의 listing 메시지 index다.
    usize VisibleCount() const noexcept {
        return visible_.Size();
    }

    usize VisibleMessage(usize row) const noexcept {
        return visible_[row];
    }

    // 고른 메시지의 listing index를 보이는 순서로 out에 담는다. 오류: 할당 실패.
    Result<void> SelectedMessages(Array<usize>& out) const noexcept;
    // 보이는 자리 row의 메시지를 고른다(다른 선택은 지운다). 오류: 범위 밖 InvalidArgument.
    Result<void> SelectRow(usize row) noexcept;

    // 고른 메시지의 복사 글(줄마다, 보이는 순서)이다. 오류: 할당 실패, listing 글 오류.
    Result<void> SelectedText(String& out) const noexcept;
    // 고른 메시지를 클립보드에 쓴다(Copy·Ctrl+C). 고른 것이 없으면 아무 일 없다. 실패는
    // Warning이다.
    void CopySelected() noexcept;
    // 고른 것 중 위치가 있는 첫 메시지가 있는지다(Open Source 활성).
    bool CanOpenSelectedSource() const noexcept;
    // 고른 것 중 위치가 있는 첫 메시지의 원천을 연다.
    void OpenSelectedSource() noexcept;
    // listing 메시지 index의 원천을 연다. 위치가 없으면 아무 일 없다. 원천 열기 서비스가 없으면
    // Warning이다(실패는 서비스가 Warning·알림으로 알린다).
    void OpenMessageSource(usize message) noexcept;

    // 고른 listing이다(없으면 nullptr).
    MessageLogListing* SelectedListingObject() const noexcept;

    // 부품이다(시험·self-test).
    ui::ListView* Categories() const noexcept {
        return categories_.Get();
    }

    ui::ListView* Messages() const noexcept {
        return messages_.Get();
    }

    ui::MenuAnchor* RowMenu() const noexcept {
        return rowMenu_.Get();
    }

    ui::MenuAnchor* ShowMenu() const noexcept {
        return show_.Get();
    }

    ui::TextLabel* StatusLabel() const noexcept {
        return status_.Get();
    }

    ui::TextLabel* EmptyHint() const noexcept {
        return emptyHint_.Get();
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    static uint64 KeyOf(usize index) noexcept {
        return static_cast<uint64>(index) + 1;
    }

    static usize IndexOf(uint64 key) noexcept {
        return key == 0 ? NoListing : static_cast<usize>(key - 1);
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnUiHostServicesChanged() noexcept override;

private:
    Result<void> BuildLeft(ui::Splitter& splitter) noexcept;
    Result<void> BuildRight(ui::Splitter& splitter) noexcept;
    Result<SharedPtr<ui::Element>> MakeShowMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeRowMenu() noexcept;
    // 범주 목록을 등록부로 다시 짓는다(이름 복제).
    void RebuildCategories() noexcept;
    // 고른 listing으로 보이는 메시지·상태 글을 다시 짓는다.
    void RebuildMessages() noexcept;
    uint64 MessageKeyAt(Vec2 window) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    MessageLogRegistry& registry_;
    SourceCodeAccess* sourceCode_;
    ui::Platform platform_;
    Array<Text> categoryNames_;
    Array<usize> visible_;
    SharedPtr<MessageLogCategorySource> categorySource_;
    SharedPtr<MessageLogMessageSource> messageSource_;
    SharedPtr<ui::Splitter> splitter_;
    SharedPtr<ui::ListView> categories_;
    SharedPtr<ui::ListView> messages_;
    SharedPtr<ui::MenuAnchor> show_;
    SharedPtr<ui::MenuAnchor> rowMenu_;
    SharedPtr<ui::TextLabel> status_;
    SharedPtr<ui::TextLabel> emptyHint_;
    SharedPtr<ui::UiTimer> timer_;
    usize selectedListing_ = NoListing;
    // 마지막 다시 짓기 때의 등록부·listing Version이다.
    uint64 registryVersion_ = 0;
    uint64 listingVersion_ = 0;
    // 고른 listing의 등록 번호다(등록부가 바뀌어도 같은 listing을 잇는다 — 0은 없음).
    uint32 selectedSerial_ = 0;
    bool showErrors_ = true;
    bool showWarnings_ = true;
    bool showInfo_ = true;
    // 범주 목록을 코드가 고르는 중이다(선택 바뀜 알림을 무시한다).
    bool selectingCategory_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
