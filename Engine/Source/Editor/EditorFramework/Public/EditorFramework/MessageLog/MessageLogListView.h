#pragma once

#include <EditorFramework/MessageLog/MessageLogListing.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Button;
class Frame;
class HorizontalStack;
class ListView;
class MenuAnchor;
class TextLabel;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class MessageLogListSource;
class MessageLogMessageSource;
class SourceCodeAccess;

// 메시지 목록 하나를 지을 재료다.
struct MessageLogListViewArgs {
    SharedPtr<ui::TextShaper> shaper;
    // 파일 위치를 여는 서비스다(없으면 파일 위치는 Warning이다). 목록보다 오래 산다.
    SourceCodeAccess* sourceCode = nullptr;
    // Copy가 쓰는 clipboard다.
    ui::Platform platform{};
    // 심각도 거르기 메뉴(Show)를 둔다.
    bool hasFilter = true;
    // 보일 메시지가 없을 때의 글이다(무효 Text면 빈 목록이다). 위치와 상태 글이 있는 줄은 그대로다.
    Text emptyText{};
};

// listing 하나를 보이는 메시지 목록이다(UE SMessageLogListing). 위 줄은 거르기 메뉴와 listing의
// 상태 글이고, 그 아래가 메시지다(여럿 고름). 두 번 누르기, Enter, 위치 글 누르기는 그 메시지의
// 위치를 열고, 오른쪽 클릭은 행 메뉴(Copy, 여는 항목, listing 항목), Ctrl+C는 Copy다.
//
// 스스로 바뀐 것을 보지 않는다. 쓰는 쪽이 Refresh를 부른다(타이머나 프레임마다 — 바뀐 때만 다시
// 짓는다). 사용자 동작은 그 전에도 낡은 줄을 쓰지 않는다(EnsureCurrent).
//
// 사용 예:
//   auto list = SharedPtr<MessageLogListView>::TryMake(allocator, allocator);
//   if (auto ready = list.Value()->Initialize({.shaper = shaper, .hasFilter = false}); !ready)
//   {...} list.Value()->SetSource(&source);
//   ...
//   list.Value()->SetSource(nullptr);   // source보다 오래 남을 수 있으면
//
// 수명: source는 떼기 전까지 산다. UI 스레드에서만 쓴다.
class ROCKS_EDITORFRAMEWORK_API MessageLogListView final : public ui::Element {
    ROCKS_UI_ELEMENT(MessageLogListView, ui::Element)

public:
    explicit MessageLogListView(Allocator& allocator) noexcept;
    ~MessageLogListView() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 빈 shaper InvalidArgument, 두 번 부르면 AlreadyExists.
    Result<void> Initialize(MessageLogListViewArgs&& args) noexcept;

    // 보일 listing을 정하는 쪽을 바꾸고 다시 짓는다(null이면 빈 목록이다). Initialize 뒤에 부른다.
    void SetSource(MessageLogListSource* source) noexcept;

    // listing이나 그 내용이 바뀌었으면 다시 짓는다(선택은 지운다).
    void Refresh() noexcept;

    // 보이는 행과 선택이 지금 listing과 맞는지다. 낡았으면 행의 index가 범위를 넘거나 다른 메시지를
    // 가리킬 수 있다. 읽기만 하는 것(고른 글, 여는 항목 활성, 행 묶기)은 낡았으면 빈 값·거짓이다.
    bool IsCurrent() const noexcept;
    // 낡았으면 그 자리에서 다시 짓고 거짓이다(선택이 지워진다). 사용자 동작은 먼저 부르고, 거짓이면
    // 아무것도 하지 않는다. 맞으면 참이다.
    bool EnsureCurrent() noexcept;

    bool IsSeverityShown(MessageLogSeverity severity) const noexcept;
    // 심각도 거르기를 바꾸고 다시 짓는다(Show 메뉴).
    void SetSeverityShown(MessageLogSeverity severity, bool shown) noexcept;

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
    // 고른 메시지를 clipboard에 쓴다. 고른 것이 없으면 아무 일 없다. 실패는 Warning이다.
    void CopySelected() noexcept;
    // 고른 것 가운데 위치를 열 수 있는 메시지가 있는지다.
    bool CanOpenSelected() const noexcept;
    // 고른 것 가운데 위치를 열 수 있는 첫 메시지의 위치를 연다.
    void OpenSelected() noexcept;
    // listing 메시지 index의 위치를 연다. 위치가 없으면 아무 일 없다. 파일 위치인데 여는 서비스가
    // 없으면 Warning이다(실패는 서비스가 알린다). isDoubleClick이면 행을 두 번 누른 것이다.
    void OpenMessage(usize message, bool isDoubleClick = false) noexcept;

    // 지금 listing이다(없거나 고름이 낡았으면 null).
    MessageLogListing* Listing() const noexcept;

    // 부품이다(시험·self-test).
    ui::ListView* Messages() const noexcept {
        return messages_.Get();
    }

    ui::MenuAnchor* RowMenu() const noexcept {
        return rowMenu_.Get();
    }

    // 거르기 메뉴다(hasFilter가 거짓이면 null).
    ui::MenuAnchor* ShowMenu() const noexcept {
        return show_.Get();
    }

    // 목록을 비우는 버튼이다(listing이 AllowsClear일 때만 보인다).
    ui::Button* ClearButton() const noexcept {
        return clear_.Get();
    }

    ui::TextLabel* StatusLabel() const noexcept {
        return status_.Get();
    }

    ui::TextLabel* EmptyLabel() const noexcept {
        return empty_.Get();
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 목록 행의 키와 보이는 자리다(키는 자리 + 1).
    static uint64 KeyOf(usize row) noexcept {
        return static_cast<uint64>(row) + 1;
    }

    static usize RowOf(uint64 key) noexcept {
        return key == 0 ? IndexNone : static_cast<usize>(key - 1);
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    Result<void> BuildBar(ui::HorizontalStack& bar) noexcept;
    Result<void> BuildShowMenu() noexcept;
    Result<void> BuildClearButton() noexcept;
    Result<SharedPtr<ui::Element>> MakeShowMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeRowMenu() noexcept;
    void Rebuild() noexcept;
    void ShowStatus(const Text& status, const Text& toolTip) noexcept;
    uint64 MessageKeyAt(Vec2 window) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SourceCodeAccess* sourceCode_ = nullptr;
    ui::Platform platform_{};
    MessageLogListSource* source_ = nullptr;
    Array<usize> visible_;
    SharedPtr<MessageLogMessageSource> rows_;
    SharedPtr<ui::Frame> frame_;
    SharedPtr<ui::VerticalStack> content_;
    SharedPtr<ui::HorizontalStack> bar_;
    SharedPtr<ui::ListView> messages_;
    SharedPtr<ui::MenuAnchor> show_;
    SharedPtr<ui::Button> clear_;
    SharedPtr<ui::MenuAnchor> rowMenu_;
    SharedPtr<ui::TextLabel> status_;
    SharedPtr<ui::TextLabel> empty_;
    // 마지막 다시 짓기 때의 두 Version이다.
    uint64 sourceVersion_ = 0;
    uint64 listingVersion_ = 0;
    bool showErrors_ = true;
    bool showWarnings_ = true;
    bool showInfo_ = true;
    bool initialized_ = false;
};

} // namespace rocks::editor
