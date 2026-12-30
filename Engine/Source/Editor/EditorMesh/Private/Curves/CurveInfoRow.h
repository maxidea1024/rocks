#pragma once

#include "CurveInfoEdits.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class CheckBox;
class Frame;
class InlineEditableText;
class TextLabel;
enum class CheckState : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class CurveInfoList;
struct CurveInfoItem;

// CurveInfoList의 행이다(Docs/Design/MeshEditor 17.11절 MX9g2 2): 고칠 수 있는 이름, 종류를 켜고
// 끄는 아이콘 둘, 연결 본의 수, Max LOD. 칸 자리는 열 머리를 따른다. 목록이 행을 다시 쓰므로 Bind가
// 값을 바꾼다. 바탕과 글자색은 목록이 맡는다. 소유 스레드 전용이다.
class CurveInfoRow final : public ui::Element {
    ROCKS_UI_ELEMENT(CurveInfoRow, ui::Element)

public:
    CurveInfoRow(Allocator& allocator, CurveInfoList& list) noexcept;
    ~CurveInfoRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당·셰이핑의 오류.
    Result<void> Initialize() noexcept;
    // 항목 item을 보인다. 오류: Initialize 전이거나 목록에 없는 키 NotReady, 글자의 오류.
    Result<void> Bind(ui::TableItem item) noexcept;
    // 고치던 이름을 버린다.
    void CancelEditing() noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // 보이는 커브의 이름이다.
    Name Curve() const noexcept {
        return curve_;
    }

    ui::InlineEditableText* Editor() const noexcept;
    // 시험이 보는 칸이다.
    ui::CheckBox* FlagBox(CurveInfoFlag flag) const noexcept;
    ui::TextLabel* Bones() const noexcept;
    ui::TextLabel* MaxLod() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    static constexpr usize FlagCount = 2;

    Result<void> BuildEditor() noexcept;
    Result<void> BuildFlag(CurveInfoFlag flag) noexcept;
    Result<void> BuildCounts() noexcept;
    Result<void> BindName(const CurveInfoItem& curve) noexcept;
    Result<void> ShowFlag(CurveInfoFlag flag, bool set) noexcept;
    void HandleCommitted(StringView text, bool canceled) noexcept;
    void HandleFlag(CurveInfoFlag flag, ui::CheckState state) noexcept;

    Allocator& allocator_;
    CurveInfoList& list_;
    SharedPtr<ui::InlineEditableText> editor_;
    SharedPtr<ui::CheckBox> flags_[FlagCount];
    SharedPtr<ui::Frame> flagIcons_[FlagCount];
    SharedPtr<ui::TextLabel> bones_;
    SharedPtr<ui::TextLabel> maxLod_;
    ui::TableItem item_{};
    Name curve_{};
    // 이름 칸을 열 때의 글이다. 그대로 확정하면 고치지 않는다.
    String shownName_;
};

} // namespace rocks::editor
