#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputFieldCells.h"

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
    {&GeneratedType<input::InputTrigger>::Schema, "chordActionId", &MakeChordActionCell,
     ui::PropertyGridAssetValueWidth},
    {&GeneratedType<input::InputModifier>::Schema, "responseX", &MakeInputCurveCell,
     ui::PropertyGridAssetValueWidth},
    {&GeneratedType<input::InputModifier>::Schema, "responseY", &MakeInputCurveCell,
     ui::PropertyGridAssetValueWidth},
    {&GeneratedType<input::InputModifier>::Schema, "responseZ", &MakeInputCurveCell,
     ui::PropertyGridAssetValueWidth},
    {&GeneratedType<input::HapticChannel>::Schema, "curve", &MakeInputCurveCell,
     ui::PropertyGridAssetValueWidth},
    {&GeneratedType<input::PlayerMappingSettings>::Schema, "name", &MakeMappingNameCell,
     ui::PropertyGridTextValueWidth},
};

Guid FieldIdOf(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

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
