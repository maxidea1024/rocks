#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Scene/BakeSurfaceImage.h>

// 표면 채널 표본이다(Docs/Design/Ignis 14.9.9절). CPU 기준 구현과 GPU 백엔드 대조가 쓰는 정의다.
// 결과는 성분 셋이고, 성분이 하나인 채널(opacity)은 (값, 0, 0)이다. 없는 채널은 0이다(부르는 쪽이
// BakeChannelsOf로 먼저 본다). 이중 선형은 x 먼저, a + (b − a) · w다. 유한하지 않은 uv 성분은
// 0으로 본다. image는 ValidateBakeScene이나 ReadBakeSurfaceChannels를 통과한 값이어야 한다.
namespace rocks {

// 재질 공간 격자를 감아서(wrap) 읽는다. uv는 hit의 UV0이다.
//
// 예: const Vec3 albedo = SampleBakeSurfaceWrap(surface.channels.albedo, hitUv0);
ROCKS_IGNISCORE_API Vec3 SampleBakeSurfaceWrap(const BakeSurfaceImage& image, Vec2 uv) noexcept;

// 인스턴스 격자를 가장자리에서 잘라(clamp) 읽는다. uv는 hit의 라이트맵 UV다.
ROCKS_IGNISCORE_API Vec3 SampleBakeSurfaceClamp(const BakeSurfaceImage& image, Vec2 uv) noexcept;

// 정점 값을 무게중심으로 섞는다: v0 + b1 · (v1 − v0) + b2 · (v2 − v0). vertices는 삼각형 정점 번호
// 셋이고 image.size보다 작아야 한다.
ROCKS_IGNISCORE_API Vec3 SampleBakeSurfaceVertices(const BakeSurfaceImage& image,
                                                   const uint32 (&vertices)[3], float b1,
                                                   float b2) noexcept;

} // namespace rocks
