#include "MaterialSceneSelection.h"

#include <Core/Diagnostics/Log.h>

using namespace rocks;

namespace sandbox {

namespace {

inline constexpr LogCategory LogSandboxSelfTest{"Sandbox.SelfTest"};

StringView selectedScenes;
StringView currentScene;

} // namespace

bool SelectMaterialScenes(StringView names) noexcept {
    for (usize index = 0; index < names.ByteCount(); ++index) {
        const char letter = names.Data()[index];
        if (letter != ',' && (letter < 'A' || letter > 'Z')) {
            return false;
        }
    }

    if (names.ByteCount() == 0) {
        return false;
    }

    selectedScenes = names;
    return true;
}

bool SelectsMaterialScenes() noexcept {
    return selectedScenes.ByteCount() != 0;
}

bool RendererChecksSelected() noexcept {
    return MaterialSceneSelected("CHECKS");
}

bool MaterialSceneSelected(StringView name) noexcept {
    if (!SelectsMaterialScenes()) {
        return true;
    }

    usize begin = 0;
    for (usize index = 0; index <= selectedScenes.ByteCount(); ++index) {
        if (index != selectedScenes.ByteCount() && selectedScenes.Data()[index] != ',') {
            continue;
        }

        if (StringView(selectedScenes.Data() + begin, index - begin) == name) {
            return true;
        }

        begin = index + 1;
    }

    return false;
}

bool BeginMaterialScene(StringView name) noexcept {
    const bool isSelected = MaterialSceneSelected(name);
    if (isSelected) {
        currentScene = name;
        Log::Info(LogSandboxSelfTest, "Self-test scene {Scene} begins", name);
    }

    return isSelected;
}

StringView CurrentMaterialScene() noexcept {
    return currentScene;
}

void BeginMaterialSceneItem(StringView scene, StringView item) noexcept {
    Log::Info(LogSandboxSelfTest, "Self-test scene {Scene} begins: {Item}", scene, item);
}

} // namespace sandbox
