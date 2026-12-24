#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorAudioUserSetting.h"

#include "EditorAudioLog.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

// 저장할 폴더가 없음을 이미 알렸다(프로세스에 한 번이면 된다).
bool unsavedNoted = false;

} // namespace

bool SaveEditorAudioSetting(const ShellExtensions& extensions, StringView target,
                            StringView value) noexcept {
    config::ConfigContext& config = *extensions.EngineContext().settings;
    Result<void> set = config::SetUserValue(config, target, value);
    if (set) {
        set = config.Sync();
    }

    if (!set) {
        Log::Error(LogEditorAudio,
                   "The audio editor setting {Setting} could not be changed ({Error})", target,
                   ErrorCodeName(set.Error()));
        return false;
    }

    auto saved = config::SaveUserConfig(config, platform::PhysicalFileSystem());
    if (saved) {
        return true;
    }

    if (saved.Error() != ErrorCode::Unsupported) {
        Log::Error(LogEditorAudio,
                   "The audio editor setting {Setting} could not be saved ({Error})", target,
                   ErrorCodeName(saved.Error()));
    } else if (!unsavedNoted) {
        Log::Info(LogEditorAudio, "There is no user settings folder; audio editor settings are "
                                  "kept until Rocks Strata exits");
        unsavedNoted = true;
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
