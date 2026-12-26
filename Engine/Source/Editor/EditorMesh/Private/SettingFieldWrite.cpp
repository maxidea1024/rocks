#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SettingFieldWrite.h"

#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <SettingsEditor/SettingsSectionObject.h>

namespace rocks::editor {

namespace setting_field_write_file {

namespace {

// 대리 객체에서 설정 struct를 담는 필드의 이름이다.
constexpr StringView SectionValueField = "value";

} // namespace

} // namespace setting_field_write_file

using namespace setting_field_write_file;

const FieldSchema* FindToolField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> tool = EffectiveToolName(field);
        if (StringView(tool.Data(), tool.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

Result<void> WriteSettingField(SettingsSectionEditing& editing, const TypeSchema& schema,
                               StringView name, const FieldValue& value,
                               StringView title) noexcept {
    if (!editing.CanWrite()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    const FieldSchema* const section =
        FindToolField(GeneratedType<SettingsSectionObject>::Schema(), SectionValueField);
    const FieldSchema* const member = FindToolField(schema, name);
    if (section == nullptr || member == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const PathStep path[] = {{section->id}, {member->id}};
    const ObjectHandle targets[] = {editing.Object()};
    const CommandResult written = editing.Commands().SetProperty(
        {.document = editing.Document().Id()}, targets, PropertyPath{path}, value, nullptr, title);
    if (written.IsSuccess()) {
        return Result<void>::Success();
    }

    // 거절에는 원인 오류가 없을 수 있다.
    return Result<void>::Failure(written.error != ErrorCode::None ? written.error
                                                                  : ErrorCode::PermissionDenied);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
