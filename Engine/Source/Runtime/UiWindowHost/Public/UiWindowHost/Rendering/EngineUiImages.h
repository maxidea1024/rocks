#pragma once

#include <Core/Result.h>
#include <UiRender/VectorImageAtlas.h>

namespace rocks::ui {

// 엔진 공용 UI 그림을 atlas에 등록한다(Docs/Design/UiToolkit 17장·25.2절): 엔진 폴더
// Content/Ui/Icons 아래의 SVG(창 버튼·독·도구 부품 아이콘)와 화소를 계산하는 엔진 그림(색상환 등 —
// RegisterGeneratedUiImages). 창 테두리와 도구 부품이 이 그림을 쓰므로 창을 그리기 전에 부른다.
// 앱 전용 그림은 호출자가 따로 등록한다. 등록한 그림 수를 돌려준다. 오류: 엔진 폴더를 찾지
// 못하면 NotFound, 경로가 상한을 넘으면 Overflow, 폴더 읽기·그림 오류는 그 오류(원인은 Warning).
//
// 사용 예:
//   VectorImageAtlas icons(allocator, renderer);
//   auto registered = RegisterEngineUiImages(icons);
//   if (!registered) { return registered.Error(); }
ROCKS_UIWINDOWHOST_API Result<usize> RegisterEngineUiImages(VectorImageAtlas& atlas) noexcept;

} // namespace rocks::ui
