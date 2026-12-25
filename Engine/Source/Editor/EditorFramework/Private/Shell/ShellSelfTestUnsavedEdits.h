#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class ShellAssetEditors;
class ShellAssets;
class ShellSceneRendering;

// 저장하지 않은 변경이 화면에 보이는지 보는 셸 self-test다(Docs/Design/RocksStrata 50.6절,
// self-test 프로젝트에서만). 빨간 시험 머티리얼을 /Game에 복사해 머티리얼 편집기로 열고, 방출 색의
// 연결을 파란 노드로 옮긴다. 저장하지 않아도 미리보기가 파랗게 되고, undo하면 다시 빨갛게 되어야
// 한다. 그 머티리얼을 쓰는 큐브의 메시 창은 Apply를 누르기 전까지 빨갛고, 누른 뒤에는 undo해도
// 파랗다(MaterialEditor 12.4절). 그동안 파일은 그대로다. 화면을 UnsavedEditBefore.ppm·
// UnsavedEditShown.ppm·MaterialApplyBefore.ppm·MaterialApplyAfter.ppm에 쓴다. 실패한 검사마다 Error
// 로그를 남기고 거짓이다. 끝나면 창이 닫혀 있다.
bool RunUnsavedEditsSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                             AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                             const ShellSceneRendering& scenes) noexcept;

} // namespace rocks::editor
