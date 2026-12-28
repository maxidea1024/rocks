#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class NamePool;

// 지형 머티리얼 material(Material 또는 MaterialInstance)이 쓰는 칠 layer의 이름을 out에
// 담는다(Docs/Design/Terrain 7.9.6절, UE ALandscapeProxy::GetLayersFromMaterial). 루트 그래프와
// 그것이 쓰는 함수, 머티리얼 layer 함수에 있는 LayerBlend, LayerWeight, LayerSample, LayerSwitch
// 노드를 본다. 연결하지 않은 노드도 센다. 처음 나온 차례이고 대소문자만 다른 이름은 하나다.
//
// 사용 예:
//   Array<Name> layers(allocator);
//   if (CollectTerrainMaterialLayers(packages, material, *world.Objects().Names(), layers)) { ... }
//
// 인자: packages는 material이 열려 있는 집합이다. 함수 패키지를 더 열 수 있고 닫지 않는다. names는
// 담을 이름의 pool이다.
//
// 오류(out은 빈다): material이 null이면 InvalidArgument, 머티리얼이 아니면 TypeMismatch, 부모
// 사슬이 깨졌으면 ResolveMaterialStaticVariantInputs의 오류, 할당 실패 OutOfMemory. 열지 못한
// 함수와 읽지 못한 노드는 건너뛴다(머티리얼 편집기와 쿠킹이 알린다). packages의 스레드 전용이다.
ROCKS_TERRAINMATERIAL_API Result<void> CollectTerrainMaterialLayers(EditorPackageSet& packages,
                                                                    ObjectHandle material,
                                                                    NamePool& names,
                                                                    Array<Name>& out) noexcept;

} // namespace rocks
