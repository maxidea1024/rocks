// 지형 패널의 스크립트 brush 묶음(Docs/Design/Terrain 18.10.2절): 목록과 안내.
#include "TerrainScriptBrushSection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Mode/TerrainEditMode.h"
#include "../../Mode/TerrainEditNotice.h"
#include "../../ScriptBrush/TerrainScriptBrushEditing.h"
#include "../../ScriptBrush/TerrainScriptBrushList.h"
#include "../../ScriptBrush/TerrainScriptBrushText.h"
#include "../../TerrainEditorLog.h"
#include "TerrainScriptBrushCommands.h"
#include "TerrainScriptBrushListView.h"

#include <Base/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Controls/NoticeKind.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks {

namespace {

constexpr TextLiteral BrushSectionListName =
    Loc("TerrainEditor.ScriptBrush.List", "Script Brush List");
constexpr TextLiteral BrushSectionEmptyText =
    Loc("TerrainEditor.ScriptBrush.Empty",
        "This edit layer has no script brushes. Use the Script Brush tool to place one.");

constexpr float BrushSectionLineGap = 6.0f;

void ShowBrushSectionNotice(ui::NoticeBox& box,
                            const Optional<TerrainEditNotice>& notice) noexcept {
    box.SetVisibility(notice ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!notice) {
        return;
    }

    auto shown = box.SetKind(notice->kind);
    if (shown) {
        shown = box.SetMessage(notice->message);
    }

    if (!shown) {
        Log::Warning(LogTerrainEditor, "A script brush notice could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace

TerrainScriptBrushSection::TerrainScriptBrushSection(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

TerrainScriptBrushSection::~TerrainScriptBrushSection() = default;

Result<void> TerrainScriptBrushSection::Attach(TerrainEditMode& mode) noexcept {
    auto commands = SharedPtr<TerrainScriptBrushCommands>::TryMake(allocator_, allocator_);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    commands_->Attach(mode);
    mode_ = &mode;
    return Result<void>::Success();
}

void TerrainScriptBrushSection::Detach() noexcept {
    if (commands_) {
        commands_->Detach();
    }

    mode_ = nullptr;
}

Result<void> TerrainScriptBrushSection::AddRows(editor::InspectorLayoutBuilder& layout,
                                                StringView category) noexcept {
    commands_->SetRowUi(layout.RowUi());
    ReadBrushes();
    editor::InspectorCustomRow row;
    row.tag = "ScriptBrushList";
    row.name = Text(BrushSectionListName);
    row.makeWholeRow = editor::InspectorRowFactory::CreateLambda(
        [weak = WeakPtr<TerrainScriptBrushSection>(WeakFromThis())](
            Allocator& allocator) noexcept -> ElementResult {
            const SharedPtr<TerrainScriptBrushSection> self = weak.Lock();
            return self && self->mode_ != nullptr ? self->MakeList(allocator)
                                                  : ElementResult::Failure(ErrorCode::NotReady);
        });
    return layout.AddCustomRow(category, Move(row));
}

void TerrainScriptBrushSection::Refresh() noexcept {
    const SharedPtr<TerrainScriptBrushListView> list = list_.Lock();
    if (mode_ == nullptr || !list) {
        return;
    }

    ReadBrushes();
    list->Sync();
    SyncNotices();
}

void TerrainScriptBrushSection::ReadBrushes() noexcept {
    // 읽지 못한 까닭은 목록이 로그에 남긴다.
    (void)mode_->ScriptBrushList().Refresh();
}

TerrainScriptBrushSection::ElementResult
TerrainScriptBrushSection::MakeList(Allocator& allocator) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto list = SharedPtr<TerrainScriptBrushListView>::TryMake(allocator, allocator, commands_);
    if (!lines || !list) {
        return ElementResult::Failure(!lines ? lines.Error() : list.Error());
    }

    auto made = lines.Value()->SetSpacing(BrushSectionLineGap);
    if (made) {
        made = list.Value()->Initialize();
    }

    if (made) {
        made = lines.Value()->TryAddSlot(list.Value(), ui::Auto);
    }

    for (WeakPtr<ui::NoticeBox>& box : notices_) {
        if (!made) {
            break;
        }

        auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator, allocator, ui.shaper);
        made = notice ? notice.Value()->Initialize(
                            {.kind = ui::NoticeKind::Info, .message = {}, .fontSize = ui.fontSize})
                      : Result<void>::Failure(notice.Error());
        if (made) {
            box = notice.Value();
            made = lines.Value()->TryAddSlot(notice.Value(), ui::Auto);
        }
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    list_ = list.Value();
    list.Value()->Sync();
    SyncNotices();
    return ElementResult::Success(lines.Value());
}

void TerrainScriptBrushSection::SyncNotices() noexcept {
    using Notice = TerrainEditNotice;
    if (const SharedPtr<ui::NoticeBox> box = notices_[0].Lock()) {
        const TerrainScriptBrushList& brushes = mode_->ScriptBrushList();
        Optional<Notice> notice;
        // 고른 edit layer가 없으면 그 까닭은 edit layer 목록이 보인다.
        if (brushes.Layer() != Guid{} && !brushes.AcceptsBrushes()) {
            notice = Notice{.kind = ui::NoticeKind::Warning,
                            .message = TerrainScriptBrushLayerRefusedText(brushes.LayerKind())};
        } else if (brushes.Layer() != Guid{} && brushes.Entries().IsEmpty()) {
            notice = Notice{.kind = ui::NoticeKind::Info, .message = Text(BrushSectionEmptyText)};
        }

        ShowBrushSectionNotice(*box, notice);
    }

    if (const SharedPtr<ui::NoticeBox> box = notices_[1].Lock()) {
        ShowBrushSectionNotice(*box, mode_->ScriptBrushes().Notice());
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
