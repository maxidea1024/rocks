#include "ShellLightingPreferences.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Lighting/LightingBuildUserSettings.generated.h>
#include <EditorFramework/EditorFrameworkLog.h>

namespace rocks::editor {

namespace ShellLightingPreferences_cpp {

namespace {

constexpr StringView QualityTarget = "Editor.LightingBuild.quality";
constexpr StringView ShowPreviewTarget = "Editor.LightingBuild.showPreview";
constexpr StringView FollowEditsTarget = "Editor.LightingBuild.followEdits";
constexpr StringView ShowProgressBarsTarget = "Editor.LightingBuild.showProgressBars";

// 설정 파일에 쓰는 이름이다(LightBakeQuality의 열거자 이름).
StringView QualityToken(LightBakeQuality quality) noexcept {
    switch (quality) {
    case LightBakeQuality::Preview:
        return "Preview";
    case LightBakeQuality::Medium:
        return "Medium";
    case LightBakeQuality::High:
        return "High";
    case LightBakeQuality::Production:
        return "Production";
    }

    return "Preview";
}

StringView BoolToken(bool value) noexcept {
    return value ? StringView("true") : StringView("false");
}

} // namespace

} // namespace ShellLightingPreferences_cpp

ShellLightingPreferences::ShellLightingPreferences(config::ConfigContext* settings,
                                                   platform::FileSystem* files) noexcept
    : settings_(settings), files_(files) {
}

const LightingBuildUserSettings& ShellLightingPreferences::Values() const noexcept {
    const void* found =
        settings_ == nullptr
            ? nullptr
            : settings_->FindSettings(GeneratedType<LightingBuildUserSettings>::Id());
    return found == nullptr ? own_ : *static_cast<const LightingBuildUserSettings*>(found);
}

void ShellLightingPreferences::SetQuality(LightBakeQuality quality) noexcept {
    using namespace ShellLightingPreferences_cpp;
    if (quality == Quality()) {
        return;
    }

    if (UsesContext()) {
        Store(QualityTarget, QualityToken(quality));
    } else {
        own_.quality = quality;
    }
}

void ShellLightingPreferences::SetShowsPreview(bool shows) noexcept {
    using namespace ShellLightingPreferences_cpp;
    if (shows == ShowsPreview()) {
        return;
    }

    if (UsesContext()) {
        Store(ShowPreviewTarget, BoolToken(shows));
    } else {
        own_.showPreview = shows;
    }
}

void ShellLightingPreferences::SetFollowsEdits(bool follows) noexcept {
    using namespace ShellLightingPreferences_cpp;
    if (follows == FollowsEdits()) {
        return;
    }

    if (UsesContext()) {
        Store(FollowEditsTarget, BoolToken(follows));
    } else {
        own_.followEdits = follows;
    }
}

void ShellLightingPreferences::SetShowsProgressBars(bool shows) noexcept {
    using namespace ShellLightingPreferences_cpp;
    if (shows == ShowsProgressBars()) {
        return;
    }

    if (UsesContext()) {
        Store(ShowProgressBarsTarget, BoolToken(shows));
    } else {
        own_.showProgressBars = shows;
    }
}

void ShellLightingPreferences::Store(StringView target, StringView value) noexcept {
    Result<void> written = config::SetUserValue(*settings_, target, value);
    if (written) {
        written = settings_->Sync();
    }

    if (written && files_ != nullptr) {
        auto saved = config::SaveUserConfig(*settings_, *files_);
        // 사용자 폴더가 없는 실행에서는 끝날 때까지만 간직한다.
        if (!saved && saved.Error() != ErrorCode::Unsupported) {
            written = Result<void>::Failure(saved.Error());
        }
    }

    if (!written) {
        Log::Warning(LogEditorFramework, "The setting {Setting} could not be saved ({Error})",
                     target, ErrorCodeName(written.Error()));
    }
}

} // namespace rocks::editor
