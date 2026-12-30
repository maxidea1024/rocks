// Target Layers의 줄에 있는 칸(Docs/Design/Terrain 8.10.5절): 끌 손잡이, 그림, 이름과 섞기 방식,
// layer info, Subtractive Blend, Layer Debug의 색.
#include "TerrainLayerRow.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerEntry.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerIconButton.h"
#include "TerrainLayerText.h"
#include "TerrainLayerThumbnail.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/Styles/Typeface.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral RowHeightText = Loc("TerrainEditor.Layers.Heightmap", "Heightmap");
constexpr TextLiteral RowCreateTip =
    Loc("TerrainEditor.Layers.CreateInfo.ToolTip", "Create a new layer info asset for this layer.");
constexpr TextLiteral RowRemoveTip =
    Loc("TerrainEditor.Layers.Remove.ToolTip", "Delete this layer.");
constexpr TextLiteral RowSubtractiveText =
    Loc("TerrainEditor.Layers.Subtractive", "Subtractive Blend");
constexpr TextLiteral RowSubtractiveTip =
    Loc("TerrainEditor.Layers.Subtractive.ToolTip",
        "If enabled, this target layer's effect on this edit layer will be inverted, allowing a "
        "given edit layer to effectively decrease the target layer's weight from edit layers "
        "underneath.");
constexpr TextLiteral RowChannelNone = Loc("TerrainEditor.Layers.Channel.None", "None");
constexpr TextLiteral RowChannelRed = Loc("TerrainEditor.Layers.Channel.Red", "R");
constexpr TextLiteral RowChannelGreen = Loc("TerrainEditor.Layers.Channel.Green", "G");
constexpr TextLiteral RowChannelBlue = Loc("TerrainEditor.Layers.Channel.Blue", "B");

constexpr Vec4 RowPadding{4.0f, 4.0f, 4.0f, 4.0f};
constexpr float RowCellGap = 6.0f;
constexpr float RowLineGap = 4.0f;
constexpr Vec2 RowHandleSize{8.0f, 16.0f};

constexpr ui::StackSlot RowCenteredSlot{.alignment = ui::StackAlignment::Center};

constexpr ui::StackSlot RowFillCenteredSlot() noexcept {
    ui::StackSlot slot = ui::Fill(1);
    slot.alignment = ui::StackAlignment::Center;
    return slot;
}

// 줄 끝을 채우지 않고 왼쪽에 붙는 칸이다.
constexpr ui::StackSlot RowStartSlot{.alignment = ui::StackAlignment::Start};

} // namespace

Result<void> TerrainLayerRow::MakeParts() noexcept {
    auto cells = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto thumbnail = SharedPtr<TerrainLayerThumbnail>::TryMake(allocator_, allocator_, commands_,
                                                               target_, layer_);
    if (!cells || !thumbnail) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto made = cells.Value()->SetSpacing(RowCellGap);
    if (made && IsWeight()) {
        auto handle = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
        if (!handle) {
            return Result<void>::Failure(handle.Error());
        }

        handle.Value()->SetDesiredSize(RowHandleSize);
        made = handle.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(
            ui::VectorImageKey::FromPath("Terrain/DragHandle"), RowHandleSize));
        if (made) {
            made = cells.Value()->TryAddSlot(handle.Value(), RowCenteredSlot);
        }
    }

    if (made) {
        made = cells.Value()->TryAddSlot(thumbnail.Value(), RowCenteredSlot);
    }

    if (made) {
        made = IsWeight() ? MakeWeightCells(*cells.Value()) : MakeTargetLabel(*cells.Value());
    }

    if (made) {
        made = SetPadding(RowPadding);
    }

    if (made) {
        made = TryAddChild(cells.Value());
    }

    if (made) {
        thumbnail_ = thumbnail.Value();
    }

    return made;
}

Result<void> TerrainLayerRow::MakeTargetLabel(ui::HorizontalStack& cells) noexcept {
    const Text name =
        target_ == TerrainLayerTarget::Height ? Text(RowHeightText) : TerrainVisibilityLayerText();
    auto label = ui::MakePlainLabel(allocator_, commands_->RowUi().shaper, name,
                                    commands_->RowUi().fontSize);
    return label ? cells.TryAddSlot(label.Value(), RowFillCenteredSlot())
                 : Result<void>::Failure(label.Error());
}

Result<void> TerrainLayerRow::MakeWeightCells(ui::HorizontalStack& cells) noexcept {
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!lines) {
        return Result<void>::Failure(lines.Error());
    }

    auto made = lines.Value()->SetSpacing(RowLineGap);
    if (made) {
        made = MakeNameLine(*lines.Value());
    }

    if (made) {
        made = MakeAssetLine(*lines.Value());
    }

    if (made) {
        made = MakeSubtractiveLine(*lines.Value());
    }

    if (made) {
        made = MakeChannelLine(*lines.Value());
    }

    return made ? cells.TryAddSlot(lines.Value(), RowFillCenteredSlot()) : Move(made);
}

Result<void> TerrainLayerRow::MakeNameLine(ui::VerticalStack& lines) noexcept {
    const editor::InspectorRowUi& row = commands_->RowUi();
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, row.shaper,
                                                           row.platform);
    auto blend =
        ui::MakePlainLabel(allocator_, row.shaper, Text::FromValue(StringView()), row.fontSize);
    if (!line || !name || !blend) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 칸은 줄보다 오래 남을 수 있으므로 줄을 잡지 않는다.
    const SharedPtr<TerrainLayerCommands> commands = commands_;
    const Name layer = layer_;
    auto made = name.Value()->Initialize(
        {.text = {},
         .fontSize = row.fontSize,
         .typeface = ui::Typeface::Bold,
         .isSelected = Delegate<bool()>::CreateLambda(
             [commands, layer]() noexcept { return commands->IsSelected(layer); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [commands, layer](StringView text, Text& problem) noexcept {
                 return commands->CheckName(layer, text, problem);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [commands, layer](StringView text, ui::TextCommitReason reason) noexcept {
                 if (reason != ui::TextCommitReason::Cleared) {
                     commands->Rename(layer, text);
                 }
             })});
    if (made) {
        made = line.Value()->SetSpacing(RowCellGap);
    }

    if (made) {
        made = line.Value()->TryAddSlot(name.Value(), RowFillCenteredSlot());
    }

    if (made) {
        made = line.Value()->TryAddSlot(blend.Value(), RowCenteredSlot);
    }

    if (made) {
        made = lines.TryAddSlot(line.Value(), ui::Auto);
    }

    if (made) {
        // 좁으면 이름과 방식이 서로 덮지 않게 칸에서 자른다.
        name.Value()->SetClipping(ui::ElementClipping::OnDemand);
        blend.Value()->SetClipping(ui::ElementClipping::OnDemand);
        blend.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
        name_ = name.Value();
        blend_ = blend.Value();
    }

    return made;
}

Result<void> TerrainLayerRow::MakeAssetLine(ui::VerticalStack& lines) noexcept {
    const editor::InspectorRowUi& row = commands_->RowUi();
    const SharedPtr<TerrainLayerCommands> commands = commands_;
    const Name layer = layer_;
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto box = editor::InspectorAssetEntryBox::Make(
        allocator_, row,
        {.allowedType = ObjectTypeIdOf<TerrainLayerInfo>(),
         .current = Delegate<AssetId()>::CreateLambda([commands, layer]() noexcept {
             const TerrainLayerEntry* entry = commands->Find(layer);
             return entry != nullptr ? entry->layerInfo : AssetId{};
         }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda(
             [commands, layer](AssetId asset) noexcept { commands->Assign(layer, asset); }),
         .accepts =
             Delegate<bool(AssetId)>::CreateLambda([commands, layer](AssetId asset) noexcept {
                 return commands->CanAssign(layer, asset);
             })});
    auto create = MakeTerrainLayerIconButton(allocator_, row.shaper, ui::icons::PlusCircle,
                                             Text(RowCreateTip));
    auto remove =
        MakeTerrainLayerIconButton(allocator_, row.shaper, ui::icons::Delete, Text(RowRemoveTip));
    if (!line || !box || !create || !remove) {
        return Result<void>::Failure(!line     ? line.Error()
                                     : !box    ? box.Error()
                                     : !create ? create.Error()
                                               : remove.Error());
    }

    // 단추는 자기 함수보다 오래 산다.
    auto onCreate = Delegate<void()>::TryCreateLambda(
        allocator_, [commands, layer, from = create.Value().Get()]() noexcept {
            commands->AskCreateInfo(layer, *from);
        });
    auto onRemove = Delegate<void()>::TryCreateLambda(
        allocator_, [commands, layer, from = remove.Value().Get()]() noexcept {
            commands->AskRemove(layer, *from);
        });
    if (!onCreate || !onRemove) {
        return Result<void>::Failure(!onCreate ? onCreate.Error() : onRemove.Error());
    }

    create.Value()->SetOnClicked(Move(onCreate.Value()));
    remove.Value()->SetOnClicked(Move(onRemove.Value()));
    auto made =
        create.Value()->BindEnabled(Delegate<bool()>::CreateLambda([commands, layer]() noexcept {
            const TerrainLayerEntry* entry = commands->Find(layer);
            return entry != nullptr && !entry->hasLayerInfo;
        }));
    if (made) {
        made = line.Value()->TryAddSlot(box.Value(), RowFillCenteredSlot());
    }

    if (made) {
        made = line.Value()->TryAddSlot(create.Value(), RowCenteredSlot);
    }

    if (made) {
        made = line.Value()->TryAddSlot(remove.Value(), RowCenteredSlot);
    }

    if (made) {
        made = lines.TryAddSlot(line.Value(), ui::Auto);
    }

    if (made) {
        asset_ = box.Value();
        create_ = create.Value();
        remove_ = remove.Value();
    }

    return made;
}

Result<void> TerrainLayerRow::MakeSubtractiveLine(ui::VerticalStack& lines) noexcept {
    const editor::InspectorRowUi& row = commands_->RowUi();
    auto box = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, row.shaper, Text(RowSubtractiveText), row.fontSize);
    if (!box || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto made = box.Value()->TryAddChild(label.Value());
    if (made) {
        made = ui::SetTextToolTip(*box.Value(), allocator_, row.shaper, Text(RowSubtractiveTip));
    }

    if (made) {
        made = lines.TryAddSlot(box.Value(), RowStartSlot);
    }

    if (made) {
        const SharedPtr<TerrainLayerCommands> commands = commands_;
        box.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
            [commands, layer = layer_](ui::CheckState state) noexcept {
                commands->SetSubtractive(layer, state == ui::CheckState::Checked);
            }));
        subtractive_ = box.Value();
    }

    return made;
}

Result<void> TerrainLayerRow::MakeChannelLine(ui::VerticalStack& lines) noexcept {
    const editor::InspectorRowUi& row = commands_->RowUi();
    auto channels = SharedPtr<ui::SegmentedControl>::TryMake(allocator_, allocator_, row.shaper);
    if (!channels) {
        return Result<void>::Failure(channels.Error());
    }

    const ui::SegmentOption options[] = {
        {.value = 0, .text = Text(RowChannelNone)},
        {.value = TerrainWorldDisplay::RedChannel, .text = Text(RowChannelRed)},
        {.value = TerrainWorldDisplay::GreenChannel, .text = Text(RowChannelGreen)},
        {.value = TerrainWorldDisplay::BlueChannel, .text = Text(RowChannelBlue)}};
    auto made = channels.Value()->Initialize({.options = options, .fontSize = row.fontSize});
    const SharedPtr<TerrainLayerCommands> commands = commands_;
    if (made) {
        made = channels.Value()->BindVisibility(
            Delegate<ui::Visibility()>::CreateLambda([commands, layer = layer_]() noexcept {
                // layer info가 없으면 칠이 없어 보일 것도 없다(UE).
                const TerrainLayerEntry* entry = commands->Find(layer);
                return commands->ShowsDebug() && entry != nullptr && entry->hasLayerInfo
                           ? ui::Visibility::Visible
                           : ui::Visibility::Collapsed;
            }));
    }

    if (made) {
        made = lines.TryAddSlot(channels.Value(), RowStartSlot);
    }

    if (made) {
        channels.Value()->SetOnValueChanged(ui::SegmentedControl::ValueHandler::CreateLambda(
            [commands, layer = layer_](uint64 value) noexcept {
                commands->SetDebugChannel(layer, static_cast<uint8>(value));
            }));
        channels_ = channels.Value();
    }

    return made;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
