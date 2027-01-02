#pragma once

#include <Base/Types.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Color.h>

namespace rocks::editor {

// 미리보기의 metric 표시 하나가 뜻하는 것이다(Docs/Design/Font 17.8절).
enum class FontMetricKind : uint8 {
    // 글리프 하나가 차지하는 칸이다.
    Glyph,
    // 한 글자 묶음(grapheme cluster)의 글리프를 모두 담는 칸이다.
    Cluster,
    // 기준선이다. 칸의 위와 아래가 같다.
    Baseline,
    // 줄의 폭과 높이다.
    Line,
};

// 그린 글자에서 잰 metric 하나다. 자리는 레이블의 로컬 좌표다.
struct FontMetricShape {
    FontMetricKind kind = FontMetricKind::Glyph;
    Box2<float> box{};
};

// 표시의 색이다(UE SFontEditorViewport와 같다).
LinearColor FontMetricColor(FontMetricKind kind) noexcept;

} // namespace rocks::editor
