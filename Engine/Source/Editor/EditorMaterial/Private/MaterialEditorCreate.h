#pragma once

#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

// 새 머티리얼 그래프를 만든다(Docs/Design/MaterialEditor 5.8절 ME1d 세부 4 — MED13): 빈
// document·layout에 도메인 Material의 Main 그래프 하나와 같은 id의 배치 그래프를 두고, 머티리얼
// schema의 기본 노드(결과 노드 하나, 자리 (0, 0) — UE 결과 노드 EditorX·EditorY 기본 0)를
// GraphMutator로 적용한다. 주 그래프·노드 id는 무작위 발급기다(편집기). undo patch는 버린다(기록
// 없는 새 객체).
//
// 오류: document나 layout이 비어 있지 않음(그래프·mainGraph·배치 그래프가 있음) InvalidArgument —
// 손대지 않는다, 도메인 Material schema가 registry에 없음 NotReady, id 발급·mutator·할당·Name
// 오류. 실패하면 document·layout을 빈 상태로 되돌린다.
//
// 사용 예:
//   nodegraph::GraphDocument document(allocator);
//   nodegraph::GraphDocumentLayout layout(allocator);
//   if (auto made = FillNewMaterialGraph(catalog.MutableRegistry(), document, layout); !made) {
//       ...
//   }
Result<void> FillNewMaterialGraph(const nodegraph::NodeTypeRegistry& registry,
                                  nodegraph::GraphDocument& document,
                                  nodegraph::GraphDocumentLayout& layout) noexcept;

// 새 머티리얼 에셋 만들기의 init 몸체다(5.8절 ME1d 세부 3 — EditorAssetSession::CreateAsset이
// 부른다): args.object를 Material로 쓰기 빌려 그 graph·layout에 FillNewMaterialGraph를 하고
// 쓰임(usage)에 정점 입력 StaticMesh를 더한다(없으면 어떤 셰이더도 컴파일되지 않는다).
// 실패하면 args.failure에 진단(코드 None, 오류, args.asset)을 남긴다.
//
// 오류: registry의 Name pool이 패키지 Registry의 pool과 다름 InvalidArgument, 객체 조회 오류(대표
// 객체가 Material이 아니면 TypeMismatch), FillNewMaterialGraph의 오류.
Result<void> FillNewMaterial(const nodegraph::NodeTypeRegistry& registry,
                             const AssetCreateInitArgs& args) noexcept;

} // namespace rocks::editor
