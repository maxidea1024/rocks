#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::raster {

// 부호 있는 거리장 격자 한 변의 상한이다(디코드 상한과 같다).
inline constexpr uint32 MaxDistanceFieldDimension = 16384;

// 경계가 없는 격자(모두 덮임 0)의 거리다. 모든 화소가 이 값(바깥)이다.
inline constexpr float DistanceFieldUnreached = 1.0e9f;

// 덮임 격자(화소마다 0..1, 위쪽 행부터)에서 부호 있는 거리장을 만든다(Docs/Design/UiToolkit
// 43.8절 2 — UI 유리 임의 모양, 텍스처 alpha 거리장 쿠킹이 같이 쓴다). 거리는 화소 중심에서
// 경계(덮임 0.5)까지이고 화소 단위, 모양 안쪽이 음수다. 거리는 자르지 않는다.
//
// 방식: 경계를 품는 화소마다 경계 조각 하나를 잡는다. 반대쪽 0·1 이웃과 맞닿은 0·1 화소는 맞닿은
// 화소 변 그 자체다. 부분 덮임 화소는 덮임 기울기를 법선으로, 덮임에서 구한 거리(기울기 방향에
// 따른 덮임-거리 관계)만큼 옮긴 점을 지나는 길이 1 화소의 접선 조각이다. 조각들을 8 이웃으로 두 번
// 훑어 퍼뜨리고 받은 조각까지의 실제 거리를 쓴다. 정확도(경계에서 6 화소 띠): 축에 나란한 0·1
// 경계와 그 모서리는 정확하고, 부분 덮임 원은 약 0.05 화소, 부분 덮임의 날카로운 바깥 모서리는 약
// 0.35 화소다(덮임만으로는 모서리가 얼마나 뾰족한지 알 수 없다). 격자 밖은 덮임 0으로 본다 —
// 꽉 찬 격자는 격자 사각형 모양이다.
//
// 인자: coverage·distances는 width × height 개다. distances는 덮어쓴다. 덮임은 0..1로 자른다.
// 작업 버퍼는 모듈이 잡는다(호출 동안만, 화소당 16 byte).
// 오류: 크기 0·MaxDistanceFieldDimension 초과·개수 불일치·비유한 덮임은 InvalidArgument이고
// distances는 그대로다. 작업 버퍼 할당 실패는 OutOfMemory다.
//
// 사용 예:
//   Array<float> distances(allocator);
//   (void)distances.TryResize(coverage.Size());
//   if (auto built = raster::BuildSignedDistanceField(coverage.View(), width, height,
//                                                     distances.View());
//       !built) {
//       return built;
//   }
ROCKS_RASTERCODEC_API Result<void> BuildSignedDistanceField(Span<const float> coverage,
                                                            uint32 width, uint32 height,
                                                            Span<float> distances) noexcept;

} // namespace rocks::raster
