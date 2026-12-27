#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

// 새 지형 화면의 크기 계산이다(Docs/Design/Terrain 7.9.6절 — UE ULandscapeEditorObject의
// ClampLandscapeSize, CalcComponentsCount와 OnFillWorldButtonClicked, SetScale). 값만 다루고 설정은
// TerrainToolDocument가 바꾼다.
struct TerrainNewSizing {
    // Overall Resolution 칸에 넣을 수 있는 범위다(정점 수).
    static constexpr int32 MinResolution = 1;
    static constexpr int32 MaxResolution = 8192;

    // component 수를 지금 section 크기의 상한으로 자른다. section 크기는 유효하다(계약).
    static TerrainSizing Clamped(const TerrainSizing& sizing) noexcept;

    // 한 변이 resolution 정점에 가장 가까운(넘지 않는) component 수다. 1과 상한 사이로 자른다.
    // componentQuads는 1 이상이다(계약).
    //
    // 예: ComponentsFor(505, 63) == 8, ComponentsFor(0, 63) == 1.
    static int32 ComponentsFor(int32 resolution, int32 componentQuads) noexcept;

    // 월드 한 변을 덮는 component 수를 상한으로 잘라 넣은 크기다. scale은 quad 한 칸의 cm이고
    // 부호는 보지 않는다.
    static TerrainSizing FillWorld(const TerrainSizing& sizing, const Vec3d& scale) noexcept;

    // scale의 axis(0–2) 축을 value로 바꾼 값이다. X와 Y는 함께 바뀐다. value가 0이면 앞 값의 부호를
    // 지킨 ±1이다.
    static Vec3d WithScaleAxis(const Vec3d& scale, int32 axis, double value) noexcept;
};

} // namespace rocks
