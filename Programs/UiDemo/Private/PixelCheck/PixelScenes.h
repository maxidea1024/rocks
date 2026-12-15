#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>

// 픽셀 비교 장면 표다(Docs/Design/UiToolkit 49.4절 UO3a — UV6). 장면마다 이름(기준 이미지 파일
// 이름 `<이름>.png`), 고정 크기, 요소 트리를 만드는 함수가 있다. 장면은 시계·입력·글꼴 상태에
// 기대지 않게 만든다(같은 장치에서 실행마다 같은 화소).
namespace rocks::ui {

class PixelMask;

// 장면 트리를 만든다. 실패는 할당·요소 설정 오류다.
using PixelSceneBuild = Result<SharedPtr<Element>> (*)(Allocator& allocator) noexcept;
// 장면이 그려도 되는 영역을 mask(장면 크기로 비운 마스크)에 채운다(49.4절 UO3b clip 누수 셈).
using PixelSceneMask = Result<void> (*)(PixelMask& mask) noexcept;

struct PixelScene {
    StringView name;
    uint32 width = 0;
    uint32 height = 0;
    PixelSceneBuild build = nullptr;
    // 허용 영역이다(없으면 누수를 세지 않는다).
    PixelSceneMask mask = nullptr;
    // 거짓이면 보관 표면을 기록하지 않는다(OffscreenLayer가 자식을 바로 그리는 경로).
    bool recordSurfaces = true;
};

// 모든 장면이다(정적 표 — 프로세스 수명). 이름은 서로 다르다.
Span<const PixelScene> PixelScenes() noexcept;

} // namespace rocks::ui
