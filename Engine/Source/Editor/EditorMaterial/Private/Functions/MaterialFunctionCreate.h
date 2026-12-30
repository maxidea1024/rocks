#pragma once

#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

class MaterialCookCatalog;

} // namespace rocks

namespace rocks::editor {

// 새 머티리얼 함수의 그래프를 만든다(Docs/Design/MaterialEditor 15.6절 11 — UE
// FMaterialEditor::InitMaterialEditor가 빈 함수를 열 때 만드는 노드와 자리):
//
// - General: 함수 출력 하나.
// - Layer: 입력 "Material Attributes"와 레이어 출력.
// - LayerBlend: 입력 "Top Layer"·"Bottom Layer"와 레이어 출력.
//
// 레이어의 입력은 머티리얼 속성이고 이어지지 않아도 된다(usePreviewValueAsDefault). 노드끼리는
// 잇지 않는다.
//
// 사용 예:
//   (void)FillNewMaterialFunctionGraph(catalog, material::MaterialFunctionUsage::Layer,
//                                      function.graph, function.layout);
//
// 오류: document나 layout이 비어 있지 않음 InvalidArgument(손대지 않는다), 함수 schema가 없음
// NotReady, 노드 만들기와 할당의 오류. 실패하면 둘 다 빈 상태다.
Result<void> FillNewMaterialFunctionGraph(const MaterialCookCatalog& catalog,
                                          material::MaterialFunctionUsage usage,
                                          nodegraph::GraphDocument& document,
                                          nodegraph::GraphDocumentLayout& layout) noexcept;

// 새 함수 에셋 만들기의 init 몸체다(EditorAssetSession::CreateAsset이 부른다). usage와 그래프를
// 채운다. 실패하면 args.failure에 진단을 남긴다.
//
// 오류: catalog의 Name pool이 패키지의 pool과 다름 InvalidArgument, 대표 객체가 MaterialFunction이
// 아님 TypeMismatch, 객체 조회와 FillNewMaterialFunctionGraph의 오류.
Result<void> FillNewMaterialFunction(const MaterialCookCatalog& catalog,
                                     material::MaterialFunctionUsage usage,
                                     const AssetCreateInitArgs& args) noexcept;

} // namespace rocks::editor
