#pragma once

#include <Core/Math/Vector3.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::editor {

// 셸 장면 렌더 시험 프레임이다(Docs/Design/RocksStrata 37.10절 2 — self-test 전용 입구). 기하 없는
// 안개 장면 하나를 view 하나로 target 전체에 그린다(하늘 픽셀이 안개 색이다 — 렌더 41.6c절 시험
// 장면).
//
// 사용 예:
//   scenes.SubmitTestFrame({.target = target, .fogColor = Vec3d(0.6, 0.1, 0.1)});
//   windows.Step();   // 그리기 앞 갱신이 보낸다
struct ShellSceneTestFrame {
    // ShellSceneRendering::CreateRenderTarget이 준 렌더 타깃이다.
    ui::UiTextureId target{};
    // 안개 inscattering 색(선형)이다.
    Vec3d fogColor{};
};

} // namespace rocks::editor
