#pragma once

#include <Base/Types.h>
#include <RenderData/RenderIds.h>
#include <Renderer/RenderMaterialTable.h>

namespace rocks::render {

// 지형 component 한 LOD의 머티리얼 고르기 결과다(Docs/Design/Renderer 45.2.9절 TNR1b3 —
// RenderTerrainTable::ChooseMaterial).
enum class TerrainMaterialOutcome : uint8 {
    // material로 그린다(own 또는 엔진 기본).
    Draw,
    // 이번 프레임 그리지 않고 기다린다(머티리얼·기본 머티리얼 Wait — capture view는 다시 찍는다).
    Wait,
    // 그리지 않는다(필요한 엔진 기본 머티리얼이 없거나 그릴 수 없다 — 로그는 고르기가 낸다).
    Skip
};

// 고르기 결과와 그리는 머티리얼이다. id·material은 Draw일 때만 뜻이 있고 material은 다음 머티리얼
// 테이블 변경까지 유효하다.
//
// 사용 예:
//   const TerrainMaterialPick pick = table.ChooseMaterial(row, lod, materials);
//   if (pick.outcome == TerrainMaterialOutcome::Draw) { UseTraits(pick.material->traits); }
struct TerrainMaterialPick {
    TerrainMaterialOutcome outcome = TerrainMaterialOutcome::Skip;
    RenderMaterialId id;
    const RenderMaterial* material = nullptr;
    // component의 머티리얼을 그대로 쓰지 못한 까닭이다. 그대로 쓰면 None이다. outcome과 상관없이
    // 뜻이 있다.
    RenderMaterialReason reason = RenderMaterialReason::None;
};

} // namespace rocks::render
