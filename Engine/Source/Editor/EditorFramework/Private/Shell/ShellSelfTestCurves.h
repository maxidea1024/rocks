#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class ShellAssetEditors;
class ShellAssets;

// 디테일의 곡선 값 칸을 실제 에셋 창에서 보는 셸 self-test다(Docs/Design/RocksStrata 29.8 세부
// ST6d23, self-test 프로젝트에서만). 사용자 곡선을 쓰는 감쇠 에셋을 /Game에 만들어 열고, 칸에 키
// 셋을 넣어 CurveValueCell.ppm에 쓴다. 칸을 두 번 눌러 떨어진 창을 열고 CurveValueWindow.ppm에
// 쓴다. 실패한 검사마다 Error 로그를 남기고 거짓이다. 끝나면 두 창이 닫혀 있고 저장하지 않는다.
bool RunCurveCellSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                          AssetKindRegistry& kinds, ShellAssetEditors& assetEditors) noexcept;

} // namespace rocks::editor
