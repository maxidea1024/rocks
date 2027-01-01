#pragma once

#include <EditorFramework/Rendering/SceneViewCamera.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::editor {

// Tryout 게임 화면이 지금 보이는 그림이다(Docs/Design/RocksStrata 53.3절). 다음 셸 프레임까지
// 유효하다.
struct TryoutShownView {
    // 게임 장면의 렌더 타깃이다(ShellSceneRendering이 만든 것).
    ui::UiTextureId scene{};
    // 장면 위에 겹치는 게임 UI다(UI 렌더러의 렌더 타깃, 미리 곱한 알파). 없으면 빈 id다.
    ui::UiTextureId ui{};
    SceneViewCamera camera{};
};

} // namespace rocks::editor
