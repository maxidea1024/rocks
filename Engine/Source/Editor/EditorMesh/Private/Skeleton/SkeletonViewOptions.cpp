#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonViewOptions.h"

#include "../EditorMeshLog.h"
#include "../SettingFieldWrite.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <EditorMesh/BoneDrawMode.generated.h>
#include <EditorMesh/LocalAxesMode.generated.h>
#include <EditorMesh/SkeletonViewSettings.generated.h>
#include <Object/RuntimeTypeOps.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>
#include <SettingsEditor/SettingsSectionEditing.h>

namespace rocks::editor {

namespace skeleton_view_options_file {

namespace {

// 옵션 하나의 필드와 실행 취소 이름이다.
struct FlagField {
    StringView name;
    StringView title;
    bool SkeletonViewSettings::* member;
};

FlagField FlagFieldOf(SkeletonViewFlag flag) noexcept {
    switch (flag) {
    case SkeletonViewFlag::FlattenWhenFiltering:
        return {"flattenWhenFiltering", "Edit Flatten Skeleton Hierarchy When Filtering",
                &SkeletonViewSettings::flattenWhenFiltering};
    case SkeletonViewFlag::HideParentsWhenFiltering:
        return {"hideParentsWhenFiltering", "Edit Hide Parents When Filtering",
                &SkeletonViewSettings::hideParentsWhenFiltering};
    case SkeletonViewFlag::MultiColorBones:
        return {"multiColorBones", "Edit Multi-Color Bones",
                &SkeletonViewSettings::multiColorBones};
    case SkeletonViewFlag::ShowBoneIndex:
        break;
    }

    return {"showBoneIndex", "Edit Show Bone Index", &SkeletonViewSettings::showBoneIndex};
}

template <class Enum>
FieldValue EnumValueOf(Allocator& allocator, TypeId type, Enum value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Enum;
    field.type = type;
    field.signedInteger = static_cast<int64>(value);
    return field;
}

} // namespace

} // namespace skeleton_view_options_file

using namespace skeleton_view_options_file;

void SkeletonViewOptions::Release() noexcept {
    config_ = nullptr;
    services_ = {};
}

SkeletonViewSettings SkeletonViewOptions::Value() const noexcept {
    const auto* value = config_ != nullptr
                            ? static_cast<const SkeletonViewSettings*>(
                                  config_->FindSettings(GeneratedType<SkeletonViewSettings>::Id()))
                            : nullptr;
    return value != nullptr ? *value : SkeletonViewSettings{};
}

bool SkeletonViewOptions::IsSet(SkeletonViewFlag flag) const noexcept {
    return Value().*FlagFieldOf(flag).member;
}

bool SkeletonViewOptions::CanEdit() const noexcept {
    return config_ != nullptr && services_.settings != nullptr && services_.modules != nullptr;
}

Result<void> SkeletonViewOptions::Toggle(SkeletonViewFlag flag) noexcept {
    const FlagField field = FlagFieldOf(flag);
    FieldValue value(allocator_);
    value.kind = ValueKind::Bool;
    value.boolean = !IsSet(flag);
    return Save(field.name, field.title, value);
}

Result<void> SkeletonViewOptions::SetBoneDrawMode(BoneDrawMode mode) noexcept {
    return Save("boneDrawMode", "Edit Bone Drawing",
                EnumValueOf(allocator_, GeneratedType<BoneDrawMode>::Id(), mode));
}

Result<void> SkeletonViewOptions::SetLocalAxesMode(LocalAxesMode mode) noexcept {
    return Save("localAxesMode", "Edit Local Axes",
                EnumValueOf(allocator_, GeneratedType<LocalAxesMode>::Id(), mode));
}

Result<void> SkeletonViewOptions::Save(StringView field, StringView title,
                                       const FieldValue& value) noexcept {
    auto written =
        CanEdit() ? Write(field, title, value) : Result<void>::Failure(ErrorCode::NotReady);
    if (!written) {
        Log::Warning(LogEditorMesh, "The skeleton view option {Option} could not be saved: {Error}",
                     field, ErrorCodeName(written.Error()));
    }

    return written;
}

Result<void> SkeletonViewOptions::Write(StringView field, StringView title,
                                        const FieldValue& value) noexcept {
    auto editing = services_.settings->EditSection(*config_, *services_.modules,
                                                   GeneratedType<SkeletonViewSettings>::Id());
    if (!editing) {
        return Result<void>::Failure(editing.Error());
    }

    return WriteSettingField(*editing.Value(), GeneratedType<SkeletonViewSettings>::Schema(), field,
                             value, title);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
