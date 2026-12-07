#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>

namespace rocks::ui {

class GlyphResolver;

// 글리프를 그려지는 배율로 다시 래스터할 원본이다(UE FSlateFontCache 키의 FontScale — Docs/Design/
// UiToolkit 19.2절 DPI). 글자 셰이핑 쪽(UiWindowHost FontText)이 배율 1 글리프와 함께 채운다.
// resolver가 비면 배율 1 글리프를 늘려 그린다(이미지 글리프·시험 글리프).
struct PaintGlyphSource {
    // 이 글리프를 래스터한 쪽이다. 글리프를 그리는 동안 살아 있어야 한다(글리프 텍스처와 같은
    // 수명 — 렌더러 텍스처를 그것이 쥔다).
    GlyphResolver* resolver = nullptr;
    // resolver가 아는 글꼴 face다(UiCore는 해석하지 않는다).
    const void* face = nullptr;
    uint32 glyphIndex = 0;
    // 96 DPI 포인트 크기다(배율 전).
    float size = 0.0f;
    // 글리프 position에서 펜 위치(기준선 위 원점)까지의 거리다(Element 로컬 단위, 배율 1 bearing의
    // 반대). 줄 배치가 position을 옮겨도 펜 위치가 같이 옮겨진다.
    Vec2 penOffset{};
};

// 글리프를 화소 배율로 래스터한 자리다. offset·size는 창 화소다.
struct ResolvedGlyph {
    SlotHandle resource{};
    Box2<float> uv{{0, 0}, {1, 1}};
    // 펜 위치에서 왼쪽 위 화소까지의 거리다(y는 아래가 양수).
    Vec2 offset{};
    // 화소 크기다. 0이면 그릴 화소가 없다(공백).
    Vec2 size{};
};

// 글리프를 그리기 목록에 기록할 때 누적 배율로 래스터한 자리로 바꾸는 쪽이다(VectorImageResolver와
// 같은 자리 — PaintList::TryAddGlyphRun이 그리는 스레드에서 부른다). 화소 업로드는 구현이 그
// 프레임의 그리기 전에 한다(UiWindowSet::UploadPaintResources).
class ROCKS_UICORE_API GlyphResolver {
public:
    virtual ~GlyphResolver() noexcept = default;

    // source 글리프를 scale 배율로 래스터한 자리다. 같은 (글리프, 배율)은 같은 자리를 돌려준다.
    // 배율이 0 이하이거나 유한하지 않으면 InvalidArgument, 래스터·atlas 실패는 그 오류다.
    virtual Result<ResolvedGlyph> Resolve(const PaintGlyphSource& source, float scale) noexcept = 0;
};

} // namespace rocks::ui
