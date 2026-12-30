#pragma once

#include <TextLayout/GlyphGeometry.h>

// 글리프 윤곽의 교차를 푼다(Docs/Design/Font 14.8절). 윤곽이 자기 자신과 교차하면 거리장에 홈이
// 생기므로, 채운 모양은 그대로 두고 바깥 경계만 남긴 윤곽으로 바꾼다. UE는 같은 일을 에디터에서만
// Skia로 하고 결과를 쿠킹 데이터에 담는다.
namespace rocks::text {

enum class GeometryResolution : uint8 {
    // 풀 것이 없다. 점이 하나도 바뀌지 않았다.
    Unchanged,
    // 푼 윤곽으로 바꿨다. 채움은 늘 edge가 가는 방향의 오른쪽에 있다.
    Resolved,
    // 풀지 못해 원본을 그대로 두었다. 쓸 수는 있지만 교차 자리에 홈이 남는다.
    Unresolved,
};

// geometry의 교차를 nonzero 채움 규칙으로 푼다(비트맵 글자와 같은 규칙). 서로 다른 윤곽끼리의
// 교차도 함께 푼다. 자르지 않은 edge의 점은 그대로고, 교점은 새 점이 된다.
//
// 사용 예:
//   auto resolved = text::ResolveGlyphGeometry(geometry);
//   if (!resolved) { return resolved.Error(); }  // geometry는 그대로다
//
// 오류: 할당 실패 OutOfMemory. 어느 스레드에서나 부를 수 있다.
ROCKS_TEXTLAYOUT_API Result<GeometryResolution>
ResolveGlyphGeometry(GlyphGeometry& geometry) noexcept;

} // namespace rocks::text
