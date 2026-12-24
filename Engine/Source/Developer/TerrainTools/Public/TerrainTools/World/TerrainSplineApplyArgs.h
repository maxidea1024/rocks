#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

// spline 하나를 지형에 적용하는 값이다(Docs/Design/Terrain 8.12.7절 — UE EditorApplySpline의 인자와
// 기본값). 길이는 spline component의 로컬 단위라 그 component의 scale이 곱해진다.
//
// 사용 예:
//   TerrainSplineApplyArgs args;
//   args.editLayer = roadsLayer;
//   args.startWidth = args.endWidth = 300.0f;
//   args.paintLayer = gravelLayerInfo;
struct ROCKS_TERRAINTOOLS_API TerrainSplineApplyArgs {
    static constexpr float DefaultWidth = 200.0f;
    static constexpr float DefaultSideFalloff = 200.0f;
    static constexpr int32 DefaultSubdivisions = 20;

    // 폭과 감쇠가 0 이상의 유한한 값이고, roll이 유한하고, subdivisions가 1 이상인지다.
    bool IsValid() const noexcept;

    // spline 가운데에서 한쪽 끝까지의 거리다. 높이와 칠이 함께 쓴다. 시작과 끝 사이는 곡선 key의
    // 코사인으로 보간한다: key 1에서 끝 값이 되고, 점이 셋 이상이면 그다음 key에서 되돌아온다(UE).
    float startWidth = DefaultWidth;
    float endWidth = DefaultWidth;

    // 폭의 끝에서 지형으로 이어지는 옆 비탈의 거리다.
    float startSideFalloff = DefaultSideFalloff;
    float endSideFalloff = DefaultSideFalloff;

    // 진행 방향을 축으로 기울이는 각도(도)다.
    float startRoll = 0.0f;
    float endRoll = 0.0f;

    // 곡선 key 1마다 나누는 수다. 크면 굽은 길이 매끈하다.
    int32 subdivisions = DefaultSubdivisions;

    // 지형을 올릴 수 있는지와 내릴 수 있는지다. 둘 다 거짓이면 높이는 그대로다.
    bool raisesTerrain = true;
    bool lowersTerrain = true;

    // 칠할 layer info다. null이면 칠하지 않는다.
    AssetId paintLayer;

    // 쓸 edit layer의 이름이다. 꼭 준다.
    Name editLayer;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
