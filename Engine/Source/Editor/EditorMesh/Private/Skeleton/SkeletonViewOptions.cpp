#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonViewOptions.h"

#include "../EditorMeshLog.h"
#include "../SettingFieldWrite.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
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
    case SkeletonViewFlag::ShowBoneIndex:
        break;
    }

    return {"showBoneIndex", "Edit Show Bone Index", &SkeletonViewSettings::showBoneIndex};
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
    auto written =
        CanEdit() ? Write(flag, !IsSet(flag)) : Result<void>::Failure(ErrorCode::NotReady);
    if (!written) {
        Log::Warning(LogEditorMesh, "The skeleton view option {Option} could not be saved: {Error}",
                     FlagFieldOf(flag).name, ErrorCodeName(written.Error()));
    }

    return written;
}

Result<void> SkeletonViewOptions::Write(SkeletonViewFlag flag, bool value) noexcept {
    auto editing = services_.settings->EditSection(*config_, *services_.modules,
                                                   GeneratedType<SkeletonViewSettings>::Id());
    if (!editing) {
        return Result<void>::Failure(editing.Error());
    }

    const FlagField field = FlagFieldOf(flag);
    FieldValue next(allocator_);
    next.kind = ValueKind::Bool;
    next.boolean = value;
    return WriteSettingField(*editing.Value(), GeneratedType<SkeletonViewSettings>::Schema(),
                             field.name, next, field.title);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
