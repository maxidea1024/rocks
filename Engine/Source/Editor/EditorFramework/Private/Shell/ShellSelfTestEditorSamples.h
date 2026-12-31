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
class ShellSelfTestPlan;

// 메시가 있어야 볼 것이 있는 편집기 창의 셸 self-test다(Docs/Design/AnimationGraph 24.9절 —
// self-test 프로젝트에서만). 편집기마다 mesh로 에셋을 만들어(AssetEditorDesc::makeSample) 열고,
// 창의 검사가 내용을 채워 재생한 뒤, Save 명령으로 저장하고 파일에서 다시 열어 본다. 장면 연결이
// 메시를 읽을 준비가 되어 있어야 한다. plan이 고른 편집기만 본다(16.15절). 실패한 검사마다 Error
// 로그를 남기고 거짓이다. 하나가 실패해도 나머지를 본다. 끝나면 창이 모두 닫혀 있다.
bool RunEditorSampleSelfTests(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                              AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                              const ShellExtensions& extensions, AssetId mesh,
                              ShellSelfTestPlan& plan) noexcept;

} // namespace rocks::editor
