#include "EditorAudioPreferencesTestSupport.h"

#include <Base/Compiler.h>
#include <EditorAudio/EditorAudio.module.generated.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_audio_preferences_test {

Result<void> RegisterEditorAudioTypes(ModuleRegistration& modules) noexcept {
    return generated::EditorAudio::RegisterModuleTypes(modules);
}

} // namespace rocks::editor_audio_preferences_test

#endif // ROCKS_WITH_EDITOR_DATA
