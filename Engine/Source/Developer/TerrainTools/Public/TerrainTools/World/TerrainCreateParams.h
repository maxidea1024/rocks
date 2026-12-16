#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>

namespace rocks {

// 새 지형 만들기 입력이다(Docs/Design/Terrain 8.5절 TN2d3 — UE 새 지형 화면 NewLandscape_* 값).
//
// 사용 예:
//   TerrainCreateParams params;
//   params.sizing.componentCountX = 4;
//   params.sizing.componentCountY = 4;
//   params.location = Vec3d(0.0, 0.0, 100.0);
//   params.targetLayers = Span<const TerrainCreateTargetLayer>(layers);
//
// 수명: targetLayers는 CreateTerrain 호출 동안만 읽는다.
struct TerrainCreateParams {
    // 크기다(subsection quad·subsection 수·한 변 component 수 — 기본은 UE 새 지형 기본값).
    TerrainSizing sizing;
    // 지형 가운데의 월드 위치(cm)다(Actor 위치는 가운데 맞춤 뒤 값 — UE Offset).
    Vec3d location = Vec3d::Zero();
    // Actor 회전이다(단위 quaternion).
    Quatd rotation = Quatd::Identity();
    // Actor scale이다(quad 한 칸의 cm — UE 새 지형 기본 100, 0 성분은 거부).
    Vec3d scale = Vec3d(DefaultScale, DefaultScale, DefaultScale);
    // 소속 Level이다(null이면 영구 Level — SpawnParams::level).
    ObjectHandle level;
    // 칠 layer 목록이다(이 순서로 targetLayers에 넣는다).
    Span<const TerrainCreateTargetLayer> targetLayers;

    // UE ULandscapeEditorObject NewLandscape_Scale 기본값이다.
    static constexpr double DefaultScale = 100.0;
};

} // namespace rocks
