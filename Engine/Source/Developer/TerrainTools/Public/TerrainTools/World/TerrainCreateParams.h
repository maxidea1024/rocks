#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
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
// 수명: label과 targetLayers는 CreateTerrain 호출 동안만 읽는다.
struct TerrainCreateParams {
    // 크기다(subsection quad·subsection 수·한 변 component 수 — 기본은 UE 새 지형 기본값).
    TerrainSizing sizing;
    // region 하나의 한 변 component 수다(Docs/Design/Terrain 9.8.2절). 0이면 region 없이 주인이
    // component를 갖는다. 화면은 스트리밍을 켠 레벨에서 TerrainRegionGrid::DefaultSize를 권한다.
    int32 gridSizeInComponents = 0;
    // 지형 가운데의 월드 위치(cm)다(Actor 위치는 가운데 맞춤 뒤 값 — UE Offset).
    Vec3d location = Vec3d::Zero();
    // Actor 회전이다(단위 quaternion).
    Quatd rotation = Quatd::Identity();
    // Actor scale이다(quad 한 칸의 cm — UE 새 지형 기본 100, 0 성분은 거부).
    Vec3d scale = Vec3d(DefaultScale, DefaultScale, DefaultScale);
    // 소속 Level이다(null이면 영구 Level — SpawnParams::level).
    ObjectHandle level;
    // 지형 머티리얼이다(TerrainProxy::terrainMaterial — null이면 비워 두고 엔진 기본 머티리얼로
    // 그린다). 프로젝트 설정 defaultTerrainMaterial은 새 지형 화면이 여기에 미리 채우는 값이고 이
    // 함수는 읽지 않는다(UE DefaultLandscapeMaterial과 같다).
    AssetId material{};
    // Actor의 표시 이름이다(Actor::MaxLabelBytes까지). 겹치지 않게 짓는 일은 부르는 쪽 몫이다. 비면
    // 편집기가 타입 이름을 보인다.
    StringView label;
    // 칠 layer 목록이다(이 순서로 targetLayers에 넣는다).
    Span<const TerrainCreateTargetLayer> targetLayers;

    // UE ULandscapeEditorObject NewLandscape_Scale 기본값이다.
    static constexpr double DefaultScale = 100.0;
};

} // namespace rocks
