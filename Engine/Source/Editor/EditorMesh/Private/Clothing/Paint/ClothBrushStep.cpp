#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothBrushStep.h"

#include "../../SettingFieldWrite.h"

#include <Core/Text/StringView.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <Object/EditRanges.h>
#include <Object/RuntimeTypeOps.h>
#include <SettingsEditor/SettingsSectionEditing.h>

namespace rocks::editor {

namespace {

// UE IMeshPainter::ChangeBrushRadius·ChangeBrushStrength·ChangeBrushFalloff의 값이다.
constexpr float RadiusStepRatio = 0.05f;
constexpr float AmountStep = 0.02f;

// 걸음 하나가 고치는 칸이다.
struct SteppedField {
    StringView name;
    StringView title;
    float ClothPaintSettings::* member;
};

SteppedField SteppedFieldOf(ClothBrushStep step) noexcept {
    switch (step) {
    case ClothBrushStep::RadiusUp:
    case ClothBrushStep::RadiusDown:
        return {"radius", "Edit Radius", &ClothPaintSettings::radius};
    case ClothBrushStep::StrengthUp:
    case ClothBrushStep::StrengthDown:
        return {"strength", "Edit Strength", &ClothPaintSettings::strength};
    case ClothBrushStep::FalloffUp:
    case ClothBrushStep::FalloffDown:
        break;
    }

    return {"falloff", "Edit Falloff", &ClothPaintSettings::falloff};
}

} // namespace

float ClothBrushStepValue(const ClothPaintSettings& settings, ClothBrushStep step) noexcept {
    const float current = settings.*SteppedFieldOf(step).member;
    switch (step) {
    case ClothBrushStep::RadiusUp:
        return current * (1.0f + RadiusStepRatio);
    case ClothBrushStep::RadiusDown:
        return current * (1.0f - RadiusStepRatio);
    case ClothBrushStep::StrengthUp:
    case ClothBrushStep::FalloffUp:
        return current + AmountStep;
    case ClothBrushStep::StrengthDown:
    case ClothBrushStep::FalloffDown:
        break;
    }

    return current - AmountStep;
}

Result<void> StepClothBrush(Allocator& allocator, SettingsSectionEditing& editing,
                            ClothBrushStep step) noexcept {
    if (!editing.CanWrite()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const auto* settings = static_cast<const ClothPaintSettings*>(editing.Value());
    if (settings == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const SteppedField field = SteppedFieldOf(step);
    const TypeSchema& schema = GeneratedType<ClothPaintSettings>::Schema();
    const FieldSchema* const member = FindToolField(schema, field.name);
    if (member == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const float before = settings->*field.member;
    FieldValue value(allocator);
    value.kind = ValueKind::Float32;
    value.float32 = ClothBrushStepValue(*settings, step);
    if (member->editor != nullptr) {
        if (auto clamped = ClampToEditRange(*member->editor, value); !clamped) {
            return Result<void>::Failure(clamped.Error());
        }
    }

    if (value.float32 == before) {
        return Result<void>::Success();
    }

    return WriteSettingField(editing, schema, field.name, value, field.title);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
