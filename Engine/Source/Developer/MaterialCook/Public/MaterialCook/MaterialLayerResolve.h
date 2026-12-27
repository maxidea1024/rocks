#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialLayerOverride.h>
#include <MaterialCook/MaterialLayerChoices.h>
#include <MaterialCook/MaterialLayerStackView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::nodegraph {

struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks {

class CookDependencyOpener;
class NamePool;
struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼(Material 또는 MaterialInstance)의 유효 레이어 스택을 out에 채운다(out을 비우고 채운다 —
// Docs/Design/MaterialSystem 12.10절 MS7a 1항). 루트 주 그래프의 레이어 노드(AttributeLayers·
// LayerStack) defaultLayers에서 시작해 루트 → 잎으로 overridesLayerStack인 인스턴스마다 UE
// FMaterialLayersFunctions::ResolveParent(MaterialExpressions.cpp:15455–15640)를 적용하고, 0번
// 레이어의 혼합을 비운다. opener가 있으면 부모마다 그것이 정한 판을 읽는다(FollowMaterialAsset).
// 루트에 레이어 노드가 있으면 true, 없으면 false(out 빔 — 인스턴스 override는 Warning 뒤 무시)다.
// 에셋 Registry 접근 범위 안에서 부른다.
//
// 사용 예(인스턴스 변형 쿠킹):
//   Array<material::MaterialLayerOverride> layers(allocator);
//   auto layered = ResolveMaterialLayerStack(registry, access, instance, layers);
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch,
// 부모가 없으면 NotFound, 사슬이 MaxMaterialInstanceChain을 넘거나 링크 상태가 Uninitialized이거나
// 같은 부모 레이어에 두 항목이 맞거나 부모 기반(0번) 레이어가 0번이 아닌 자리로 가면
// CorruptData(Error Log), 레이어 노드 속성을 읽지 못하면 InvalidArgument(Error Log), 할당 실패.
// 에디터 데이터가 없는 빌드에서는 늘 false다.
ROCKS_MATERIALCOOK_API Result<bool>
ResolveMaterialLayerStack(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle material, Array<material::MaterialLayerOverride>& out,
                          CookDependencyOpener* opener = nullptr) noexcept;

// 위와 같은 스택을 편집 화면이 쓰는 것까지 함께 읽는다(Docs/Design/MaterialEditor 15.8절).
// parentStack을 주면 material의 부모가 갖는 스택을 채운다(Material이면 빈다). 스택을 덮지 않은
// 인스턴스의 레이어는 모두 LinkedToParent다. 오류는 위와 같다. 실패하면 두 스택은 일부만 찬 상태다.
//
// 사용 예:
//   MaterialLayerStackView stack(allocator);
//   MaterialLayerStackView parent(allocator);
//   auto layered = ReadMaterialLayerStack(registry, access, instance, stack, &parent);
//   if (layered && layered.Value()) { /* stack.layers[0]이 배경이다 */ }
ROCKS_MATERIALCOOK_API Result<bool>
ReadMaterialLayerStack(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle material, MaterialLayerStackView& out,
                       MaterialLayerStackView* parentStack = nullptr,
                       CookDependencyOpener* opener = nullptr) noexcept;

// material(인스턴스면 그 루트)의 레이어 노드가 고르게 하는 함수를 읽는다. 레이어 노드가 없으면 비고
// 제한도 없다. 오류: ResolveMaterialLayerStack의 사슬 오류, 노드 속성을 읽지 못함, 할당 실패.
//
// 사용 예:
//   MaterialLayerChoices choices(allocator);
//   if (auto read = ReadMaterialLayerChoices(registry, access, instance, choices); !read) { ... }
ROCKS_MATERIALCOOK_API Result<void>
ReadMaterialLayerChoices(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle material, MaterialLayerChoices& out,
                         CookDependencyOpener* opener = nullptr) noexcept;

// 인스턴스가 저장한 stack을 부모의 유효 스택과 합쳐 유효 스택으로 만든다(MaterialSystem 12.10절
// MS7a 1항). instance는 로그에 쓴다. 오류: ResolveMaterialLayerStack의 CorruptData, 할당 실패.
// 실패하면 stack은 그대로다.
ROCKS_MATERIALCOOK_API Result<void> ResolveMaterialLayers(const MaterialLayerStackView& parent,
                                                          MaterialLayerStackView& stack,
                                                          AssetId instance) noexcept;

// node가 레이어 노드(AttributeLayers, LayerStack)면 true이고, 그 defaultLayers를 순서대로 out 끝에
// 더한다(0번 레이어의 혼합은 비운다 — 번역이 보지 않는다). 다른 노드면 false이고 out은 그대로다.
// 꺼진 노드인지는 보지 않는다. 인스턴스가 덮은 스택은 ResolveMaterialLayerStack이 준다.
//
// 오류: 속성을 읽지 못하면 InvalidArgument, 할당 실패. 그때 out은 쓰다 만 상태다.
ROCKS_MATERIALCOOK_API Result<bool>
ReadMaterialLayerNode(const NamePool& names, const nodegraph::GraphNode& node,
                      Array<material::MaterialLayerOverride>& out) noexcept;

// 두 유효 스택이 번역에 같은가(순서·layerId·레이어·혼합·visible — 12.10절 MS7a 2항).
ROCKS_MATERIALCOOK_API bool
SameMaterialLayerStacks(Span<const material::MaterialLayerOverride> left,
                        Span<const material::MaterialLayerOverride> right) noexcept;

} // namespace rocks
