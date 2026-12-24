#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Frame;
class InlineEditableText;

} // namespace rocks::ui

namespace rocks::editor {

class SocketList;

// 소켓 목록의 행이다(Docs/Design/MeshEditor 16.5절 2): 이름 칸과, 임포트한 소켓이면 오른쪽
// 아이콘이다. 목록이 행을 다시 쓰므로 Bind가 값을 바꾼다. 소유 스레드 전용이다.
class SocketListRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SocketListRow, ui::Element)

public:
    SocketListRow(Allocator& allocator, SocketList& list) noexcept;
    ~SocketListRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당·셰이핑의 오류.
    Result<void> Initialize() noexcept;
    // 항목 item을 보인다. 같은 소켓을 고치는 중이면 이름 칸은 그대로 둔다. 오류: Initialize 전
    // NotReady, 이름 읽기·셰이핑의 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;
    // 고치던 이름을 확정하지 않고 닫는다.
    void CancelEditing() noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // 보이는 소켓의 번호다.
    uint32 Socket() const noexcept {
        return static_cast<uint32>(item_.key - 1);
    }

    ui::InlineEditableText* Editor() const noexcept;
    ui::Frame* ImportedIcon() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Result<void> BuildIcon() noexcept;
    void HandleCommitted(StringView text, bool cancelled) noexcept;

    Allocator& allocator_;
    SocketList& list_;
    SharedPtr<ui::InlineEditableText> editor_;
    SharedPtr<ui::Frame> icon_;
    // 이름 칸에 보인 글이다(바꾸지 않은 확정을 가린다).
    String shownName_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
};

} // namespace rocks::editor
