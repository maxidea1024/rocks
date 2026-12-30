#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>

namespace rocks::nodegraph {

struct GraphDocument;
class NodePropertyWriter;

} // namespace rocks::nodegraph

namespace rocks::material {

class MaterialNodeCatalog;
struct LayerStackInput;

// function(머티리얼 함수 에셋의 그래프 문서)의 입출력을 호출 노드 속성의 inputs·outputs로 쓴다
// (Docs/Design/MaterialEditor 9.2절 MEN7a — UE UMaterialFunction::GetInputsAndOutputs). 함수를 고른
// 편집기가 부른다. 번역과 같은 코드로 읽으므로 보이는 핀과 컴파일 결과가 같다. 순서는 sortPriority
// 오름차순이고 같으면 노드 순이다. 하위 그래프 안의 입출력도 든다. 하위 그래프를 펼칠 수 없는
// 함수는 번역처럼 주 그래프에서만 읽는다(번역이 그 노드를 진단한다).
//
// call은 FunctionCallProperties의 writer이고 두 필드를 아직 쓰지 않았어야 한다(AlreadyExists).
// names는 catalog와 function의 Name pool이다. 오류: 주 그래프가 없음 NotFound, 핀 수가 필드 상한을
// 넘음 CapacityExceeded, 할당 실패. 실패하면 call에 inputs만 쓰였을 수 있다.
//
// 사용 예:
//   NodePropertyWriter call(allocator, GeneratedType<FunctionCallProperties>::Schema());
//   if (auto written = WriteMaterialFunctionCallPins(allocator, names, catalog, function.graph,
//   call);
//       !written) { ... }
ROCKS_MATERIALCOMPILER_API Result<void> WriteMaterialFunctionCallPins(
    Allocator& allocator, NamePool& names, const MaterialNodeCatalog& catalog,
    const nodegraph::GraphDocument& function, nodegraph::NodePropertyWriter& call) noexcept;

// function이 LayerStack에 더하는 입력을 out 뒤에 더한다(Docs/Design/MaterialEditor 15.9절 — UE
// UMaterialExpressionLayerStack::ResolveLayerInputs의 GetLayerInputs). 혼합의 위·아래가 아닌
// 입력(BlendInputRelevance::General)만 들고, StaticBool은 받지 않는다. 이름(대소문자 무시)과 종류가
// 모두 같은 입력이 out에 있으면 더하지 않으므로, 쓸 수 있는 레이어와 혼합을 차례로 넘기면 노드의
// 입력 전체가 된다. 읽는 규칙은 WriteMaterialFunctionCallPins와 같다.
//
// 오류: 주 그래프가 없음 NotFound, 할당 실패. 실패하면 out은 그대로다.
//
// 사용 예:
//   Array<LayerStackInput> inputs(allocator);
//   for (const MaterialFunction* function : functions) {
//       if (auto added = CollectLayerStackInputs(allocator, names, catalog, function->graph,
//       inputs);
//           !added) { ... }
//   }
ROCKS_MATERIALCOMPILER_API Result<void>
CollectLayerStackInputs(Allocator& allocator, NamePool& names, const MaterialNodeCatalog& catalog,
                        const nodegraph::GraphDocument& function,
                        Array<LayerStackInput>& out) noexcept;

} // namespace rocks::material
