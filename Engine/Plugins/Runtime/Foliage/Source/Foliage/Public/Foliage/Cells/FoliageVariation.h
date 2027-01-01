#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Object/AssetId.h>

namespace rocks {

// 식생 하나마다 정해진 16 bit 수다(Docs/Design/Foliage 8.5절). 난수와 밀도 순위가 여기서 나오므로
// 칸을 다시 읽거나 옆의 식생을 지워도 색과 남는 식생이 바뀌지 않는다. 쿠킹 결과에 저장하므로 계산을
// 바꾸면 쿠킹 형식의 판도 올린다.
//
// 사용 예:
//   const uint16 variation = FoliageVariation::Of(cell, type, instance.id);
//   if (FoliageVariation::IsKept(variation, densityScale)) { ... }
struct FoliageVariation {
    // 칸 좌표, 타입 에셋, 식생 번호의 해시다.
    ROCKS_FOLIAGE_API static uint16 Of(IntVec2 cell, const AssetId& type, uint32 id) noexcept;

    // 밀도 배율(0–1)에서 남는 식생인지다. 배율이 커지면 남던 것은 계속 남는다. 1이면 모두
    // 남고 0이면 모두 빠진다.
    static bool IsKept(uint16 variation, float densityScale) noexcept {
        return static_cast<float>(variation & 0xffu) < densityScale * 256.0f;
    }

    // 머티리얼의 PerInstanceRandom이다(0 이상 1 미만). 밀도를 줄일 때 색이 한쪽으로 몰리지 않게
    // 한 번 더 섞는다.
    ROCKS_FOLIAGE_API static float Random(uint16 variation) noexcept;
};

} // namespace rocks
