#pragma once

#include "EditSelectedWeightsRows.h"
#include "EditSelectedWeightsText.h"
#include "SkinWeightControls.h"

#include <Core/Text/StringView.h>
#include <MeshModelingTools/Tools/EditSkinWeightsCommand.h>

// Edit Selection과 Edit Weights의 행과 단추가 저마다 무엇을 보이는지다(Docs/Design/MeshModeling
// 7.1절).
namespace rocks::editor::edit_selected_weights_look {

namespace text = edit_selected_weights_text;
using Row = EditSelectedWeightsRows::Row;
using Command = EditSkinWeightsCommand;

struct RowLook {
    StringView tag;
    TextLiteral name;
};

// 명령 단추의 행에 드는 것이다. field가 비면 숫자가 없다. 숫자의 도움말은 없을 수
// 있다.
struct CommandRow {
    Command commands[3]{};
    usize count = 0;
    StringView field{};
    SkinWeightRange range{};
    const TextLiteral* numberToolTip = nullptr;
};

struct CommandLook {
    TextLiteral text;
    TextLiteral toolTip;
};

inline constexpr SkinWeightRange InfluenceRange{.minimum = 1.0, .maximum = 24.0, .isInteger = true};

constexpr RowLook LookOf(Row row) noexcept {
    switch (row) {
    case Row::Element:
        return {"SelectionElement", text::SelectionCategory};
    case Row::Grow:
        return {"GrowSelection", text::Grow};
    case Row::Affected:
        return {"SelectAffected", text::Affected};
    case Row::InfluenceCount:
        return {"SelectByInfluence", text::InfluenceCount};
    case Row::Empty:
        return {"NothingSelected", text::NothingSelected};
    case Row::Flood:
        return {"FloodWeights", text::FloodWeights};
    case Row::Add:
        return {"AddWeights", text::Add};
    case Row::Replace:
        return {"ReplaceWeights", text::Replace};
    case Row::Average:
        return {"AverageWeights", text::Average};
    case Row::Relax:
        return {"RelaxWeights", text::Relax};
    case Row::Mirror:
        return {"MirrorWeights", text::Mirror};
    case Row::Normalize:
        return {"NormalizeWeights", text::Normalize};
    case Row::Prune:
        return {"PruneWeights", text::Prune};
    case Row::Clamp:
        return {"ClampWeights", text::Clamp};
    case Row::Clipboard:
        return {"CopyWeights", text::Copy};
    default:
        return {"BoneWeights", text::BoneWeights};
    }
}

constexpr CommandRow CommandsOf(Row row) noexcept {
    switch (row) {
    case Row::Grow:
        return {
            .commands = {Command::GrowSelection, Command::ShrinkSelection, Command::FloodSelection},
            .count = 3};
    case Row::InfluenceCount:
        return {.commands = {Command::SelectByInfluenceCount},
                .count = 1,
                .field = "influenceCount",
                .range = InfluenceRange};
    case Row::Add:
        return {.commands = {Command::Add},
                .count = 1,
                .field = "addValue",
                .numberToolTip = &text::AddValueToolTip};
    case Row::Replace:
        return {.commands = {Command::Replace},
                .count = 1,
                .field = "replaceValue",
                .numberToolTip = &text::ReplaceValueToolTip};
    case Row::Average:
        return {.commands = {Command::Average},
                .count = 1,
                .field = "averageStrength",
                .numberToolTip = &text::AverageValueToolTip};
    case Row::Relax:
        return {.commands = {Command::Relax},
                .count = 1,
                .field = "relaxStrength",
                .numberToolTip = &text::RelaxValueToolTip};
    case Row::Normalize:
        return {.commands = {Command::Normalize, Command::Hammer}, .count = 2};
    case Row::Prune:
        return {.commands = {Command::Prune}, .count = 1, .field = "pruneThreshold"};
    case Row::Clamp:
        return {.commands = {Command::Clamp},
                .count = 1,
                .field = "clampCount",
                .range = InfluenceRange};
    case Row::Clipboard:
        return {.commands = {Command::Copy, Command::Paste}, .count = 2};
    default:
        return {};
    }
}

constexpr CommandLook LookOf(Command command) noexcept {
    switch (command) {
    case Command::GrowSelection:
        return {text::Grow, text::GrowToolTip};
    case Command::ShrinkSelection:
        return {text::Shrink, text::ShrinkToolTip};
    case Command::FloodSelection:
        return {text::Flood, text::FloodToolTip};
    case Command::SelectBorder:
        return {text::Border, text::BorderToolTip};
    case Command::SelectByInfluenceCount:
        return {text::InfluenceCount, text::InfluenceCountToolTip};
    case Command::Add:
        return {text::Add, text::AddToolTip};
    case Command::Replace:
        return {text::Replace, text::ReplaceToolTip};
    case Command::Average:
        return {text::Average, text::AverageToolTip};
    case Command::Relax:
        return {text::Relax, text::RelaxToolTip};
    case Command::Mirror:
        return {text::Mirror, text::MirrorToolTip};
    case Command::Normalize:
        return {text::Normalize, text::NormalizeToolTip};
    case Command::Hammer:
        return {text::Hammer, text::HammerToolTip};
    case Command::Prune:
        return {text::Prune, text::PruneToolTip};
    case Command::Clamp:
        return {text::Clamp, text::ClampToolTip};
    case Command::Copy:
        return {text::Copy, text::CopyToolTip};
    default:
        return {text::Paste, text::PasteToolTip};
    }
}

// 고른 것이 있어야 켜지는 행이다. Affected의 행은 단추마다 다르다.
constexpr bool NeedsSelection(Row row) noexcept {
    return row == Row::Grow || row >= Row::Flood;
}

} // namespace rocks::editor::edit_selected_weights_look
