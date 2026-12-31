#pragma once

#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class ShellAssetEditors;
class ShellAssets;
class ShellExtensions;

// 애니메이션 그래프 창의 셸 self-test다(Docs/Design/AnimationGraph 24.9절 — self-test
// 프로젝트에서만). mesh의 스켈레톤으로 그래프를 만들어 열고, 창의 검사가 상태 기계를 만들어 재생한
// 뒤, Save 명령으로 저장하고 파일에서 다시 열어 본다. 장면 연결이 메시를 읽을 준비가 되어 있어야
// 한다. 실패한 검사마다 Error 로그를 남기고 거짓이다. 끝나면 창이 닫혀 있다.
bool RunAnimationGraphSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                               AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                               const ShellExtensions& extensions, AssetId mesh) noexcept;

} // namespace rocks::editor
