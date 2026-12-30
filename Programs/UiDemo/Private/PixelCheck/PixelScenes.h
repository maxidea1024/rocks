#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>

// 픽셀 비교 장면 표다(Docs/Design/UiToolkit 49.4절 UO3a — UV6). 장면마다 이름(기준 이미지 파일
// 이름 `<이름>.png`), 고정 크기, 요소 트리를 만드는 함수가 있다. 장면은 시계·입력·글꼴 상태에
// 기대지 않게 만든다(같은 장치에서 실행마다 같은 화소).
namespace rocks::ui {

class FontText;
class PixelMask;

// 장면 트리를 만든다. font는 장면 글꼴(PixelSceneFont가 고른다 — 글자가 없는 장면은 쓰지 않는다)
// 이고 장면 트리가 놓일 때까지 산다. 실패는 할당·요소 설정·셰이핑 오류다.
using PixelSceneBuild = Result<SharedPtr<Element>> (*)(Allocator& allocator,
                                                       FontText& font) noexcept;
// 장면이 그려도 되는 영역을 mask(장면 크기로 비운 마스크)에 채운다(49.4절 UO3b clip 누수 셈).
using PixelSceneMask = Result<void> (*)(PixelMask& mask) noexcept;

// 장면의 보관 표면 기록이다(49.4절 UO3b).
enum class PixelSceneSurfaces : uint8 {
    // 기록한다(표면이 없어도 된다).
    Record,
    // 기록하고 표면 pass가 하나 이상이어야 한다(없으면 표면 경로를 타지 않은 것 — 실패).
    Require,
    // 기록하지 않는다(OffscreenLayer가 자식을 창 목록에 바로 그리는 경로).
    Skip
};

// 장면이 쓰는 글꼴이다(49.4절 UO3c).
enum class PixelSceneFont : uint8 {
    // 실행의 도구 글꼴(ToolFontSet)이다.
    Tool,
    // 거리장 견본 글꼴(DistanceFieldFont.h — Msdf·Sdf·비트맵 typeface)이다.
    DistanceField
};

struct PixelScene {
    StringView name;
    uint32 width = 0;
    uint32 height = 0;
    PixelSceneBuild build = nullptr;
    // 허용 영역이다(없으면 누수를 세지 않는다).
    PixelSceneMask mask = nullptr;
    PixelSceneSurfaces surfaces = PixelSceneSurfaces::Record;
    PixelSceneFont font = PixelSceneFont::Tool;
    // 그리기 전에 배치하는 프레임 수다(1 이상 — 가상화 목록처럼 배치 뒤에 자식을 만드는 화면은
    // 안정될 때까지 여러 번 배치한다. 시계도 프레임마다 나아간다).
    uint32 layoutFrames = 1;
};

// 모든 장면이다(정적 표 — 프로세스 수명). 이름은 서로 다르다.
Span<const PixelScene> PixelScenes() noexcept;

} // namespace rocks::ui
