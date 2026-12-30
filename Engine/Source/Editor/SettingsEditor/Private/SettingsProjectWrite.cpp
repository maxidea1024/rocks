#include "SettingsProjectWrite.h"

#include "SettingsContainer.h"
#include "SettingsEditorLog.h"
#include "SettingsTarget.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

bool CanWriteProjectSettingsLayer(const config::ConfigContext& config) noexcept {
    return !config.ProjectDirectory().IsEmpty();
}

Result<ProjectSettingWrite> WriteProjectSettingField(Allocator& allocator,
                                                     config::ConfigContext& config,
                                                     platform::FileSystem& files, TypeId type,
                                                     StringView field,
                                                     StringView jsonValue) noexcept {
    if (field.IsEmpty() || jsonValue.IsEmpty()) {
        return Result<ProjectSettingWrite>::Failure(ErrorCode::InvalidArgument);
    }

    Array<config::SettingsTypeInfo> infos(allocator);
    if (auto listed = config.GetSettingsTypes(infos); !listed) {
        return Result<ProjectSettingWrite>::Failure(listed.Error());
    }

    const config::SettingsTypeInfo* found = nullptr;
    for (const config::SettingsTypeInfo& info : infos) {
        if (info.type == type) {
            found = &info;
            break;
        }
    }

    if (found == nullptr) {
        return Result<ProjectSettingWrite>::Failure(ErrorCode::NotFound);
    }

    // Editor branch는 사용자 층이다(설정 화면 편집 길 — 31장 STD128).
    if (found->branch == SettingsEditorBranch) {
        return Result<ProjectSettingWrite>::Failure(ErrorCode::InvalidArgument);
    }

    SettingsTarget target(allocator, config, files);
    if (auto prepared = target.Prepare(); !prepared) {
        return Result<ProjectSettingWrite>::Failure(prepared.Error());
    }

    if (!target.CanWrite(SettingsContainer::ProjectSettings)) {
        return Result<ProjectSettingWrite>::Failure(ErrorCode::PermissionDenied);
    }

    const SettingsFieldText fields[] = {{.field = field, .value = jsonValue}};
    auto written =
        target.Write(SettingsContainer::ProjectSettings, found->branch, found->section, fields);
    if (!written) {
        return Result<ProjectSettingWrite>::Failure(written.Error());
    }

    // Sync의 WeakWrite 수는 층 글자 전체를 다시 읽어 다른 가린 멤버까지 세고, 글자가 그대로면
    // Sync 없이 0이다. 이 필드가 가려졌는지는 늘 출처 스택 맨 위가 프로젝트 층보다 강한지로
    // 본다(설정 세션과 같은 판정 — 세부 16).
    Array<config::ConfigSourceRef> sources(allocator);
    if (auto listed = config.GetSources(found->branch, found->section, field, sources); !listed) {
        Log::Warning(
            LogSettingsEditor,
            "The settings layers of {Field} could not be listed after the write ({Error}); "
            "it is reported as overridden",
            field, ErrorCodeName(listed.Error()));
        return Result<ProjectSettingWrite>::Success(ProjectSettingWrite{.shadowed = true});
    }

    const bool shadowed =
        !sources.IsEmpty() && sources[sources.Size() - 1].layer > config::ConfigLayer::Project;
    return Result<ProjectSettingWrite>::Success(ProjectSettingWrite{.shadowed = shadowed});
}

} // namespace rocks::editor
