#pragma once

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <TextureStreaming/ResidencyPlanner.h>

// 상주 계획의 작은 계산식이다(Docs/Design/TextureStreaming 4.2·4.10절). 모듈 안에서만 쓴다.
namespace rocks::streaming::detail {

// "모든 mip"을 뜻하는 크기다. 다른 크기는 이 값에 닿지 않는다.
inline constexpr double FullMipsSize = NumericLimits<double>::Max();

// 이 크기 이상이면 "아주 큰 텍스처", 이하이면 "작은 텍스처"다. 깎는 순서에 쓴다(UE와 같은 값).
inline constexpr uint64 HugeTextureBytes = 8ull * 1024 * 1024;
inline constexpr uint64 SmallTextureBytes = 200ull * 1024;

// 숨은 텍스처의 우선순위는 이 값에서 시작해 1까지 떨어진다. 다른 가중치보다 늘 작다.
inline constexpr int32 HiddenPriorityRange = 255;

// 우선순위가 같은 두 텍스처 가운데 left가 먼저인지다. 등록 순서는 실행마다 다를 수 있으므로 desc의
// 값을 먼저 보고, 그것도 같으면 자리 번호가 큰 것이 먼저다.
constexpr bool WinsTie(uint64 leftBreaker, uint32 leftIndex, uint64 rightBreaker,
                       uint32 rightIndex) noexcept {
    return leftBreaker != rightBreaker ? leftBreaker > rightBreaker : leftIndex > rightIndex;
}

// frame에서 now까지 지난 프레임 수다. 그린 적이 없으면 최댓값이고, frame이 now보다 뒤면 0이다.
constexpr uint64 FramesSince(uint64 frame, uint64 now) noexcept {
    if (frame == NeverDrawnFrame) {
        return NumericLimits<uint64>::Max();
    }

    return now > frame ? now - frame : 0;
}

// 숨은 텍스처의 우선순위다. 최근에 그렸을수록 크다.
constexpr int32 HiddenPriority(uint64 framesSinceDrawn, uint32 decayFrames) noexcept {
    const uint64 decay = framesSinceDrawn / decayFrames;
    return decay >= static_cast<uint64>(HiddenPriorityRange - 1)
               ? 1
               : HiddenPriorityRange - static_cast<int32>(decay);
}

// clamp(ceil(1 + log2(max(1, size))), minimum, maximum)이다. log2를 근사하지 않고 지수 bit로
// 구하므로 호스트마다 값이 같다. 예: 1 → 1, 512 → 10, 513 → 11.
uint32 MipsForSize(double size, uint32 minimum, uint32 maximum) noexcept;

// 관찰 지점들이 기록 하나에 요구하는 크기의 최댓값을 demand에 적는다. visible이면 보이는 크기도
// 적는다.
void MeasureUse(const TextureUseDesc& desc, Span<const PlannedViewpoint> viewpoints, bool visible,
                UseDemand& demand) noexcept;

} // namespace rocks::streaming::detail
