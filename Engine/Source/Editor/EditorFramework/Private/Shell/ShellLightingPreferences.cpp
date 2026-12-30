#include "ShellLightingPreferences.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Lighting/LightingBuildUserSettings.generated.h>
#include <EditorFramework/EditorFrameworkLog.h>

namespace rocks::editor {

namespace ShellLightingPreferences_cpp {

namespace {

constexpr StringView LayerTag = "lighting-build";
constexpr StringView LayerBranch = "Editor";
constexpr StringView LayerSource = "<LightingBuild>";
constexpr usize LayerTextBytes = 128;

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

Result<void> WriteLayer(config::ConfigContext& settings, StringView text) noexcept {
    if (auto replaced = settings.ReplaceLayerText(config::ConfigLayer::User, LayerTag, LayerBranch,
                                                  LayerSource, text);
        !replaced) {
        return Result<void>::Failure(replaced.Error());
    }

    auto synced = settings.Sync();
    return synced ? Result<void>::Success() : Result<void>::Failure(synced.Error());
}

} // namespace

} // namespace ShellLightingPreferences_cpp

ShellLightingPreferences::ShellLightingPreferences(Allocator& allocator,
                                                   config::ConfigContext* settings,
                                                   platform::FileSystem* files) noexcept
    : allocator_(allocator), settings_(settings), files_(files) {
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

    if (&Values() == &own_) {
        own_.quality = quality;
        return;
    }

    StringBuilder<LayerTextBytes> text(allocator_);
    Result<void> written =
        text.TryAppendFormat(R"({{"LightingBuild":{{"quality":"{}"}}}})", QualityToken(quality));
    if (written) {
        written = WriteLayer(*settings_, text.View());
    }

    if (written && files_ != nullptr) {
        auto saved = config::SaveUserConfig(*settings_, *files_);
        // 사용자 폴더가 없는 실행에서는 끝날 때까지만 간직한다.
        if (!saved && saved.Error() != ErrorCode::Unsupported) {
            written = Result<void>::Failure(saved.Error());
        }
    }

    if (!written) {
        Log::Warning(LogEditorFramework, "The lighting quality could not be saved ({Error})",
                     ErrorCodeName(written.Error()));
    }
}

} // namespace rocks::editor
