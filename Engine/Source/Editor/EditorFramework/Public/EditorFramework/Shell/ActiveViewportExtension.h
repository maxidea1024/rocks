#pragma once

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Rendering/SceneViewCamera.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::render {

struct ViewDesc;

} // namespace rocks::render

namespace rocks::editor {

// 지금 레벨 viewport를 알리는 확장이다(Docs/Design/RocksStrata 43.4.5절 6 — UE
// UEditorEngine::GetActiveViewport). 셸은 끝낼 때 그 그림을 프로젝트 썸네일로 찍고, 조명을 굽는
// 동안 그 카메라에 보이는 물체를 먼저 굽는다(Docs/Design/Ignis 14.20.8절). 레벨 viewport 패널을
// 가진 모듈이 하나 등록한다.
//
// - owner: 등록한 쪽 이름이다(등록을 놓을 때까지 산다 — 모듈 상수).
// - renderTarget: 지금 viewport가 보이는 그림의 렌더 타깃이다. 열린 viewport가 없거나 지금 레벨을
//   아직 그리지 않았으면 NoUiTexture를 돌려준다(내용 없는 타깃으로 앞의 썸네일을 덮지 않는다). 이
//   안에서 등록하거나 토큰을 놓지 않는다.
// - shownCamera: renderTarget의 그림을 본 시점이다(비워도 된다). 조종을 놓은 Tryout 동안에는
//   게임 World를 보는 시점이다. 열린 viewport가 없으면 빈 값을 돌려준다.
// - camera: 지금 viewport의 카메라와 투영, 크기를 채우고 참을 돌려준다. 열린 viewport가 없으면
//   거짓이다. 프레임마다 부를 수 있으므로 viewport의 상태를 바꾸거나 다시 그리게 하지 않는다.
//   없어도 된다.
// - lease: 등록한 모듈의 코드 lease다.
//
// 사용 예(기능 모듈 Startup):
//   auto token = shell->Extensions().RegisterActiveViewport(
//       {.owner = "LevelEditor",
//        .renderTarget = Delegate<ui::UiTextureId()>::CreateRaw(this, &Module::ActiveTarget),
//        .camera = Delegate<Optional<SceneViewCamera>()>::CreateRaw(this, &Module::ActiveCamera),
//        .lease = context.Lease()});
struct ActiveViewportExtension {
    StringView owner{};
    Delegate<ui::UiTextureId()> renderTarget{};
    Delegate<Optional<SceneViewCamera>()> shownCamera{};
    Delegate<bool(render::ViewDesc&)> camera{};
    ModuleLease lease{};
};

} // namespace rocks::editor
