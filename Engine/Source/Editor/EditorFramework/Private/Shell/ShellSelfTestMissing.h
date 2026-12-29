#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class ShellAssetEditors;
class ShellAssets;
class ShellMissingReferences;

// 끊긴 참조의 저장 물음을 실제 에셋 창에서 보는 셸 self-test다(Docs/Design/RocksStrata 60장,
// self-test 프로젝트에서만). 사운드 분류 셋과 버스 하나를 /Game에 만들고, 참조되는 둘을 강제로 지운
// 뒤 남은 분류를 창으로 열어 Save 명령을 누른다. 지운 둘이 한 물음에 나와야 하고, 화면을
// MissingReferences.ppm에 쓴다. Cancel은 dirty로 두고, Remove and Save는 저장한다. 실패한 검사마다
// Error 로그를 남기고 거짓이다. 끝나면 창이 닫혀 있다.
bool RunMissingReferencesSelfTest(Allocator& allocator, ui::UiWindowSet& windows,
                                  ShellAssets& assets, AssetKindRegistry& kinds,
                                  ShellAssetEditors& assetEditors,
                                  ShellMissingReferences& missing) noexcept;

} // namespace rocks::editor
