// Import/Export 도구에서 칠 layer마다의 줄(Docs/Design/Terrain 8.10.6절 TN8e2).
#include "TerrainLayerFileRows.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerEntry.h"
#include "../../Layers/TerrainLayerList.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../Mode/TerrainEditText.h"
#include "../../TerrainEditorLog.h"
#include "../TerrainPathCell.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerText.h"
#include "TerrainLayerThumbnail.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <TerrainEditor/Tools/TerrainLayerFileSettings.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr float FileRowGap = 4;
constexpr ui::StackSlot FileRowSlot{.alignment = ui::StackAlignment::Center};

constexpr TextLiteral FileRowsHeading = Loc("TerrainEditor.Layers.Files", "Layers");
constexpr TextLiteral FileRowSelectTip =
    Loc("TerrainEditor.Layers.Files.Select", "Import or export this layer.");
constexpr TextLiteral FileRowBrowseTip =
    Loc("TerrainEditor.Layers.Files.Browse", "Choose the file of this layer.");

Text FileRowName(const TerrainFileLayer& layer) noexcept {
    return layer.IsVisibility() ? TerrainVisibilityLayerText() : Text::FromValue(layer.text.View());
}

void LogFileRow(const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogTerrainEditor, "A layer file could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace

TerrainLayerFileRows::TerrainLayerFileRows(Allocator& allocator) noexcept : allocator_(allocator) {
}

TerrainLayerFileRows::~TerrainLayerFileRows() = default;

void TerrainLayerFileRows::Attach(TerrainEditMode& mode,
                                  const SharedPtr<TerrainLayerCommands>& commands) noexcept {
    mode_ = &mode;
    commands_ = commands;
}

void TerrainLayerFileRows::Detach() noexcept {
    mode_ = nullptr;
    commands_.Reset();
    rows_.Clear();
}

// --- 줄

Result<void> TerrainLayerFileRows::AddRows(editor::InspectorLayoutBuilder& layout,
                                           StringView category) noexcept {
    rows_.Clear();
    commands_->SetRowUi(layout.RowUi());
    Array<TerrainFileLayer> layers(allocator_);
    auto added = mode_->CollectFileLayers(layers);
    if (added) {
        added = rows_.TryReserve(layers.Size());
    }

    if (!added) {
        return added;
    }

    ReadLayers();
    editor::InspectorCustomRow heading;
    heading.tag = "LayerFiles";
    heading.name = Text(FileRowsHeading);
    heading.makeWholeRow =
        editor::InspectorRowFactory::CreateLambda([ui = commands_](Allocator& allocator) noexcept {
            auto label = ui::MakePlainLabel(allocator, ui->RowUi().shaper, Text(FileRowsHeading),
                                            ui->RowUi().fontSize);
            return label ? ElementResult::Success(label.Value())
                         : ElementResult::Failure(label.Error());
        });
    added = layout.AddCustomRow(category, Move(heading));
    for (usize index = 0; added && index < layers.Size(); ++index) {
        Row row;
        row.layer = Move(layers[index]);
        added = AddRow(layout, category, row, index);
        (void)rows_.TryPushBack(Move(row)); // 자리를 확보했다
    }

    return added;
}

Result<void> TerrainLayerFileRows::AddRow(editor::InspectorLayoutBuilder& layout,
                                          StringView category, const Row& row,
                                          usize index) noexcept {
    // 칠 layer의 이름에는 tag에 쓸 수 없는 글자가 있을 수 있다.
    constexpr usize TagBytes = 32;
    StringBuilder<TagBytes> tag(allocator_);
    if (auto made = tag.TryAppendFormat("LayerFile{}", index); !made) {
        return Result<void>::Failure(made.Error());
    }

    const WeakPtr<TerrainLayerFileRows> weak = WeakFromThis();
    const Name layer = row.layer.name;
    editor::InspectorCustomRow custom;
    custom.tag = tag.View();
    custom.name = FileRowName(row.layer);
    custom.makeName = MakeFactory<&TerrainLayerFileRows::MakeName>(layer);
    custom.makeValue = MakeFactory<&TerrainLayerFileRows::MakeFile>(layer);
    custom.reset = Delegate<void()>::CreateLambda([weak, layer]() noexcept {
        const SharedPtr<TerrainLayerFileRows> self = weak.Lock();
        if (const Row* now = self && self->mode_ != nullptr ? self->Find(layer) : nullptr) {
            self->mode_->ResetLayerFile(now->layer.text.View());
        }
    });
    custom.resetVisible = Delegate<bool()>::CreateLambda([weak, layer]() noexcept {
        const SharedPtr<TerrainLayerFileRows> self = weak.Lock();
        const Row* now = self && self->mode_ != nullptr ? self->Find(layer) : nullptr;
        return now != nullptr && self->mode_->HasLayerFile(now->layer.text.View());
    });
    return layout.AddCustomRow(category, Move(custom));
}

TerrainLayerFileRows::Row* TerrainLayerFileRows::Find(Name layer) noexcept {
    for (Row& row : rows_) {
        if (row.layer.name == layer) {
            return &row;
        }
    }

    return nullptr;
}

template <TerrainLayerFileRows::MakeCall Make>
editor::InspectorRowFactory TerrainLayerFileRows::MakeFactory(Name layer) noexcept {
    return editor::InspectorRowFactory::CreateLambda(
        [weak = WeakPtr<TerrainLayerFileRows>(WeakFromThis()),
         layer](Allocator& allocator) noexcept -> ElementResult {
            const SharedPtr<TerrainLayerFileRows> self = weak.Lock();
            Row* row = self && self->mode_ != nullptr ? self->Find(layer) : nullptr;
            return row != nullptr ? (self.Get()->*Make)(allocator, *row)
                                  : ElementResult::Failure(ErrorCode::NotReady);
        });
}

TerrainLayerFileRows::ElementResult TerrainLayerFileRows::MakeName(Allocator& allocator,
                                                                   Row& row) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    const bool isVisibility = row.layer.IsVisibility();
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto thumbnail = SharedPtr<TerrainLayerThumbnail>::TryMake(
        allocator, allocator, commands_,
        isVisibility ? TerrainLayerTarget::Visibility : TerrainLayerTarget::Weight,
        isVisibility ? Name{} : row.layer.name);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, FileRowName(row.layer), ui.fontSize);
    if (!line || !check || !thumbnail || !label) {
        return ElementResult::Failure(!line        ? line.Error()
                                      : !check     ? check.Error()
                                      : !thumbnail ? thumbnail.Error()
                                                   : label.Error());
    }

    // 꺼진 체크 상자에도 까닭이 보인다.
    auto made = ui::SetTextToolTip(*check.Value(), allocator, ui.shaper,
                                   row.layer.layerInfo.IsNull() ? TerrainLayerFileNoInfoText()
                                                                : Text(FileRowSelectTip));
    if (made) {
        made = line.Value()->SetSpacing(FileRowGap);
    }

    if (made) {
        made = line.Value()->TryAddSlot(check.Value(), FileRowSlot);
    }

    if (made) {
        made = line.Value()->TryAddSlot(thumbnail.Value(), FileRowSlot);
    }

    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), FileRowSlot);
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakPtr<TerrainLayerFileRows>(WeakFromThis()),
         layer = row.layer.name](ui::CheckState state) noexcept {
            const SharedPtr<TerrainLayerFileRows> self = weak.Lock();
            if (const Row* now = self && self->mode_ != nullptr ? self->Find(layer) : nullptr) {
                self->mode_->SetLayerFileSelected(now->layer.text.View(),
                                                  state == ui::CheckState::Checked);
            }
        }));
    row.check = check.Value();
    row.thumbnail = thumbnail.Value();
    Sync(row);
    return ElementResult::Success(line.Value());
}

TerrainLayerFileRows::ElementResult TerrainLayerFileRows::MakeFile(Allocator& allocator,
                                                                   Row& row) noexcept {
    const WeakPtr<TerrainLayerFileRows> weak = WeakFromThis();
    const Name layer = row.layer.name;
    row.shown.Clear();
    auto cell =
        MakeTerrainPathCell(allocator, commands_->RowUi(),
                            {.path = {},
                             .browseTip = Text(FileRowBrowseTip),
                             .onBrowse = Delegate<void()>::CreateLambda([weak, layer]() noexcept {
                                 if (const SharedPtr<TerrainLayerFileRows> self = weak.Lock()) {
                                     self->PressBrowse(layer);
                                 }
                             }),
                             .showsError = true});
    if (!cell) {
        return ElementResult::Failure(cell.Error());
    }

    cell.Value().box->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [weak, layer](StringView text, ui::TextCommitReason reason) noexcept {
                const SharedPtr<TerrainLayerFileRows> self = weak.Lock();
                if (self && reason != ui::TextCommitReason::Cleared) {
                    self->Commit(layer, text, reason == ui::TextCommitReason::Enter);
                }
            }));
    row.box = cell.Value().box;
    row.browse = cell.Value().browse;
    Sync(row);
    return ElementResult::Success(cell.Value().line);
}

// --- 값

bool TerrainLayerFileRows::IsStale() const noexcept {
    Array<TerrainFileLayer> layers(allocator_);
    if (mode_ == nullptr || !mode_->CollectFileLayers(layers)) {
        return false;
    }

    if (layers.Size() != rows_.Size()) {
        return true;
    }

    for (usize index = 0; index < layers.Size(); ++index) {
        // layer info가 있는지에 따라 체크 상자의 툴팁이 다르다.
        const TerrainFileLayer& shown = rows_[index].layer;
        if (!(layers[index].name == shown.name) || !(layers[index].layerInfo == shown.layerInfo)) {
            return true;
        }
    }

    return false;
}

void TerrainLayerFileRows::ReadLayers() noexcept {
    if (auto read = mode_->LayerList().Refresh(true); !read) {
        Log::Error(LogTerrainEditor, "The terrain layers could not be listed: {Error}",
                   ErrorCodeName(read.Error()));
    }
}

void TerrainLayerFileRows::Refresh() noexcept {
    if (mode_ == nullptr) {
        return;
    }

    ReadLayers();
    for (Row& row : rows_) {
        Sync(row);
    }
}

void TerrainLayerFileRows::Sync(Row& row) noexcept {
    if (const SharedPtr<TerrainLayerThumbnail> thumbnail = row.thumbnail.Lock()) {
        if (const TerrainLayerEntry* entry = mode_->LayerList().Find(row.layer.name)) {
            LogFileRow(thumbnail->Sync(*entry));
        }
    }

    auto borrow = mode_->Settings().Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain panel could not read the tool settings: {Error}",
                   ErrorCodeName(settings.Error()));
        return;
    }

    const TerrainLayerFileSettings* file = settings.Value()->FindLayerFile(row.layer.text.View());
    const bool hasInfo = !row.layer.layerInfo.IsNull();
    const bool isSelected = hasInfo && file != nullptr && file->isSelected;
    if (const SharedPtr<ui::CheckBox> check = row.check.Lock()) {
        LogFileRow(
            check->SetState(isSelected ? ui::CheckState::Checked : ui::CheckState::Unchecked));
        check->SetEnabled(hasInfo);
    }

    if (const SharedPtr<ui::EditableTextBox> box = row.box.Lock()) {
        const StringView path = file == nullptr        ? StringView()
                                : mode_->IsExporting() ? file->exportFile.View()
                                                       : file->importFile.View();
        LogFileRow(ShowTerrainPath(allocator_, commands_->RowUi().shaper, path, row.shown, *box));
        LogFileRow(box->SetError(isSelected ? mode_->LayerFileError(row.layer.name) : Text()));
        box->SetEnabled(isSelected);
    }

    if (const SharedPtr<ui::Button> browse = row.browse.Lock()) {
        browse->SetEnabled(isSelected);
    }
}

void TerrainLayerFileRows::Commit(Name layer, StringView path, bool isForced) noexcept {
    const Row* row = mode_ != nullptr ? Find(layer) : nullptr;
    // 초점만 잃었으면 같은 파일을 다시 열지 않는다.
    if (row != nullptr && (isForced || !(path == row->shown.View()))) {
        mode_->ChooseLayerFile(row->layer.text.View(), path);
    }
}

void TerrainLayerFileRows::PressBrowse(Name layer) noexcept {
    const Row* row = mode_ != nullptr ? Find(layer) : nullptr;
    if (row == nullptr) {
        return;
    }

    if (auto kept = browsed_.TryAssign(row->layer.text.View()); !kept) {
        LogFileRow(kept);
        return;
    }

    browse_.ExecuteIfBound(browsed_.View());
}

void TerrainLayerFileRows::Choose(StringView path) noexcept {
    if (mode_ != nullptr && !browsed_.IsEmpty()) {
        mode_->ChooseLayerFile(browsed_.View(), path);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
