// 가상 텍스처의 상태 행(Docs/Design/VirtualTexture 9.1.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureEditorAllocator.h"
#include "VirtualTextureEditorLog.h"
#include "VirtualTextureStatusDetails.h"
#include "VirtualTextureStatusRow.h"
#include "VirtualTextureStatusTexts.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/Element.h>

namespace rocks::editor {

namespace {

using StatusElement = Result<SharedPtr<ui::Element>>;

constexpr StringView StatusCategory("Virtual Texture");
constexpr TextLiteral StatusNameText = Loc("VirtualTextureEditor.Status.Name", "Status");

} // namespace

VirtualTextureStatusRow::VirtualTextureStatusRow(
    const InspectorLayoutBuilder& layout, WeakPtr<VirtualTextureStatusDetails>&& details) noexcept
    : registry_(layout.Registry()), details_(Move(details)), rowUi_(layout.RowUi()),
      targets_(VirtualTextureEditorAllocator()), issues_(VirtualTextureEditorAllocator()),
      refresh_(layout.RefreshRequest()) {
}

Result<void> VirtualTextureStatusRow::Add(InspectorLayoutBuilder& layout) noexcept {
    if (auto copied = targets_.TryAppend(layout.Targets()); !copied) {
        return copied;
    }

    const SharedPtr<VirtualTextureStatusRow> self = SharedFromThis();
    InspectorCustomRow row;
    row.tag = Tag;
    row.name = Text(StatusNameText);
    row.filterText = Text(StatusNameText);
    row.visible = Delegate<bool()>::CreateLambda([self]() noexcept { return self->Search(); });
    row.makeWholeRow = InspectorRowFactory::CreateLambda(
        [self](Allocator& allocator) noexcept { return self->Make(allocator); });
    return layout.AddCustomRow(StatusCategory, Move(row));
}

void VirtualTextureStatusRow::Refresh() noexcept {
    const bool wasShown = !issues_.IsEmpty();
    if (Search() != wasShown) {
        refresh_.Request();
    }
}

bool VirtualTextureStatusRow::Search() noexcept {
    const SharedPtr<VirtualTextureStatusDetails> details = details_.Lock();
    Array<VirtualTextureStatusIssue> found(VirtualTextureEditorAllocator());
    auto searched = details ? details->Collect(registry_, targets_.View(), found)
                            : Result<bool>::Failure(ErrorCode::NotReady);
    isSearching_ = searched && !searched.Value();
    if (!searched) {
        // 모듈을 내린 뒤에 남은 행은 조용히 숨긴다.
        if (searched.Error() != ErrorCode::NotReady && !isFailureLogged_) {
            Log::Warning(LogVirtualTextureEditor,
                         "The status of the virtual textures could not be checked: {Error}",
                         ErrorCodeName(searched.Error()));
            isFailureLogged_ = true;
        }

        issues_.Clear();
        return false;
    }

    isFailureLogged_ = false;
    bool isSame = found.Size() == issues_.Size();
    for (usize index = 0; isSame && index < found.Size(); ++index) {
        isSame = found[index] == issues_[index];
    }

    if (isSame) {
        return !issues_.IsEmpty();
    }

    issues_ = Move(found);
    const SharedPtr<ui::NoticeBox> box = box_.Lock();
    if (!box || issues_.IsEmpty()) {
        return !issues_.IsEmpty();
    }

    if (auto set = box->SetMessage(VirtualTextureStatusText(issues_.View())); !set) {
        Log::Warning(LogVirtualTextureEditor,
                     "The status row of the virtual textures could not be updated: {Error}",
                     ErrorCodeName(set.Error()));
    }

    return true;
}

StatusElement VirtualTextureStatusRow::Make(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::NoticeBox>::TryMake(allocator, allocator, rowUi_.shaper);
    if (!box) {
        return StatusElement::Failure(box.Error());
    }

    auto made = box.Value()->Initialize({.kind = ui::NoticeKind::Warning,
                                         .message = VirtualTextureStatusText(issues_.View()),
                                         .fontSize = rowUi_.fontSize});
    if (!made) {
        return StatusElement::Failure(made.Error());
    }

    box_ = WeakPtr<ui::NoticeBox>(box.Value());
    return StatusElement::Success(SharedPtr<ui::Element>(box.Value()));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
