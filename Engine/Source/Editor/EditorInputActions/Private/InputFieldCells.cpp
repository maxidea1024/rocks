#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputFieldCells.h"
#include "InputFieldIds.h"

#include <InputActions/Haptics/HapticChannel.generated.h>
#include <InputActions/Haptics/HapticChannel.h>
#include <InputActions/InputModifier.generated.h>
#include <InputActions/InputModifier.h>
#include <InputActions/InputTrigger.generated.h>
#include <InputActions/InputTrigger.h>
#include <InputActions/PlayerMappingSettings.generated.h>
#include <InputActions/PlayerMappingSettings.h>
#include <Meta/TypeSchema.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>

namespace rocks::editor {

namespace {

struct FieldCell {
    const TypeSchema& (*schema)() noexcept;
    StringView field;
    InspectorValueFactory factory;
    ui::PropertyGridValueWidth width;
};

constexpr FieldCell FieldCells[] = {
    {&TypeOf<input::InputTrigger>, "chordActionId", &MakeChordActionCell,
     ui::PropertyGridAssetValueWidth},
    {&TypeOf<input::InputModifier>, "responseX", &MakeInputCurveCell,
     ui::PropertyGridAssetValueWidth},
    {&TypeOf<input::InputModifier>, "responseY", &MakeInputCurveCell,
     ui::PropertyGridAssetValueWidth},
    {&TypeOf<input::InputModifier>, "responseZ", &MakeInputCurveCell,
     ui::PropertyGridAssetValueWidth},
    {&TypeOf<input::HapticChannel>, "curve", &MakeInputCurveCell, ui::PropertyGridAssetValueWidth},
    {&TypeOf<input::PlayerMappingSettings>, "name", &MakeMappingNameCell,
     ui::PropertyGridTextValueWidth},
};

} // namespace

Result<void> RegisterInputFieldCells(InspectorValueEditors& editors) noexcept {
    for (const FieldCell& cell : FieldCells) {
        auto registered = editors.RegisterField(FieldIdOf(cell.schema(), cell.field),
                                                InputFieldCellsOwner, cell.factory, cell.width);
        if (!registered) {
            (void)editors.UnregisterOwner(InputFieldCellsOwner);
            return registered;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
