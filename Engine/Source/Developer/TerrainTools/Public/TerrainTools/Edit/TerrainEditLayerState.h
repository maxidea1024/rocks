#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Result.h>
#include <Terrain/EditLayers/TerrainHeightBlendMode.h>

namespace rocks {

class TerrainEditLayer;

// TerrainEditData 묶음의 edit layer 하나의 상태다(Docs/Design/Terrain 5.2절·5.5절 TN1e 세부).
// TerrainEditLayer 객체에서 MakeTerrainEditLayerState로 채운다. 묶음 안 순서는 아래가 0번이다
// (Terrain::editLayers 순서).
//
// - layerGuid: component 편집 소스의 layer 데이터(TerrainEditLayerData::layerGuid)와 잇는 값.
// - heightBlendMode·heightAlpha·visible: 합성 읽기(ReadCombinedHeights)의 높이 병합 입력(5.3절 2).
// - locked·supportsEditingTools: 쓰기 허용(잠겼거나 도구로 못 고치는 layer에 쓰면 InvalidArgument).
// - storesData: component마다 layer 데이터가 있는지다(NeedsPersistentTextures). 거짓인 layer는
//   데이터가 없는 것이 맞고, 읽기와 쓰기가 Unsupported다(15.3절).
//
// 사용 예: TerrainEditLayerState state; state.layerGuid = standardLayerGuid;
struct TerrainEditLayerState {
    Guid layerGuid;
    TerrainHeightBlendMode heightBlendMode = TerrainHeightBlendMode::Additive;
    float heightAlpha = 1.0f;
    bool visible = true;
    bool locked = false;
    bool supportsEditingTools = true;
    bool storesData = true;
};

// edit layer 객체를 TN1e 입력 상태로 바꾼다(5.2절 TN2a 세부): layerGuid = guid, heightBlendMode =
// HeightBlendMode(), heightAlpha = AlphaForTargetType(Heightmap)(alpha가 없는 spline layer는 1),
// visible·locked, supportsEditingTools = SupportsEditingTools(), storesData =
// NeedsPersistentTextures(). 오류: layer.Validate()의
// 오류(InvalidArgument — alpha 범위 밖·빼기 목록 규칙 위반), guid가 null(InvalidArgument — 만드는
// 조작 전의 layer). 실패하면 out을 바꾸지 않는다. 에디터 데이터 빌드만이다(필드가 에디터 전용).
//
// 사용 예:
//   TerrainEditLayerState state;
//   if (auto made = MakeTerrainEditLayerState(layer, state); !made) { /* 값이 범위 밖 */ }
#if ROCKS_WITH_EDITOR_DATA
ROCKS_TERRAINTOOLS_API Result<void> MakeTerrainEditLayerState(const TerrainEditLayer& layer,
                                                              TerrainEditLayerState& out) noexcept;
#endif

} // namespace rocks
