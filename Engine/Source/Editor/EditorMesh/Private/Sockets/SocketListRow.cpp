#include "SocketListRow.h"

#include "../EditorMeshLog.h"
#include "../MeshListRowPaint.h"
#include "MeshSocketEditing.h"
#include "SocketList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace socket_list_row_file {

namespace {

constexpr TextLiteral ImportedToolTipText =
    Loc("MeshEditor.Sockets.ImportedToolTip", "Socket was imported from the source mesh.");
constexpr ui::VectorImageKey ImportedIconKey = ui::VectorImageKey::FromPath("MeshEditor/Imported");

// 이름 왼쪽 여백이다(UE SSocketDisplayItem 20).
constexpr float NameInset = 20.0f;
constexpr float CellGap = 4.0f;
constexpr Vec2 IconSize{16, 16};

} // namespace

} // namespace socket_list_row_file

using namespace socket_list_row_file;

SocketListRow::SocketListRow(Allocator& allocator, SocketList& list) noexcept
    : Element(allocator), allocator_(allocator), list_(list), shownName_(allocator) {
}

SocketListRow::~SocketListRow() noexcept = default;

Result<void> SocketListRow::Initialize() noexcept {
    if (editor_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto editor = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, list_.Shaper(),
                                                             list_.PlatformServices());
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    // 여럿을 골랐을 때 다시 누르는 것은 하나로 좁히는 것이지 이름 바꾸기가 아니다.
    auto ready = editor.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .isSelected = Delegate<bool()>::CreateLambda(
             [this]() noexcept { return selected_ && list_.CanRename(); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 return list_.Editing().ValidateName(Socket(), text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 HandleCommitted(text, reason == ui::TextCommitReason::Cleared);
             })});
    if (ready) {
        ready = TryAddChild(editor.Value());
    }

    if (!ready) {
        return ready;
    }

    editor_ = editor.Value();
    // 긴 이름은 칸 경계에서 자른다.
    editor_->SetClipping(ui::ElementClipping::OnDemand);
    return BuildIcon();
}

Result<void> SocketListRow::BuildIcon() noexcept {
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    icon.Value()->SetDesiredSize(IconSize);
    auto ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ImportedIconKey, IconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = ui::SetTextToolTip(*icon.Value(), allocator_, list_.Shaper(),
                                   Text(ImportedToolTipText));
    }

    if (ready) {
        ready = TryAddChild(icon.Value());
    }

    if (ready) {
        icon_ = icon.Value();
        icon_->SetVisibility(ui::Visibility::Collapsed);
    }

    return ready;
}

void SocketListRow::HandleCommitted(StringView text, bool cancelled) noexcept {
    if (item_.key == 0) {
        return;
    }

    // 취소는 원래 글로 온다.
    if (!cancelled && text != shownName_.View()) {
        // 실패는 편집이 알린다.
        (void)list_.Editing().Rename(Socket(), text);
    }

    if (!list_.List()->IsRefreshPending()) {
        // 거절된 글이나 고치는 동안 밖에서 바뀐 이름을 되돌린다. 실패는 Bind가 Warning으로 남긴다.
        (void)Bind(item_);
    }
}

Result<void> SocketListRow::Bind(ui::TableItem item) noexcept {
    if (!editor_ || !icon_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (item_.key != item.key) {
        CancelEditing();
    }

    item_ = item;
    const MeshSocketEditing& editing = list_.Editing();
    editor_->SetReadOnly(!editing.CanEdit());
    String name(allocator_);
    auto bound = editing.NameText(Socket(), name);
    if (bound && editor_->IsInEditMode() && name.View() != shownName_.View()) {
        // 고치는 동안 이 번호의 소켓이 바뀌었다. 확정하면 다른 소켓의 이름을 바꾼다.
        CancelEditing();
    }

    if (bound && !editor_->IsInEditMode()) {
        bound = shownName_.TryAssign(name.View());
        if (bound) {
            bound = editor_->SetText(shownName_.View());
        }
    }

    const Span<const SocketEntry> entries = editing.State().Entries();
    const bool imported = Socket() < entries.Size() && entries[Socket()].imported;
    icon_->SetVisibility(imported ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!bound) {
        Log::Warning(LogEditorMesh, "Socket list row {Row} could not be shown: {Error}", Socket(),
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void SocketListRow::CancelEditing() noexcept {
    if (editor_) {
        editor_->CancelPendingEnter();
        editor_->CancelEditMode();
    }
}

void SocketListRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

ui::InlineEditableText* SocketListRow::Editor() const noexcept {
    return editor_.Get();
}

ui::Frame* SocketListRow::ImportedIcon() const noexcept {
    return icon_.Get();
}

Vec2 SocketListRow::ComputeDesiredSize(float) const noexcept {
    return {0, SocketListRowHeight};
}

Result<void> SocketListRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!editor_ || !icon_) {
        return Result<void>::Success();
    }

    float right = geometry.size.x - CellGap;
    Result<void> placed = Result<void>::Success();
    if (icon_->GetVisibility() != ui::Visibility::Collapsed) {
        right -= IconSize.x;
        placed = icon_->ArrangeIfNeeded(geometry.MakeChild(
            IconSize, {1, 0, 0, 1, right, (geometry.size.y - IconSize.y) * 0.5f}, {}, {}));
        right -= CellGap;
    }

    if (placed) {
        placed = editor_->ArrangeIfNeeded(
            geometry.MakeChild({math::Max(0.0f, right - NameInset), geometry.size.y},
                               {1, 0, 0, 1, NameInset, 0}, {}, {}));
    }

    return placed;
}

Result<void> SocketListRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    return PaintMeshListRow(
        list, GetGeometry(),
        {.selected = selected_, .hovered = hoverCount_ != 0, .alternate = item_.listIndex % 2 != 0},
        layer);
}

void SocketListRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void SocketListRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
