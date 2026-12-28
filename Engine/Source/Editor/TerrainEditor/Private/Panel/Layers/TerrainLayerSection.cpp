// 지형 패널의 Target Layers 묶음(Docs/Design/Terrain 8.10.5절): 폴더 줄, 헤더와 단추, 목록, 안내.
// 차례와 거르기의 칸은 TerrainLayerSectionOptions.cpp다.
#include "TerrainLayerSection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerList.h"
#include "../../Layers/TerrainPaintLayerEditing.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../Mode/TerrainEditNotice.h"
#include "../../TerrainEditorLog.h"
#include "../../Tools/TerrainToolMode.h"
#include "../../Tools/TerrainToolTable.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerIconButton.h"
#include "TerrainLayerListView.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral SectionLayersText = Loc("TerrainEditor.Layers", "Layers");
constexpr TextLiteral SectionOneLayerText = Loc("TerrainEditor.Layers.One", "1 Target Layer");
constexpr TextLiteral SectionLayerCountText =
    Loc("TerrainEditor.Layers.Count", "{Count} Target Layers");
constexpr TextLiteral SectionListName = Loc("TerrainEditor.Layers.List", "Target Layer List");
constexpr TextLiteral SectionFolderHint =
    Loc("TerrainEditor.Layers.Folder.Hint", "(Specify a default path)");
constexpr TextLiteral SectionFolderTip =
    Loc("TerrainEditor.Layers.Folder.Browse", "Choose the folder of the layer info assets.");
constexpr TextLiteral SectionFolderTitle =
    Loc("TerrainEditor.Layers.Folder.Title", "Set Target Layer Asset File Path");
constexpr TextLiteral SectionCreateTip = Loc("TerrainEditor.Layers.Create", "Create Layer");
constexpr TextLiteral SectionMaterialsTip =
    Loc("TerrainEditor.Layers.FromMaterials", "Create Layers From Assigned Materials");
constexpr TextLiteral SectionAutoFillTip =
    Loc("TerrainEditor.Layers.AutoFill", "Auto-Fill Target Layer Assets");
constexpr TextLiteral SectionEmptyText =
    Loc("TerrainEditor.Layers.Notice.Empty",
        "There are currently no target layers assigned to this terrain. Use the buttons above to "
        "add new ones or populate them from the material(s) currently assigned to the terrain.");
constexpr TextLiteral SectionMissingText =
    Loc("TerrainEditor.Layers.Notice.Missing",
        "There are target layers with no layer info asset assigned. Create a new asset, select an "
        "existing one, or use the Auto-Fill button above to quickly set assets for all layers.");
constexpr TextLiteral SectionFilteredText =
    Loc("TerrainEditor.Layers.Notice.Filtered",
        "All target layers assigned to this terrain are currently filtered. Use the buttons and/or "
        "the filter above to un-hide them.");

constexpr float SectionCellGap = 4.0f;
constexpr float SectionLineGap = 6.0f;
constexpr ui::StackSlot SectionCentered{.alignment = ui::StackAlignment::Center};
constexpr ui::StackSlot SectionFill{.rule = ui::StackSizeRule::Fill,
                                    .alignment = ui::StackAlignment::Center};

void SectionLog(const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogTerrainEditor,
                     "A part of the terrain layer list could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace

TerrainLayerSection::TerrainLayerSection(Allocator& allocator) noexcept : allocator_(allocator) {
}

TerrainLayerSection::~TerrainLayerSection() = default;

Result<void> TerrainLayerSection::Attach(TerrainEditMode& mode) noexcept {
    auto commands = SharedPtr<TerrainLayerCommands>::TryMake(allocator_);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    commands_->Attach(mode);
    mode_ = &mode;
    return Result<void>::Success();
}

void TerrainLayerSection::Detach() noexcept {
    if (commands_) {
        commands_->Detach();
    }

    mode_ = nullptr;
}

Optional<TerrainLayerTarget> TerrainLayerSection::TargetOf(TerrainToolKind tool) noexcept {
    if (TerrainPaintToolOf(tool)) {
        return TerrainLayerTarget::Weight;
    }

    if (tool == TerrainToolKind::Visibility) {
        return TerrainLayerTarget::Visibility;
    }

    return TerrainToolModeOf(tool) == TerrainToolMode::Sculpt && !IsTerrainMaskTool(tool)
               ? Optional<TerrainLayerTarget>(TerrainLayerTarget::Height)
               : Optional<TerrainLayerTarget>();
}

// --- 줄

editor::InspectorRowFactory TerrainLayerSection::MakeFactory(
    ElementResult (TerrainLayerSection::*make)(Allocator&) noexcept) noexcept {
    return editor::InspectorRowFactory::CreateLambda(
        [weak = WeakPtr<TerrainLayerSection>(WeakFromThis()),
         make](Allocator& allocator) noexcept -> ElementResult {
            const SharedPtr<TerrainLayerSection> self = weak.Lock();
            return self && self->mode_ != nullptr ? (self.Get()->*make)(allocator)
                                                  : ElementResult::Failure(ErrorCode::NotReady);
        });
}

Result<void> TerrainLayerSection::AddFolderRow(editor::InspectorLayoutBuilder& layout,
                                               StringView category) noexcept {
    commands_->SetRowUi(layout.RowUi());
    // 이름 앞의 체크 상자와 되돌리기는 필드의 것이다.
    editor::InspectorCustomRow row;
    row.tag = "layerInfoFolder";
    row.field = "layerInfoFolder";
    row.makeValue = MakeFactory(&TerrainLayerSection::MakeFolderCell);
    return layout.AddCustomRow(category, Move(row));
}

Result<void> TerrainLayerSection::AddListRows(editor::InspectorLayoutBuilder& layout,
                                              StringView category,
                                              TerrainLayerTarget target) noexcept {
    commands_->SetRowUi(layout.RowUi());
    target_ = target;
    ReadLayers();
    editor::InspectorCustomRow header;
    header.tag = "Layers";
    header.name = Text(SectionLayersText);
    header.makeWholeRow = MakeFactory(&TerrainLayerSection::MakeHeader);
    auto added = layout.AddCustomRow(category, Move(header));
    if (added) {
        editor::InspectorCustomRow list;
        list.tag = "LayerList";
        list.name = Text(SectionListName);
        list.makeWholeRow = MakeFactory(&TerrainLayerSection::MakeList);
        added = layout.AddCustomRow(category, Move(list));
    }

    return added;
}

void TerrainLayerSection::Refresh() noexcept {
    if (mode_ == nullptr) {
        return;
    }

    ReadLayers();
    SyncFolder();
    SyncHeader();
    SyncOptions();
    if (const SharedPtr<TerrainLayerListView> list = list_.Lock()) {
        list->Sync();
    }

    SyncNotices();
}

void TerrainLayerSection::ReadLayers() noexcept {
    if (target_ != TerrainLayerTarget::Weight || !TerrainPaintToolOf(mode_->Tool())) {
        return;
    }

    if (auto read = mode_->LayerList().Refresh(ShowsUnused()); !read) {
        Log::Error(LogTerrainEditor, "The terrain layers could not be listed: {Error}",
                   ErrorCodeName(read.Error()));
    }
}

bool TerrainLayerSection::HasLayers() const noexcept {
    return mode_ != nullptr && !mode_->LayerList().Entries().IsEmpty();
}

// --- 폴더

TerrainLayerSection::ElementResult
TerrainLayerSection::MakeFolderCell(Allocator& allocator) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, ui.shaper, ui.platform,
                                                       false);
    auto browse = MakeTerrainLayerIconButton(allocator, ui.shaper,
                                             ui::VectorImageKey::FromPath("Common/FolderOpen"),
                                             Text(SectionFolderTip));
    if (!line || !box || !browse) {
        return ElementResult::Failure(!line ? line.Error() : !box ? box.Error() : browse.Error());
    }

    shownFolder_.Clear();
    auto made = box.Value()->Initialize(StringView(), ui.fontSize);
    if (made) {
        made = box.Value()->Editor().SetHintText(Text(SectionFolderHint));
    }

    if (made) {
        made = line.Value()->SetSpacing(SectionCellGap);
    }

    if (made) {
        made = line.Value()->TryAddSlot(box.Value(), SectionFill);
    }

    if (made) {
        made = line.Value()->TryAddSlot(browse.Value(), SectionCentered);
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    // 경로는 창에서만 고른다(UE).
    box.Value()->Editor().SetReadOnly(true);
    const WeakPtr<TerrainLayerSection> weak = WeakFromThis();
    browse.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([weak, from = browse.Value().Get()]() noexcept {
            if (const SharedPtr<TerrainLayerSection> self = weak.Lock()) {
                self->PressFolder(*from);
            }
        }));
    folder_ = box.Value();
    SyncFolder();
    return ElementResult::Success(line.Value());
}

void TerrainLayerSection::SyncFolder() noexcept {
    const SharedPtr<ui::EditableTextBox> box = folder_.Lock();
    if (!box) {
        return;
    }

    // 정한 폴더를 쓰지 않으면 레벨 옆의 폴더다. 저장한 적 없는 레벨이면 빈칸이다.
    String folder(TerrainAllocator());
    if (!mode_->PaintLayers().ReadFolder(folder)) {
        folder.Clear();
    }

    if (folder.View() == shownFolder_.View()) {
        return;
    }

    auto shown = box->Editor().SetText(folder.View());
    if (shown) {
        shown = folder.IsEmpty() ? box->SetToolTipFactory({})
                                 : ui::SetTextToolTip(*box, allocator_, commands_->RowUi().shaper,
                                                      Text::FromValue(folder.View()));
    }

    SectionLog(shown);
    shownFolder_ = Move(folder);
}

void TerrainLayerSection::PressFolder(const ui::Element& from) noexcept {
    if (mode_ == nullptr) {
        return;
    }

    const WeakPtr<TerrainLayerSection> weak = WeakFromThis();
    const editor::ShellPathDialogArgs args{.title = Text(SectionFolderTitle),
                                           .mode = editor::PathPickerMode::Folder,
                                           .defaultFolder = shownFolder_.View()};
    editor::ShellAssetBrowsing* browsing = commands_->RowUi().assets.browsing;
    auto opened =
        browsing != nullptr
            ? browsing->OpenPathDialog(
                  from, args,
                  editor::PathDialogCallback::CreateLambda([weak](StringView path) noexcept {
                      const SharedPtr<TerrainLayerSection> self = weak.Lock();
                      if (self && self->mode_ != nullptr) {
                          // 실패는 문서가 로그로 남긴다.
                          (void)self->mode_->Settings().SetLayerInfoFolder(true, path);
                      }
                  }))
            : Result<void>::Failure(ErrorCode::NotReady);
    if (!opened) {
        Log::Error(LogTerrainEditor,
                   "The dialog for the terrain layer info folder could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
    }
}

// --- 헤더

TerrainLayerSection::ElementResult TerrainLayerSection::MakeHeader(Allocator& allocator) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, Text(SectionLayersText), ui.fontSize);
    if (!line || !label) {
        return ElementResult::Failure(!line ? line.Error() : label.Error());
    }

    auto made = line.Value()->SetSpacing(SectionCellGap);
    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), SectionFill);
    }

    if (made && target_ == TerrainLayerTarget::Weight) {
        made = AddHeaderButtons(allocator, *line.Value());
        header_ = label.Value();
        SyncHeader();
    }

    return made ? ElementResult::Success(line.Value()) : ElementResult::Failure(made.Error());
}

Result<void> TerrainLayerSection::AddHeaderButtons(Allocator& allocator,
                                                   ui::HorizontalStack& line) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = commands_->RowUi().shaper;
    auto create = MakeTerrainLayerIconButton(allocator, shaper, ui::icons::PlusCircle,
                                             Text(SectionCreateTip));
    auto materials = MakeTerrainLayerIconButton(
        allocator, shaper, ui::VectorImageKey::FromPath("Terrain/LayersFromMaterial"),
        Text(SectionMaterialsTip));
    auto fill = MakeTerrainLayerIconButton(allocator, shaper,
                                           ui::VectorImageKey::FromPath("Terrain/LayersAutoFill"),
                                           Text(SectionAutoFillTip));
    if (!create || !materials || !fill) {
        return Result<void>::Failure(!create      ? create.Error()
                                     : !materials ? materials.Error()
                                                  : fill.Error());
    }

    create.Value()->SetOnClicked(
        Delegate<void()>::CreateWeak(commands_, &TerrainLayerCommands::AddLayer));
    materials.Value()->SetOnClicked(
        Delegate<void()>::CreateWeak(SharedFromThis(), &TerrainLayerSection::PressMaterials));
    fill.Value()->SetOnClicked(Delegate<void()>::CreateLambda(
        [commands = commands_, from = fill.Value().Get()]() noexcept {
            commands->AskAutoFill(*from);
        }));

    const WeakPtr<TerrainLayerSection> weak = WeakFromThis();
    auto made = materials.Value()->BindEnabled(Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<TerrainLayerSection> self = weak.Lock();
        return self && self->mode_ != nullptr && self->mode_->LayerList().HasUnlisted();
    }));
    if (made) {
        made = fill.Value()->BindEnabled(Delegate<bool()>::CreateLambda([weak]() noexcept {
            const SharedPtr<TerrainLayerSection> self = weak.Lock();
            return self && self->HasLayers();
        }));
    }

    const SharedPtr<ui::Button> buttons[] = {create.Value(), materials.Value(), fill.Value()};
    for (const SharedPtr<ui::Button>& button : buttons) {
        if (made) {
            made = line.TryAddSlot(button, SectionCentered);
        }
    }

    return made;
}

void TerrainLayerSection::PressMaterials() noexcept {
    if (mode_ != nullptr) {
        (void)mode_->PaintLayers().AddFromMaterials();
    }
}

void TerrainLayerSection::SyncHeader() noexcept {
    const SharedPtr<ui::TextLabel> label = header_.Lock();
    if (!label) {
        return;
    }

    const usize count = mode_->LayerList().Entries().Size();
    const editor::InspectorRowUi& ui = commands_->RowUi();
    SectionLog(ui::BindPlainLabel(
        *label, ui.shaper,
        count == 1 ? Text(SectionOneLayerText)
                   : SectionLayerCountText.Format({{"Count", static_cast<int64>(count)}}),
        ui.fontSize));
}

// --- 목록과 안내

TerrainLayerSection::ElementResult TerrainLayerSection::MakeList(Allocator& allocator) noexcept {
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto list = SharedPtr<TerrainLayerListView>::TryMake(allocator, allocator, commands_, target_);
    if (!lines || !list) {
        return ElementResult::Failure(!lines ? lines.Error() : list.Error());
    }

    const bool isWeight = target_ == TerrainLayerTarget::Weight;
    auto made = lines.Value()->SetSpacing(SectionLineGap);
    if (made && isWeight) {
        auto options = MakeOptions(allocator);
        made = options ? lines.Value()->TryAddSlot(options.Value(), ui::Auto)
                       : Result<void>::Failure(options.Error());
    }

    if (made) {
        made = list.Value()->Initialize();
    }

    if (made) {
        made = lines.Value()->TryAddSlot(list.Value(), ui::Auto);
    }

    if (made) {
        list_ = list.Value();
        list.Value()->Sync();
    }

    struct NoticeLine {
        ui::NoticeKind kind;
        Text message;
        WeakPtr<ui::NoticeBox>* box;
        bool isWeightOnly;
    };

    NoticeLine notices[] = {
        {ui::NoticeKind::Info, Text(SectionEmptyText), &emptyNotice_, true},
        {ui::NoticeKind::Warning, Text(SectionMissingText), &missingNotice_, true},
        {ui::NoticeKind::Info, Text(SectionFilteredText), &filteredNotice_, true},
        {ui::NoticeKind::Warning, Text(), &refusalNotice_, false}};
    for (NoticeLine& notice : notices) {
        if (!made || (notice.isWeightOnly && !isWeight)) {
            continue;
        }

        auto box = MakeNotice(allocator, notice.kind, Move(notice.message), *notice.box);
        made = box ? lines.Value()->TryAddSlot(box.Value(), ui::Auto)
                   : Result<void>::Failure(box.Error());
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    SyncNotices();
    return ElementResult::Success(lines.Value());
}

TerrainLayerSection::ElementResult
TerrainLayerSection::MakeNotice(Allocator& allocator, ui::NoticeKind kind, Text&& message,
                                WeakPtr<ui::NoticeBox>& box) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto notice = SharedPtr<ui::NoticeBox>::TryMake(allocator, allocator, ui.shaper);
    auto made = notice ? notice.Value()->Initialize(
                             {.kind = kind, .message = Move(message), .fontSize = ui.fontSize})
                       : Result<void>::Failure(notice.Error());
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    box = notice.Value();
    return ElementResult::Success(notice.Value());
}

void TerrainLayerSection::SyncNotices() noexcept {
    const auto show = [](const WeakPtr<ui::NoticeBox>& box, bool isShown) noexcept {
        if (const SharedPtr<ui::NoticeBox> notice = box.Lock()) {
            notice->SetVisibility(isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
        }
    };

    const TerrainLayerList& layers = mode_->LayerList();
    show(emptyNotice_, !HasLayers());
    show(missingNotice_, HasLayers() && layers.HasMissingInfo());
    show(filteredNotice_, HasLayers() && layers.ShownCount() == 0);

    const Optional<TerrainEditNotice>& refusal = mode_->PaintLayers().Notice();
    show(refusalNotice_, refusal.HasValue());
    const SharedPtr<ui::NoticeBox> box = refusalNotice_.Lock();
    if (box && refusal) {
        auto shown = box->SetKind(refusal->kind);
        if (shown) {
            shown = box->SetMessage(refusal->message);
        }

        SectionLog(shown);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
