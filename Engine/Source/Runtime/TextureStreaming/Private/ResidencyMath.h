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

// 비스트리밍이 조금 줄어 생긴 몫은 이 프레임 수(1초) 동안 이어져야 예산에 돌려준다.
inline constexpr uint32 BudgetGrowthFrames = 60;

// 0보다 작아지지 않는 뺄셈이다.
constexpr uint64 SaturatingSubtract(uint64 value, uint64 amount) noexcept {
    return value > amount ? value - amount : 0;
}

// 우선순위가 같은 두 텍스처 가운데 left가 먼저인지다. 등록 순서는 실행마다 다를 수 있으므로 desc의
// 값을 먼저 보고, 그것도 같으면 자리 번호가 큰 것이 먼저다.
constexpr bool WinsTie(uint64 leftBreaker, uint32 leftIndex, uint64 rightBreaker,
                       uint32 rightIndex) noexcept {
    return leftBreaker != rightBreaker ? leftBreaker > rightBreaker : leftIndex > rightIndex;
}

// 숨은 텍스처의 우선순위다. 최근에 보였을수록 크다. 보인 적이 없으면 1이다.
constexpr int32 HiddenPriority(uint32 unseenFrames, uint32 decayFrames) noexcept {
    const uint32 decay = unseenFrames / decayFrames;
    return unseenFrames == NeverSeenFrames || decay >= static_cast<uint32>(HiddenPriorityRange - 1)
               ? 1
               : HiddenPriorityRange - static_cast<int32>(decay);
}

// clamp(ceil(1 + log2(max(1, size))), minimum, maximum)이다. log2를 근사하지 않고 지수 bit로
// 구하므로 호스트마다 값이 같다. 예: 1 → 1, 512 → 10, 513 → 11.
ROCKS_TEXTURESTREAMING_API uint32 MipsForSize(double size, uint32 minimum, uint32 maximum) noexcept;

// 기록 하나를 그 World의 관찰 지점들과 견줘 demand에 적는다. 화면을 벗어난 지 visibleFrames 안이면
// 아직 보이는 것이고, 앞 계산에서 elapsedFrames만큼 지났다. 관찰 지점이 없으면 demand가 그대로다.
void MeasureUse(const TextureUseDesc& desc, Span<const PlannedViewpoint> viewpoints,
                uint32 elapsedFrames, uint32 visibleFrames, UseDemand& demand) noexcept;

} // namespace rocks::streaming::detail
