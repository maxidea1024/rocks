#include "InspectorLog.h"
#include "InspectorPreferencesUse.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorUserSettings.generated.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

// Inspector 설정의 branch다(InspectorUserSettings의 Settings 지정자와 같다).
constexpr StringView InspectorPreferencesBranch = "Editor";
// 사용자 층 입력의 출처 이름이다(진단·출처 스택에 보인다).
constexpr StringView InspectorPreferencesSourceName = "<Inspector>";
// 배율 잠금 사용자 층 입력이다(섹션·필드는 InspectorUserSettings의 도구 이름).
constexpr StringView InspectorPreserveScaleRatioOn = R"({"Inspector":{"preserveScaleRatio":true}})";
constexpr StringView InspectorPreserveScaleRatioOff =
    R"({"Inspector":{"preserveScaleRatio":false}})";
// 컴포넌트 트리 비율 입력의 버퍼 크기다(섹션·필드 이름과 가장 긴 float 글자가 들어간다).
constexpr usize ComponentTreeRatioTextBytes = 128;

// from 뒤에 쌓인 Error 진단을 남긴다(층 입력 거부 이유).
void ReportPreferencesDiagnostics(config::ConfigContext& config, usize from) noexcept {
    const config::ConfigDiagnostics& diagnostics = config.Diagnostics();
    for (usize index = from; index < diagnostics.Count(); ++index) {
        const config::ConfigDiagnostic item = diagnostics.Get(index);
        if (item.severity == config::ConfigSeverity::Error) {
            Log::Error(LogInspector, "Inspector settings: {Path} {Message}", item.path,
                       item.message);
        }
    }
}

} // namespace

InspectorPreferences::~InspectorPreferences() noexcept {
    if (attachCount_ != 0) {
        platform::Fatal("InspectorPreferences destroyed while a settings context is attached");
    }
}

const InspectorUserSettings& InspectorPreferences::Values() const noexcept {
    return attached_ != nullptr ? *attached_ : own_;
}

Result<void> InspectorPreferences::SetPreserveScaleRatio(bool preserve) noexcept {
    if (config_ == nullptr) {
        own_.preserveScaleRatio = preserve;
        return Result<void>::Success();
    }

    return WriteUserLayer(preserve ? InspectorPreserveScaleRatioOn
                                   : InspectorPreserveScaleRatioOff);
}

Result<void> InspectorPreferences::SetComponentTreeRatio(float ratio) noexcept {
    if (!math::IsFinite(ratio)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (config_ == nullptr) {
        own_.componentTreeRatio = ratio;
        return Result<void>::Success();
    }

    char bytes[ComponentTreeRatioTextBytes];
    FixedStringBuilder text{Span<char>(bytes)};
    if (auto written =
            text.TryAppendFormat("{{\"Inspector\":{{\"componentTreeRatio\":{}}}}}", ratio);
        !written) {
        return written;
    }

    return WriteUserLayer(text.View());
}

Result<void> InspectorPreferences::WriteUserLayer(StringView text) noexcept {
    const usize from = config_->Diagnostics().Count();
    if (auto added =
            config_->AddLayerText(config::ConfigLayer::User, config::UserChangeTag,
                                  InspectorPreferencesBranch, InspectorPreferencesSourceName, text);
        !added) {
        ReportPreferencesDiagnostics(*config_, from);
        Log::Error(LogInspector, "The Inspector setting could not be written ({Error})",
                   ErrorCodeName(added.Error()));
        return added;
    }

    if (auto synced = config_->Sync(); !synced) {
        ReportPreferencesDiagnostics(*config_, from);
        Log::Error(LogInspector, "The Inspector setting could not be applied ({Error})",
                   ErrorCodeName(synced.Error()));
        return synced;
    }

    if (auto saved = config::SaveUserConfig(*config_, *files_); !saved) {
        // 사용자 층 폴더가 없는 실행(봉인·프로젝트 없음)은 저장할 곳이 없다 — 메모리 값만 두고 한
        // 번 알린다(설정 화면도 이 상태를 읽기 전용으로 다룬다).
        if (saved.Error() == ErrorCode::Unsupported) {
            if (!unsavedNoted_) {
                Log::Info(LogInspector, "There is no user settings folder; Inspector settings "
                                        "are kept until Rocks Strata exits");
                unsavedNoted_ = true;
            }

            return Result<void>::Success();
        }

        Log::Error(LogInspector, "The Inspector setting could not be saved ({Error})",
                   ErrorCodeName(saved.Error()));
        return Result<void>::Failure(saved.Error());
    }

    return Result<void>::Success();
}

Result<void> InspectorPreferences::Attach(config::ConfigContext& config,
                                          platform::FileSystem& files) noexcept {
    if (config_ != nullptr) {
        if (config_ != &config || files_ != &files) {
            Log::Error(LogInspector,
                       "The Inspector settings are already attached to another settings context");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ++attachCount_;
        return Result<void>::Success();
    }

    const void* value = config.FindSettings(GeneratedType<InspectorUserSettings>::Id());
    if (value == nullptr) {
        Log::Warning(LogInspector, "The Inspector settings are not registered in the settings "
                                   "context; changes are kept in memory only");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    config_ = &config;
    files_ = &files;
    attached_ = static_cast<const InspectorUserSettings*>(value);
    attachCount_ = 1;
    return Result<void>::Success();
}

void InspectorPreferences::Release() noexcept {
    if (attachCount_ == 0) {
        platform::Fatal("InspectorPreferences::Release called without a matching Attach");
    }

    if (--attachCount_ != 0) {
        return;
    }

    own_ = *attached_;
    config_ = nullptr;
    files_ = nullptr;
    attached_ = nullptr;
}

void InspectorPreferencesUse::Attach(InspectorPreferences& preferences,
                                     config::ConfigContext* settings) noexcept {
    Reset();
    if (settings == nullptr) {
        return;
    }

    if (preferences.Attach(*settings, platform::PhysicalFileSystem())) {
        preferences_ = &preferences;
    }
}

} // namespace rocks::editor
