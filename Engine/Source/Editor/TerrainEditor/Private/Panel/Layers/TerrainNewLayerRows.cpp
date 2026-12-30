// New 도구에서 칠 layer마다의 줄(Docs/Design/Terrain 8.10.6절 TN8e3).
#include "TerrainNewLayerRows.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainAutoFillOptions.h"
#include "../../Layers/TerrainLayerEntry.h"
#include "../../Layers/TerrainNewLayerEditing.h"
#include "../../Layers/TerrainPaintLayerEditing.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../Mode/TerrainEditPrompter.h"
#include "../../TerrainEditorLog.h"
#include "../TerrainPathCell.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerIconButton.h"
#include "TerrainLayerThumbnail.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr float NewRowGap = 4;
constexpr ui::StackSlot NewRowCentered{.alignment = ui::StackAlignment::Center};
constexpr ui::StackSlot NewRowFill{.rule = ui::StackSizeRule::Fill,
                                   .alignment = ui::StackAlignment::Center};

constexpr TextLiteral NewRowsHeading = Loc("TerrainEditor.New.Layers", "Layers");
constexpr TextLiteral NewRowsAutoFillTip =
    Loc("TerrainEditor.New.Layers.AutoFill",
        "Find and assign the layer info assets of the layers of the material.");
constexpr TextLiteral NewRowsHint =
    Loc("TerrainEditor.New.Layers.Hint",
        "Hint: Assign a material to see the terrain layers it handles. Use Auto-Fill button to "
        "populate layer assets.");
constexpr TextLiteral NewRowCreateTip =
    Loc("TerrainEditor.New.Layers.CreateInfo", "Create Layer Info");
constexpr TextLiteral NewRowBrowseTip =
    Loc("TerrainEditor.New.Layers.Browse", "Choose the weight file of this layer.");

// 안내가 줄을 넘는 너비다.
constexpr float NewRowsHintWidth = 320;

void LogNewRow(const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogTerrainEditor, "A layer of the new terrain could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace

TerrainNewLayerRows::TerrainNewLayerRows(Allocator& allocator) noexcept : allocator_(allocator) {
}

TerrainNewLayerRows::~TerrainNewLayerRows() = default;

void TerrainNewLayerRows::Attach(TerrainEditMode& mode,
                                 const SharedPtr<TerrainLayerCommands>& commands) noexcept {
    mode_ = &mode;
    commands_ = commands;
}

void TerrainNewLayerRows::Detach() noexcept {
    mode_ = nullptr;
    rows_.Clear();
}

// --- 줄

bool TerrainNewLayerRows::Collect(Array<TerrainNewLayer>& out) const noexcept {
    auto read = mode_->NewLayers().Collect(out);
    if (!read) {
        Log::Error(LogTerrainEditor, "The layers of the new terrain could not be listed: {Error}",
                   ErrorCodeName(read.Error()));
    }

    return read.IsOk();
}

Result<void> TerrainNewLayerRows::AddRows(editor::InspectorLayoutBuilder& layout,
                                          StringView category) noexcept {
    rows_.Clear();
    commands_->SetRowUi(layout.RowUi());
    // 읽지 못하면 머티리얼이 없을 때와 같다.
    Array<TerrainNewLayer> layers(allocator_);
    (void)Collect(layers);
    auto added = rows_.TryReserve(layers.Size());
    if (added) {
        added = AddHeader(layout, category);
    }

    if (added && layers.IsEmpty()) {
        added = AddHint(layout, category);
    }

    for (usize index = 0; added && index < layers.Size(); ++index) {
        Row row;
        row.layer = Move(layers[index]);
        added = AddRow(layout, category, row, index);
        (void)rows_.TryPushBack(Move(row)); // 자리를 확보했다
    }

    return added;
}

Result<void> TerrainNewLayerRows::AddHeader(editor::InspectorLayoutBuilder& layout,
                                            StringView category) noexcept {
    editor::InspectorCustomRow heading;
    heading.tag = "NewLayers";
    heading.name = Text(NewRowsHeading);
    heading.makeWholeRow = editor::InspectorRowFactory::CreateLambda(
        [weak = WeakPtr<TerrainNewLayerRows>(WeakFromThis())](
            Allocator& allocator) noexcept -> ElementResult {
            const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
            return self && self->mode_ != nullptr ? self->MakeHeader(allocator)
                                                  : ElementResult::Failure(ErrorCode::NotReady);
        });
    return layout.AddCustomRow(category, Move(heading));
}

Result<void> TerrainNewLayerRows::AddHint(editor::InspectorLayoutBuilder& layout,
                                          StringView category) noexcept {
    editor::InspectorCustomRow hint;
    hint.tag = "NewLayersHint";
    hint.name = Text(NewRowsHeading);
    hint.makeWholeRow =
        editor::InspectorRowFactory::CreateLambda([ui = commands_](Allocator& allocator) noexcept {
            auto label = ui::MakePlainLabel(allocator, ui->RowUi().shaper, Text(NewRowsHint),
                                            ui->RowUi().fontSize);
            auto wrapped =
                label ? label.Value()->SetWrapping(NewRowsHintWidth, text::TextAlignment::Left)
                      : Result<void>::Failure(label.Error());
            return wrapped ? ElementResult::Success(label.Value())
                           : ElementResult::Failure(wrapped.Error());
        });
    return layout.AddCustomRow(category, Move(hint));
}

Result<void> TerrainNewLayerRows::AddRow(editor::InspectorLayoutBuilder& layout,
                                         StringView category, const Row& row,
                                         usize index) noexcept {
    // 칠 layer의 이름에는 tag에 쓸 수 없는 글자가 있을 수 있다.
    constexpr usize TagBytes = 32;
    StringBuilder<TagBytes> tag(allocator_);
    if (auto made = tag.TryAppendFormat("NewLayer{}", index); !made) {
        return Result<void>::Failure(made.Error());
    }

    const WeakPtr<TerrainNewLayerRows> weak = WeakFromThis();
    const Name layer = row.layer.name;
    editor::InspectorCustomRow custom;
    custom.tag = tag.View();
    custom.name = Text::FromValue(row.layer.text.View());
    custom.makeName = MakeFactory<&TerrainNewLayerRows::MakeName>(layer);
    custom.makeValue = MakeFactory<&TerrainNewLayerRows::MakeValue>(layer);
    custom.reset = Delegate<void()>::CreateLambda([weak, layer]() noexcept {
        const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
        if (const Row* now = self ? self->Find(layer) : nullptr) {
            (void)self->mode_->NewLayers().Reset(now->layer.text.View());
        }
    });
    custom.resetVisible = Delegate<bool()>::CreateLambda([weak, layer]() noexcept {
        const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
        const Row* now = self ? self->Find(layer) : nullptr;
        return now != nullptr && self->mode_->NewLayers().HasValue(now->layer.text.View());
    });
    return layout.AddCustomRow(category, Move(custom));
}

TerrainNewLayerRows::Row* TerrainNewLayerRows::Find(Name layer) noexcept {
    if (mode_ == nullptr) {
        return nullptr;
    }

    for (Row& row : rows_) {
        if (row.layer.name == layer) {
            return &row;
        }
    }

    return nullptr;
}

template <TerrainNewLayerRows::MakeCall Make>
editor::InspectorRowFactory TerrainNewLayerRows::MakeFactory(Name layer) noexcept {
    return editor::InspectorRowFactory::CreateLambda(
        [weak = WeakPtr<TerrainNewLayerRows>(WeakFromThis()),
         layer](Allocator& allocator) noexcept -> ElementResult {
            const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
            Row* row = self ? self->Find(layer) : nullptr;
            return row != nullptr ? (self.Get()->*Make)(allocator, *row)
                                  : ElementResult::Failure(ErrorCode::NotReady);
        });
}

TerrainNewLayerRows::ElementResult TerrainNewLayerRows::MakeHeader(Allocator& allocator) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, Text(NewRowsHeading), ui.fontSize);
    auto fill = MakeTerrainLayerIconButton(allocator, ui.shaper,
                                           ui::VectorImageKey::FromPath("Terrain/LayersAutoFill"),
                                           Text(NewRowsAutoFillTip));
    if (!line || !label || !fill) {
        return ElementResult::Failure(!line ? line.Error() : !label ? label.Error() : fill.Error());
    }

    // 칠 layer의 이름이 달라지면 헤더도 다시 짓는다.
    fill.Value()->SetEnabled(!rows_.IsEmpty());
    fill.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([weak = WeakPtr<TerrainNewLayerRows>(WeakFromThis()),
                                        from = fill.Value().Get()]() noexcept {
            if (const SharedPtr<TerrainNewLayerRows> self = weak.Lock()) {
                self->AskAutoFill(*from);
            }
        }));
    auto made = line.Value()->SetSpacing(NewRowGap);
    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), NewRowFill);
    }

    if (made) {
        made = line.Value()->TryAddSlot(fill.Value(), NewRowCentered);
    }

    return made ? ElementResult::Success(line.Value()) : ElementResult::Failure(made.Error());
}

TerrainNewLayerRows::ElementResult TerrainNewLayerRows::MakeName(Allocator& allocator,
                                                                 Row& row) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto thumbnail = SharedPtr<TerrainLayerThumbnail>::TryMake(
        allocator, allocator, commands_, TerrainLayerTarget::Weight, row.layer.name);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, Text::FromValue(row.layer.text.View()),
                                    ui.fontSize);
    if (!line || !thumbnail || !label) {
        return ElementResult::Failure(!line        ? line.Error()
                                      : !thumbnail ? thumbnail.Error()
                                                   : label.Error());
    }

    auto made = line.Value()->SetSpacing(NewRowGap);
    if (made) {
        made = line.Value()->TryAddSlot(thumbnail.Value(), NewRowCentered);
    }

    if (made) {
        made = line.Value()->TryAddSlot(label.Value(), NewRowCentered);
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    row.thumbnail = thumbnail.Value();
    Sync(row);
    return ElementResult::Success(line.Value());
}

TerrainNewLayerRows::ElementResult TerrainNewLayerRows::MakeValue(Allocator& allocator,
                                                                  Row& row) noexcept {
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    if (!lines) {
        return ElementResult::Failure(lines.Error());
    }

    auto made = lines.Value()->SetSpacing(NewRowGap);
    if (made) {
        made = AddInfoLine(allocator, row, *lines.Value());
    }

    // 만들기와 가져오기를 바꾸면 줄을 다시 짓는다.
    if (made && mode_->IsImporting()) {
        made = AddFileLine(allocator, row, *lines.Value());
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    Sync(row);
    return ElementResult::Success(lines.Value());
}

Result<void> TerrainNewLayerRows::AddInfoLine(Allocator& allocator, Row& row,
                                              ui::VerticalStack& lines) noexcept {
    const editor::InspectorRowUi& ui = commands_->RowUi();
    const WeakPtr<TerrainNewLayerRows> weak = WeakFromThis();
    const Name layer = row.layer.name;
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto box = editor::InspectorAssetEntryBox::Make(
        allocator, ui,
        {.allowedType = ObjectTypeIdOf<TerrainLayerInfo>(),
         .current = Delegate<AssetId()>::CreateLambda([weak, layer]() noexcept {
             const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
             const Row* now = self ? self->Find(layer) : nullptr;
             return now != nullptr ? now->layer.layerInfo : AssetId{};
         }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda([weak, layer](AssetId asset) noexcept {
             const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
             if (const Row* now = self ? self->Find(layer) : nullptr) {
                 (void)self->mode_->NewLayers().Assign(now->layer.text.View(), asset);
             }
         }),
         .accepts = Delegate<bool(AssetId)>::CreateLambda([weak, layer](AssetId asset) noexcept {
             const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
             const Row* now = self ? self->Find(layer) : nullptr;
             return now != nullptr &&
                    self->mode_->NewLayers().CanAssign(now->layer.text.View(), asset);
         })});
    auto create = MakeTerrainLayerIconButton(allocator, ui.shaper, ui::icons::PlusCircle,
                                             Text(NewRowCreateTip));
    if (!line || !box || !create) {
        return Result<void>::Failure(!line ? line.Error() : !box ? box.Error() : create.Error());
    }

    // 단추는 자기 함수보다 오래 산다.
    auto onCreate = Delegate<void()>::TryCreateLambda(
        allocator, [weak, layer, from = create.Value().Get()]() noexcept {
            if (const SharedPtr<TerrainNewLayerRows> self = weak.Lock()) {
                self->AskCreateInfo(layer, *from);
            }
        });
    if (!onCreate) {
        return Result<void>::Failure(onCreate.Error());
    }

    create.Value()->SetOnClicked(Move(onCreate.Value()));
    auto made =
        create.Value()->BindEnabled(Delegate<bool()>::CreateLambda([weak, layer]() noexcept {
            const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
            const Row* now = self ? self->Find(layer) : nullptr;
            return now != nullptr && now->layer.layerInfo.IsNull();
        }));
    if (made) {
        made = line.Value()->SetSpacing(NewRowGap);
    }

    if (made) {
        made = line.Value()->TryAddSlot(box.Value(), NewRowFill);
    }

    if (made) {
        made = line.Value()->TryAddSlot(create.Value(), NewRowCentered);
    }

    return made ? lines.TryAddSlot(line.Value(), ui::Auto) : Move(made);
}

Result<void> TerrainNewLayerRows::AddFileLine(Allocator& allocator, Row& row,
                                              ui::VerticalStack& lines) noexcept {
    const WeakPtr<TerrainNewLayerRows> weak = WeakFromThis();
    const Name layer = row.layer.name;
    row.shown.Clear();
    auto cell =
        MakeTerrainPathCell(allocator, commands_->RowUi(),
                            {.path = {},
                             .browseTip = Text(NewRowBrowseTip),
                             .onBrowse = Delegate<void()>::CreateLambda([weak, layer]() noexcept {
                                 if (const SharedPtr<TerrainNewLayerRows> self = weak.Lock()) {
                                     self->PressBrowse(layer);
                                 }
                             }),
                             .showsError = true});
    if (!cell) {
        return Result<void>::Failure(cell.Error());
    }

    cell.Value().box->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [weak, layer](StringView text, ui::TextCommitReason reason) noexcept {
                const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
                if (self && reason != ui::TextCommitReason::Cleared) {
                    self->Commit(layer, text, reason == ui::TextCommitReason::Enter);
                }
            }));
    row.box = cell.Value().box;
    return lines.TryAddSlot(cell.Value().line, ui::Auto);
}

// --- 값

bool TerrainNewLayerRows::IsStale() const noexcept {
    Array<TerrainNewLayer> layers(allocator_);
    if (mode_ == nullptr || !Collect(layers)) {
        return false;
    }

    if (layers.Size() != rows_.Size()) {
        return true;
    }

    for (usize index = 0; index < layers.Size(); ++index) {
        if (!(layers[index].name == rows_[index].layer.name)) {
            return true;
        }
    }

    return false;
}

void TerrainNewLayerRows::Refresh() noexcept {
    Array<TerrainNewLayer> layers(allocator_);
    if (mode_ == nullptr || !Collect(layers)) {
        return;
    }

    for (TerrainNewLayer& layer : layers) {
        if (Row* row = Find(layer.name)) {
            row->layer = Move(layer);
            Sync(*row);
        }
    }
}

void TerrainNewLayerRows::Sync(Row& row) noexcept {
    if (const SharedPtr<TerrainLayerThumbnail> thumbnail = row.thumbnail.Lock()) {
        TerrainLayerEntry entry;
        auto shown = mode_->NewLayers().ReadEntry(row.layer, entry);
        LogNewRow(shown ? thumbnail->Sync(entry) : Move(shown));
    }

    if (const SharedPtr<ui::EditableTextBox> box = row.box.Lock()) {
        LogNewRow(ShowTerrainPath(allocator_, commands_->RowUi().shaper, row.layer.file.View(),
                                  row.shown, *box));
        LogNewRow(box->SetError(mode_->LayerFileError(row.layer.name)));
    }
}

void TerrainNewLayerRows::Commit(Name layer, StringView path, bool isForced) noexcept {
    const Row* row = Find(layer);
    // 초점만 잃었으면 같은 파일을 다시 열지 않는다.
    if (row != nullptr && (isForced || !(path == row->shown.View()))) {
        mode_->ChooseLayerFile(row->layer.text.View(), path);
    }
}

void TerrainNewLayerRows::PressBrowse(Name layer) noexcept {
    if (const Row* row = Find(layer)) {
        browse_.ExecuteIfBound(row->layer.text.View());
    }
}

// --- layer info

void TerrainNewLayerRows::AskAutoFill(const ui::Element& from) noexcept {
    if (mode_ == nullptr) {
        return;
    }

    String folder(TerrainAllocator());
    if (auto read = mode_->PaintLayers().ReadFolder(folder); !read) {
        Log::Error(LogTerrainEditor, "The folder of the terrain layer infos is not known: {Error}",
                   ErrorCodeName(read.Error()));
        return;
    }

    mode_->Prompter().AskFillNewLayers(from, commands_->RowUi().shaper, folder.View(),
                                       Delegate<void(const TerrainAutoFillOptions&)>::CreateWeak(
                                           SharedFromThis(), &TerrainNewLayerRows::AutoFill));
}

void TerrainNewLayerRows::AutoFill(const TerrainAutoFillOptions& options) noexcept {
    if (mode_ != nullptr) {
        (void)mode_->NewLayers().AutoFill(options.createsMissing);
    }
}

void TerrainNewLayerRows::AskCreateInfo(Name layer, const ui::Element& from) noexcept {
    const Row* row = Find(layer);
    if (row == nullptr) {
        return;
    }

    const auto create = [weak = WeakPtr<TerrainNewLayerRows>(WeakFromThis()),
                         layer](StringView path) noexcept {
        const SharedPtr<TerrainNewLayerRows> self = weak.Lock();
        if (const Row* now = self ? self->Find(layer) : nullptr) {
            self->commands_->ShowInfo(
                self->mode_->NewLayers().CreateLayerInfoAt(now->layer.text.View(), path));
        }
    };
    commands_->AskInfoPath(row->layer.text.View(), from,
                           editor::PathDialogCallback::CreateLambda(create));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
