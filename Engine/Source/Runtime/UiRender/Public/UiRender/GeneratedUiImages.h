#pragma once

#include <UiRender/VectorImageAtlas.h>

namespace rocks::ui {

// 엔진 UI 부품이 쓰는 생성 이미지(Docs/Design/UiToolkit 25.2절 — 지금은 색상환)를 atlas에 모두
// 등록하고 그 수를 돌려준다. 아이콘 폴더를 등록하는 앱이 함께 부른다. 등록 실패는 그 오류다.
//
// 사용 예:
//   auto icons = atlas.RegisterDirectory(files, root);
//   auto generated = RegisterGeneratedUiImages(atlas);
ROCKS_UIRENDER_API Result<usize> RegisterGeneratedUiImages(VectorImageAtlas& atlas) noexcept;

} // namespace rocks::ui
