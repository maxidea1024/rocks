#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

// 텍스처 패치의 높이를 heightmap 정수로 바꾸는 반올림이다(Docs/Design/Terrain 15.9절).
// 병합(Merged)과 담기(Stored)가 짝이라서, scale이 1 이하이면 땅에서 담은 정수 높이가 병합 뒤에
// 그대로 돌아온다.
//
// 반올림이 갈리는 자리를 0.5에서 Bias만큼 옮긴다. 패치 높이의 소수부가 꼭 0.5인 때가 있고, 그때
// 갈리는 자리에 놓이면 계산 오차로 한 칸이 오르내린다.
struct TerrainPatchHeightRounding {
    static constexpr double Bias = 1.0e-4;

    // 섞은 높이 value(정수가 아닌 heightmap 값)를 정수로 만든다. 범위 밖은 자른다.
    static uint16 Merged(double value) noexcept {
        return Clip(math::Floor(value + 0.5 + Bias));
    }

    // 병합이 offset + scale · 저장 값을 읽어 땅의 높이가 되게 할 저장 값이다. value는 그 식을
    // 거꾸로 푼 값이다. 자르지 않으므로 부르는 쪽이 범위를 본다.
    static double Stored(double value, double scale) noexcept {
        // 병합이 올리므로 여기서는 내린다. scale이 음수면 반대다.
        return scale < 0.0 ? math::Floor(value + 0.5 + Bias) : math::Ceil(value - 0.5 - Bias);
    }

    static uint16 Clip(double height) noexcept {
        constexpr double Largest = TerrainHeightCodec::MaxValue;
        return static_cast<uint16>(math::Clamp(height, 0.0, Largest));
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
