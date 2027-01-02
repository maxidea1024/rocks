#include <EditorFramework/Settings/UserSettingsWriter.h>

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>

namespace rocks::editor {

Result<const void*> UserSettingsWriter::Attach(config::ConfigContext& config,
                                               platform::FileSystem& files, TypeId type) noexcept {
    if (config_ != nullptr && (config_ != &config || files_ != &files)) {
        Log::Error(category_,
                   "The {Subject} settings are already attached to another settings context",
                   subject_);
        return Result<const void*>::Failure(ErrorCode::InvalidArgument);
    }

    const void* value = config.FindSettings(type);
    if (value == nullptr) {
        Log::Warning(category_,
                     "The {Subject} settings are not registered in the settings context; changes "
                     "are kept in memory only",
                     subject_);
        return Result<const void*>::Failure(ErrorCode::NotFound);
    }

    config_ = &config;
    files_ = &files;
    return Result<const void*>::Success(value);
}

void UserSettingsWriter::Detach() noexcept {
    config_ = nullptr;
    files_ = nullptr;
}

Result<void> UserSettingsWriter::Write(StringView target, StringView value) noexcept {
    const UserSettingValue single{target, value};
    return Write(Span<const UserSettingValue>(&single, 1));
}

Result<void> UserSettingsWriter::Write(Span<const UserSettingValue> values) noexcept {
    const Result<void> applied = Apply(values);
    return applied ? Save() : Result<void>::Failure(applied.Error());
}

Result<void> UserSettingsWriter::Apply(StringView target, StringView value) noexcept {
    const UserSettingValue single{target, value};
    return Apply(Span<const UserSettingValue>(&single, 1));
}

Result<void> UserSettingsWriter::Apply(Span<const UserSettingValue> values) noexcept {
    if (config_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize from = config_->Diagnostics().Count();
    Result<void> applied = Result<void>::Success();
    StringView target;
    for (const UserSettingValue& entry : values) {
        target = entry.target;
        applied = config::SetUserValue(*config_, entry.target, entry.value);
        if (!applied) {
            break;
        }
    }

    if (applied) {
        applied = config_->Sync();
    }

    if (!applied) {
        // 층 입력이 거부된 이유다.
        const config::ConfigDiagnostics& diagnostics = config_->Diagnostics();
        for (usize index = from; index < diagnostics.Count(); ++index) {
            const config::ConfigDiagnostic item = diagnostics.Get(index);
            if (item.severity == config::ConfigSeverity::Error) {
                Log::Error(category_, "The {Subject} settings: {Path} {Message}", subject_,
                           item.path, item.message);
            }
        }

        Log::Error(category_, "The {Subject} setting {Setting} could not be changed ({Error})",
                   subject_, target, ErrorCodeName(applied.Error()));
    }

    return applied;
}

Result<void> UserSettingsWriter::Save() noexcept {
    if (config_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto saved = config::SaveUserConfig(*config_, *files_);
    if (saved) {
        return Result<void>::Success();
    }

    // 사용자 층 폴더가 없는 실행(봉인·프로젝트 없음)은 저장할 곳이 없다 — 메모리 값만 두고 한 번
    // 알린다.
    if (saved.Error() == ErrorCode::Unsupported) {
        if (!unsavedNoted_) {
            Log::Info(category_,
                      "There is no user settings folder; the {Subject} settings are kept until "
                      "Rocks Strata exits",
                      subject_);
            unsavedNoted_ = true;
        }

        return Result<void>::Success();
    }

    Log::Error(category_, "The {Subject} settings could not be saved ({Error})", subject_,
               ErrorCodeName(saved.Error()));
    return Result<void>::Failure(saved.Error());
}

} // namespace rocks::editor
