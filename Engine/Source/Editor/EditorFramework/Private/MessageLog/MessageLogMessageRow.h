#pragma once

#include <EditorFramework/MessageLog/MessageLogListing.h>

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 메시지 행 높이다(목록 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float MessageLogMessageRowHeight = 22.0f;

// Message Log 메시지 목록의 행이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D5 — UE
// SMessageLogMessageListRow). 한 줄에 심각도 아이콘(16), 코드(흐림), 메시지(남는 폭, 넘치면 줄이고
// 툴팁에 전체), 위치 글(`파일 이름:줄:열`이나 이름, 링크 색 — 누르면 원천을 연다, 툴팁은 전체 경로)
// 순서다. 목록이 행을 다시 쓰므로 Bind가 글을 바꾼다. UI 스레드에서만 쓴다.
class MessageLogMessageRow final : public ui::Element {
    ROCKS_UI_ELEMENT(MessageLogMessageRow, ui::Element)

public:
    // 위치 글을 누르면 부른다(인자는 행 키).
    using OpenHandler = Delegate<void(uint64)>;

    MessageLogMessageRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MessageLogMessageRow() noexcept override;

    // 글 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize(OpenHandler&& onOpen) noexcept;
    // item의 메시지로 바꾼다. 오류: Initialize 전 NotReady, 셰이핑·할당 오류.
    Result<void> Bind(ui::TableItem item, const MessageLogMessageView& message) noexcept;
    void SetSelected(bool selected) noexcept;

    uint64 Key() const noexcept {
        return item_.key;
    }

    // 위치 글이 있는지다(위치 없는 메시지는 칸이 비었다).
    bool HasLocation() const noexcept {
        return hasLocation_;
    }

    // 칸 글이다(시험).
    ui::TextLabel* CodeLabel() const noexcept {
        return code_.Get();
    }

    ui::TextLabel* TextLabelCell() const noexcept {
        return text_.Get();
    }

    ui::TextLabel* LocationLabel() const noexcept {
        return location_.Get();
    }

    MessageLogSeverity Severity() const noexcept {
        return severity_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    bool IsOverLocation(Vec2 position) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> code_;
    SharedPtr<ui::TextLabel> text_;
    SharedPtr<ui::TextLabel> location_;
    OpenHandler onOpen_;
    ui::TableItem item_{};
    MessageLogSeverity severity_ = MessageLogSeverity::Info;
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool hasLocation_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
