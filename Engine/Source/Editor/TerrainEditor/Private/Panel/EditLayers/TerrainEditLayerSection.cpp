// 지형 패널의 Edit Layers 묶음(Docs/Design/Terrain 8.11.3절): 수와 더하기 단추, 목록, 안내.
#include "TerrainEditLayerSection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerEditing.h"
#include "../../EditLayers/TerrainEditLayerList.h"
#include "../../Mode/TerrainEditBlock.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../Mode/TerrainEditNotice.h"
#include "../../Mode/TerrainEditText.h"
#include "../../TerrainEditorLog.h"
#include "../../Tools/TerrainToolKind.h"
#include "../Layers/TerrainLayerIconButton.h"
#include "TerrainEditLayerCommands.h"
#include "TerrainEditLayerListView.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NoticeKind.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral EditSectionName = Loc("TerrainEditor.EditLayers", "Layers");
constexpr TextLiteral EditSectionListName = Loc("TerrainEditor.EditLayers.List", "Edit Layer List");
constexpr TextLiteral EditSectionOneText = Loc("TerrainEditor.EditLayers.One", "1 Edit Layer");
constexpr TextLiteral EditSectionCountText =
    Loc("TerrainEditor.EditLayers.Count", "{Count} Edit Layers");

constexpr float EditSectionCellGap = 4.0f;
constexpr float EditSectionLineGap = 6.0f;

void EditSectionLog(const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogTerrainEditor, "A part of the edit layer list could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void ShowEditSectionNotice(ui::NoticeBox& box, bool isShown, ui::NoticeKind kind,
                           const Text& message) noexcept {
    box.SetVisibility(isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (isShown) {
        auto shown = box.SetKind(kind);
        if (shown) {
            shown = box.SetMessage(message);
        }

        EditSectionLog(shown);
    }
}

} // namespace

TerrainEditLayerSection::TerrainEditLayerSection(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

TerrainEditLayerSection::~TerrainEditLayerSection() = default;

Result<void> TerrainEditLayerSection::Attach(TerrainEditMode& mode) noexcept {
    auto commands = SharedPtr<TerrainEditLayerCommands>::TryMake(allocator_, allocator_);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    commands_->Attach(mode);
    mode_ = &mode;
    return Result<void>::Success();
}

void TerrainEditLayerSection::Detach() noexcept {
    if (commands_) {
        commands_->Detach();
    }

    mode_ = nullptr;
}

// --- 줄

editor::InspectorRowFactory TerrainEditLayerSection::MakeFactory(
    ElementResult (TerrainEditLayerSection::*make)(Allocator&) noexcept) noexcept {
    return editor::InspectorRowFactory::CreateLambda(
        [weak = WeakPtr<TerrainEditLayerSection>(WeakFromThis()),
         make](Allocator& allocator) noexcept -> ElementResult {
            const SharedPtr<TerrainEditLayerSection> self = weak.Lock();
            return self && self->mode_ != nullptr ? (self.Get()->*make)(allocator)
                                                  : ElementResult::Failure(ErrorCode::NotReady);
        });
}

Result<void> TerrainEditLayerSection::AddRows(editor::InspectorLayoutBuilder& layout,
                                              StringView category) noexcept {
    // 줄을 새로 지으면 끌던 알파 칸은 사라지고, 놓는 알림이 오지 않는다.
    commands_->EndAlpha();
    commands_->SetRowUi(layout.RowUi());
    ReadLayers();
    editor::InspectorCustomRow header;
    header.tag = "EditLayers";
    header.name = Text(EditSectionName);
    header.makeValue = MakeFactory(&TerrainEditLayerSection::MakeHeader);
    auto added = layout.AddCustomRow(category, Move(header));
    if (added) {
        editor::InspectorCustomRow list;
        list.tag = "EditLayerList";
        list.name = Text(EditSectionListName);
        list.makeWholeRow = MakeFactory(&TerrainEditLayerSection::MakeList);
        added = layout.AddCustomRow(category, Move(list));
    }

    return added;
}

void TerrainEditLayerSection::Refresh() noexcept {
    if (mode_ == nullptr) {
        return;
    }

    commands_->EndLostAlpha();
    const SharedPtr<TerrainEditLayerListView> list = list_.Lock();
    if (!list && !count_.Lock()) {
        return;
    }

    ReadLayers();
    SyncHeader();
    if (list) {
        list->Sync();
    }

    SyncNotices();
}

void TerrainEditLayerSection::ReadLayers() noexcept {
    if (auto read = mode_->EditLayerList().Refresh(mode_->LayerTargetType()); !read) {
        Log::Error(LogTerrainEditor, "The edit layers could not be listed: {Error}",
                   ErrorCodeName(read.Error()));
    }
}

// --- 헤더

TerrainEditLayerSection::ElementResult
TerrainEditLayerSection::MakeHeader(Allocator& allocator) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, Text(EditSectionOneText), ui.fontSize);
    auto add = MakeTerrainLayerIconButton(allocator, ui.shaper, ui::icons::PlusCircle, Text());
    if (!line || !label || !add) {
        return ElementResult::Failure(!line ? line.Error() : !label ? label.Error() : add.Error());
    }

    auto made = line.Value()->SetSpacing(EditSectionCellGap);
    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = line.Value()->TryAddSlot(add.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    add.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
        [commands = commands_, from = WeakPtr<ui::Element>(add.Value())]() noexcept {
            commands->AskCreate(from);
        }));
    count_ = label.Value();
    add_ = add.Value();
    addTip_ = {};
    SyncHeader();
    return ElementResult::Success(line.Value());
}

void TerrainEditLayerSection::SyncHeader() noexcept {
    if (const SharedPtr<ui::TextLabel> label = count_.Lock()) {
        const usize count = mode_->EditLayerList().Entries().Size();
        const editor::InspectorRowUi& ui = commands_->RowUi();
        EditSectionLog(ui::BindPlainLabel(
            *label, ui.shaper,
            count == 1 ? Text(EditSectionOneText)
                       : EditSectionCountText.Format({{"Count", static_cast<int64>(count)}}),
            ui.fontSize));
    }

    if (const SharedPtr<ui::Button> add = add_.Lock()) {
        EditSectionLog(
            commands_->SyncAction(*add, addTip_, TerrainEditLayerAction::Create, Guid{}));
    }
}

// --- 목록과 안내

TerrainEditLayerSection::ElementResult
TerrainEditLayerSection::MakeList(Allocator& allocator) noexcept {
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto list = SharedPtr<TerrainEditLayerListView>::TryMake(allocator, allocator, commands_);
    if (!lines || !list) {
        return ElementResult::Failure(!lines ? lines.Error() : list.Error());
    }

    auto made = lines.Value()->SetSpacing(EditSectionLineGap);
    if (made) {
        made = list.Value()->Initialize();
    }

    if (made) {
        made = lines.Value()->TryAddSlot(list.Value(), ui::Auto);
    }

    for (WeakPtr<ui::NoticeBox>* box : {&blockNotice_, &refusalNotice_}) {
        if (made) {
            auto notice = MakeNotice(allocator, *box);
            made = notice ? lines.Value()->TryAddSlot(notice.Value(), ui::Auto)
                          : Result<void>::Failure(notice.Error());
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

TerrainEditLayerSection::ElementResult
TerrainEditLayerSection::MakeNotice(Allocator& allocator, WeakPtr<ui::NoticeBox>& box) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator, allocator, ui.shaper);
    auto made = notice
                    ? notice.Value()->Initialize(
                          {.kind = ui::NoticeKind::Warning, .message = {}, .fontSize = ui.fontSize})
                    : Result<void>::Failure(notice.Error());
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    box = notice.Value();
    return ElementResult::Success(notice.Value());
}

void TerrainEditLayerSection::SyncNotices() noexcept {
    if (const SharedPtr<ui::NoticeBox> box = blockNotice_.Lock()) {
        TerrainEditBlock block =
            mode_->AffectsEditLayers() ? mode_->LayerBlock() : TerrainEditBlock::None;
        // brush를 받지 않는 종류라는 까닭은 brush 목록이 보인다.
        if (mode_->Tool() == TerrainToolKind::ScriptBrush &&
            mode_->ScriptBrushBlock() != TerrainEditBlock::LayerRefusesBrushes) {
            block = mode_->ScriptBrushBlock();
        }

        ShowEditSectionNotice(*box, block != TerrainEditBlock::None, ui::NoticeKind::Warning,
                              TerrainEditBlockText(block));
    }

    if (const SharedPtr<ui::NoticeBox> box = refusalNotice_.Lock()) {
        const Optional<TerrainEditNotice>& refusal = mode_->EditLayers().Notice();
        const Text none;
        ShowEditSectionNotice(*box, refusal.HasValue(),
                              refusal ? refusal->kind : ui::NoticeKind::Warning,
                              refusal ? refusal->message : none);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
