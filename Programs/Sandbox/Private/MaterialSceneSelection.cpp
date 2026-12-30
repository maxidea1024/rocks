#include "MaterialSceneSelection.h"

using namespace rocks;

namespace sandbox {

namespace {

StringView selectedScenes;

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

} // namespace sandbox
