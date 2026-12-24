#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

// 셰이딩하는 반사 capture의 cube array slot과 fade다(Docs/Design/Renderer 53.9절 FU9). 표
// (ReflectionCaptureTable)가 프레임마다 정하고 광원 데이터(PackReflectionCaptureData)와 CPU 참조
// (ReflectionCaptureShading)가 읽는다.
namespace rocks::render {

// slot이 없음을 뜻하는 값이다.
inline constexpr uint32 ReflectionCaptureNoSlot = NumericLimits<uint32>::Max();
// 셰이딩 데이터에 담는 새 내용 비율의 상한이다((옛 slot + 1) + 비율에서 정수 자리를 넘지 않게).
inline constexpr double ReflectionCaptureMaxPackedBlend = 0.999;

struct ReflectionCaptureSlotUse {
    // 지금 내용의 slot(배열 층 = slot × 6 + face)이다.
    uint32 slot = ReflectionCaptureNoSlot;
    // 기여 비율([0, 1])이다. 거리 알파에 곱한다.
    float fade = 1.0f;
    // 부드럽게 바꾸는 동안의 옛 내용 slot(없으면 ReflectionCaptureNoSlot)과 새 내용의 비율([0, 1))
    // 이다.
    uint32 blendSlot = ReflectionCaptureNoSlot;
    float blend = 1.0f;
};

} // namespace rocks::render
