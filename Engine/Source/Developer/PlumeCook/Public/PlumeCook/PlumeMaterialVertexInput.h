#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
class Material;
class NamePool;

// material(Material 에셋 — 머티리얼 instance는 호출자가 부모 사슬 끝의 Material을 준다)의 셰이더가
// 정점 입력 vertexInput(예: material::PlumeSpriteVertexInputName)을 갖는가다(Docs/Design/Plume/
// 10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.3절 PU6d1 — UE GetMaterialUsageFeedback의
// 판정). 선언 사용 대상과 index에서 유도한 사용 대상(MaterialCook CollectMaterialVertexInputs —
// 저장된 시스템 패키지의 VertexInputType 태그)을 합쳐 본다. index가 null이면 선언만 본다. 렌더러
// 문제 수집(PU15 스택 편집기)이 렌더러 머티리얼마다 부른다.
//
// 사용 예:
//   auto has = PlumeMaterialHasVertexInput(names, material, &index, materialId,
//                                          material::PlumeSpriteVertexInputName);
//   if (has && !has.Value()) { /* "Some materials ... will use the default material." 알림 */ }
//
// 오류: Name 조회 실패, 유도 실패(MaterialCook DeriveMaterialVertexInputs의 오류), 할당 실패.
// 스레드: index 소유 스레드다.
ROCKS_PLUMECOOK_API Result<bool> PlumeMaterialHasVertexInput(NamePool& names,
                                                             const Material& material,
                                                             const AssetIndex* index, AssetId asset,
                                                             StringView vertexInput) noexcept;

} // namespace rocks
