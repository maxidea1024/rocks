#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 등록된 메시 도구 하나의 보기다(MeshToolRegistry::At). 글은 늘 null이 아니고, 등록이 살아 있는
// 동안 유효하다.
struct MeshToolItem {
    StringView id{};
    const Text* displayName = nullptr;
    const Text* toolTip = nullptr;
    ui::VectorImageKey icon{};
    StringView group{};
};

} // namespace rocks::editor
