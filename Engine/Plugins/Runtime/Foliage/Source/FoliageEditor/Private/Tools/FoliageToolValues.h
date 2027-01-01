#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <FoliageTools/Surface/FoliageSurfaceFilter.h>

namespace rocks {

// 식생 도구들이 나눠 쓰는 값이다(Docs/Design/Foliage 11.8절). 패널과 단축키가 고친다.
struct FoliageToolValues {
    static constexpr float MinBrushSize = 0.1f;
    static constexpr float MaxBrushSize = 8192.0f;
    static constexpr float DefaultBrushSize = 250.0f;
    static constexpr float DefaultPaintDensity = 0.5f;

    // 범위로 자른 값이다. 유한하지 않은 수는 기본값이 된다.
    FoliageToolValues Clamped() const noexcept {
        FoliageToolValues made = *this;
        made.brushSize = math::IsFinite(brushSize)
                             ? math::Clamp(brushSize, MinBrushSize, MaxBrushSize)
                             : DefaultBrushSize;
        made.paintDensity = math::IsFinite(paintDensity) ? math::Clamp(paintDensity, 0.0f, 1.0f)
                                                         : DefaultPaintDensity;
        made.eraseDensity =
            math::IsFinite(eraseDensity) ? math::Clamp(eraseDensity, 0.0f, 1.0f) : 0.0f;
        return made;
    }

    bool operator==(const FoliageToolValues&) const noexcept = default;

    // 붓의 반지름(cm)이다.
    float brushSize = DefaultBrushSize;
    // 타입의 밀도에 곱한다(0–1).
    float paintDensity = DefaultPaintDensity;
    float eraseDensity = 0.0f;
    // 기본은 Terrain과 Static Meshes다.
    FoliageSurfaceFilter filter;
    // Paint가 누를 때 하나씩 놓는다. 저장하지 않는다.
    bool placesOne = false;
    // 하나씩 놓을 때 켜진 타입을 모두 놓지 않고 차례로 놓는다. 저장하지 않는다.
    bool cyclesTypes = false;
};

} // namespace rocks
