#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectHandle.h>

// 머티리얼 함수를 보이는 임시 머티리얼이다(Docs/Design/MaterialEditor 15.6절 MED108 — UE의 함수
// 편집기도 머티리얼로 미리본다).
namespace rocks {

class MaterialFunction;

// 임시 머티리얼의 결과 노드 id다. 함수에 같은 id의 노드가 있으면 다음 번호를 쓴다.
inline constexpr Guid FunctionPreviewOutputNode{0x46756e6350726576, 1};

// document가 BuildFunctionPreviewMaterial이 만든 그래프인지다: 함수나 레이어의 출력 노드가
// 있다(접은 그래프 안도 본다). 저장하는 머티리얼에는 없는 노드다. names는 문서 Name이 속한
// pool이다.
ROCKS_MATERIALCOOK_API bool IsFunctionPreviewGraph(const nodegraph::GraphDocument& document,
                                                   const NamePool& names) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// function을 보이는 임시 머티리얼의 기본 속성이다: Unlit과 함수의 previewMaterialDomain·
// previewBlendMode.
ROCKS_MATERIALCOOK_API material::MaterialTraitsDesc
MakeFunctionPreviewTraits(const MaterialFunction& function) noexcept;
#endif

// 새 Material 객체 material을 function(MaterialFunction)을 보이는 머티리얼로 채운다. 그래프는
// 함수의 그래프 사본에 결과 노드를 더한 것이고, 기본 속성은 MakeFunctionPreviewTraits다. 정적
// 메시에 쓰고, 참조 표도 채운다(SyncMaterialReferences). 함수의 입력은 Preview 값을 낸다. 무엇을
// 보일지는 쿠킹 때 AssetCopyUse::previewNode로 고른다(함수의 출력 노드나 아무 노드). function은
// 바꾸지 않는다.
//
// 사용 예(EditorPackageSet::WriteDerivedCopy의 fill에서):
//   const MaterialCookGatherContext gather{&registry, access, &opener, &catalog.Nodes()};
//   return BuildFunctionPreviewMaterial(gather, function, made);
//
// 오류: registry나 opener가 null이거나 함수에 주 그래프가 없으면 InvalidArgument, 타입이 다르면
// TypeMismatch, SyncMaterialReferences의 오류, 할당 실패. 실패하면 material의 내용은 정해지지
// 않는다(버린다). 에디터 데이터 없는 빌드에서는 Unsupported다.
ROCKS_MATERIALCOOK_API Result<void>
BuildFunctionPreviewMaterial(const MaterialCookGatherContext& context, ObjectHandle function,
                             ObjectHandle material) noexcept;

} // namespace rocks
