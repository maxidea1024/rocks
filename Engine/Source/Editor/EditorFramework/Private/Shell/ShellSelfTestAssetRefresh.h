#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class ShellAssetEditors;
class ShellAssets;
class ShellExtensions;
class ShellSceneRendering;

// 저장한 에셋이 화면에 다시 보이는지 보는 셸 self-test다(Docs/Design/RocksStrata 49.7절 — AP3a4,
// self-test 프로젝트에서만). 엔진 큐브를 /Game에 복사해 정적 메시 편집기로 열고, 첫 머티리얼 칸을
// 다른 엔진 머티리얼로 바꿔 창의 Save 명령으로 저장한다. 다시 로드하지 않아도 미리보기가 새
// 머티리얼로 바뀌어야 하고, 그 사이 모든 프레임의 바뀌는 픽셀이 옛 색과 새 색 사이여야 한다(물체가
// 사라지거나 기본 머티리얼로 보이는 프레임이 없다 — STD311). 앞뒤 화면을 AssetRefreshBefore.ppm·
// AssetRefreshAfter.ppm에 쓴다. 실패한 검사마다 Error 로그를 남기고 거짓이다. 끝나면 창이 닫혀
// 있다.
bool RunAssetRefreshSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                             AssetKindRegistry& kinds, ShellAssetEditors& assetEditors,
                             const ShellExtensions& extensions,
                             const ShellSceneRendering& scenes) noexcept;

} // namespace rocks::editor
