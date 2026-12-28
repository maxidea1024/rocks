#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainMaterial/TerrainHoleMasking.h>

namespace rocks {

class EditorPackageSet;
struct ObjectAccessContext;
class ObjectRegistry;

// 지형 머티리얼 material(Material 또는 MaterialInstance)이 구멍을 어떻게
// 뚫는지다(Docs/Design/Terrain 14.7.1절·14.7.4절, UE ULandscapeComponent::GetCombinationMaterial,
// LandscapeEdit.cpp:589–607). blend mode는 부모 사슬의 덮어쓰기까지 합친 값이다. 조합 생성기와
// 에디터의 구멍 알림이 함께 쓴다.
//
// 사용 예:
//   auto masking = ResolveTerrainHoleMasking(registry, access, material);
//   if (masking && masking.Value() == TerrainHoleMasking::Impossible) { ... }
//
// material의 부모 사슬이 registry에 열려 있어야 한다(에디터 패키지 집합은 hard 의존을 함께 연다).
// 오류: material이 null이면 InvalidArgument, 머티리얼이 아니거나 사슬이 다른 객체에 닿으면
// TypeMismatch, 사슬에 루트가 없으면 NotFound, 사슬이 너무 길면 CorruptData, 할당 실패.
ROCKS_TERRAINMATERIAL_API Result<TerrainHoleMasking>
ResolveTerrainHoleMasking(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle material) noexcept;

// 지형 머티리얼 material(Material 또는 MaterialInstance)의 그래프나 그것이 쓰는 함수에
// Terrain.VisibilityMask 노드가 있는지다(Docs/Design/Terrain 8.9.6절, UE
// ALandscapeProxy::IsLandscapeHoleMaterialValid). 노드가 연결되었는지는 보지 않는다. 있으면 그
// 머티리얼을 쓰는 component에 구멍을 낼 수 있다.
//
// 사용 예:
//   auto masked = HasTerrainVisibilityMask(packages, material);
//   if (masked && !masked.Value()) { ... } // Visibility 도구가 듣지 않는다
//
// 인자: packages는 material이 열려 있는 집합이다. 함수 패키지를 더 열 수 있고 닫지 않는다.
//
// 오류: CollectTerrainMaterialLayers와 같다. 열지 못한 함수는 건너뛴다. packages의 스레드
// 전용이다.
ROCKS_TERRAINMATERIAL_API Result<bool> HasTerrainVisibilityMask(EditorPackageSet& packages,
                                                                ObjectHandle material) noexcept;

} // namespace rocks
