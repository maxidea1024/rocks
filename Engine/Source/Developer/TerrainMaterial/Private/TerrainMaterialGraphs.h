#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
struct MaterialCookGatherContext;
struct TerrainGatheredMaterial;

namespace nodegraph {

struct GraphDocument;

} // namespace nodegraph

using TerrainMaterialVisitor = Delegate<Result<void>(const TerrainGatheredMaterial&)>;
using TerrainGraphVisitor = Delegate<Result<void>(const nodegraph::GraphDocument&)>;

// material(Material 또는 MaterialInstance)의 사슬을 풀고 그것이 쓰는 그래프를 모아 visit에 한 번
// 준다(Docs/Design/Terrain 6.8.2절). 에디터와 쿠커가 함께 쓴다. 열지 못한 함수는 모은 것에 없다.
//
// 오류: 머티리얼이 아니면 TypeMismatch, 부모 사슬이 깨졌으면 ResolveMaterialStaticVariantInputs의
// 오류, 모으기의 오류, visit의 오류. context.registry의 스레드 전용이다.
Result<void> WithTerrainMaterial(const MaterialCookGatherContext& context, ObjectHandle material,
                                 const TerrainMaterialVisitor& visit) noexcept;

// 지형 머티리얼 material(Material 또는 MaterialInstance)이 쓰는 그래프를 하나씩 visit에
// 준다(Docs/Design/Terrain 7.9.6절과 8.9.6절): 루트 그래프, 그것이 쓰는 함수, 머티리얼 layer 함수
// (instance가 덮은 것 포함). 같은 함수는 한 번이다. visit이 실패하면 멈추고 그 오류를 돌려준다.
//
// 닫힌 함수 패키지는 열고 닫지 않는다. 열지 못한 함수는 건너뛴다. 준 그래프는 visit 안에서만
// 유효하고, 그 이름은 packages의 registry pool에 있다.
//
// 오류: 머티리얼이 아니면 TypeMismatch, 부모 사슬이 깨졌으면 ResolveMaterialStaticVariantInputs의
// 오류, 할당 실패 OutOfMemory. packages의 스레드 전용이다.
Result<void> VisitTerrainMaterialGraphs(EditorPackageSet& packages, ObjectHandle material,
                                        const TerrainGraphVisitor& visit) noexcept;

} // namespace rocks
