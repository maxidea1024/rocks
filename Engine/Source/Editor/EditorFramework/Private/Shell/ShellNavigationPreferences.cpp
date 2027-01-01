#include "ShellNavigationPreferences.h"

#include <Config/ConfigContext.h>
#include <EditorBackend/Navigation/NavigationBuildUserSettings.generated.h>

namespace rocks::editor {

namespace ShellNavigationPreferences_cpp {

namespace {

constexpr StringView UpdateAutomaticallyTarget = "Editor.NavigationBuild.updateAutomatically";

} // namespace

} // namespace ShellNavigationPreferences_cpp

void ShellNavigationPreferences::Attach(config::ConfigContext& settings,
                                        platform::FileSystem& files) noexcept {
    (void)writer_.Attach(settings, files, GeneratedType<NavigationBuildUserSettings>::Id());
}

const NavigationBuildUserSettings& ShellNavigationPreferences::Values() const noexcept {
    if (usesOwn_) {
        return own_;
    }

    const void* found =
        settings_ == nullptr
            ? nullptr
            : settings_->FindSettings(GeneratedType<NavigationBuildUserSettings>::Id());
    return found == nullptr ? own_ : *static_cast<const NavigationBuildUserSettings*>(found);
}

void ShellNavigationPreferences::SetUpdatesAutomatically(bool updates) noexcept {
    using namespace ShellNavigationPreferences_cpp;
    if (updates == UpdatesAutomatically()) {
        return;
    }

    if (writer_.IsAttached()) {
        // 파일에 적지 못해도 문맥의 값은 바뀌었을 수 있다. 실패는 writer_가 로그에 남긴다.
        (void)writer_.Write(UpdateAutomaticallyTarget,
                            updates ? StringView("true") : StringView("false"));
        return;
    }

    own_ = Values();
    own_.updateAutomatically = updates;
    usesOwn_ = true;
}

} // namespace rocks::editor
