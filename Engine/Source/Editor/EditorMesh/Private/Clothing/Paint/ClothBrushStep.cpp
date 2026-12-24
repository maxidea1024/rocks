#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothBrushStep.h"

#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <Object/EditRanges.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <SettingsEditor/SettingsSectionObject.h>

namespace rocks::editor {

namespace {

// UE IMeshPainter::ChangeBrushRadius·ChangeBrushStrength·ChangeBrushFalloff의 값이다.
constexpr float RadiusStepRatio = 0.05f;
constexpr float AmountStep = 0.02f;

// 대리 객체에서 설정 struct를 담는 필드의 이름이다.
constexpr StringView SectionValueField = "value";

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

// schema에서 도구 이름이 name인 필드다(없으면 null).
const FieldSchema* FindToolField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> tool = EffectiveToolName(field);
        if (StringView(tool.Data(), tool.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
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
    const FieldSchema* const section =
        FindToolField(GeneratedType<SettingsSectionObject>::Schema(), SectionValueField);
    const FieldSchema* const member =
        FindToolField(GeneratedType<ClothPaintSettings>::Schema(), field.name);
    if (section == nullptr || member == nullptr) {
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

    const PathStep path[] = {{section->id}, {member->id}};
    const ObjectHandle targets[] = {editing.Object()};
    const CommandResult written =
        editing.Commands().SetProperty({.document = editing.Document().Id()}, targets,
                                       PropertyPath{path}, value, nullptr, field.title);
    if (written.IsSuccess()) {
        return Result<void>::Success();
    }

    // 거절에는 원인 오류가 없을 수 있다.
    return Result<void>::Failure(written.error != ErrorCode::None ? written.error
                                                                  : ErrorCode::PermissionDenied);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
