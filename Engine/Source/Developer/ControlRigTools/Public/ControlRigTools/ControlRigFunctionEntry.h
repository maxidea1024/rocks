#pragma once

#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

class ControlRigCatalog;

// 노드 메뉴와 에셋 검색에 보이는 함수 하나다(Docs/Design/ControlRig 16.8절). 문서를 가리킨다.
struct ControlRigFunctionEntry {
    // 언제나 isValid다. 핀은 이 노드들의 속성에 있다.
    ControlRigFunctionNodes nodes;
    StringView name;
    StringView category;
    StringView keywords;
    StringView tooltip;
    // 다른 rig도 부를 수 있는지다.
    bool isPublic = false;
    bool isPure = false;
};

// document의 함수를 이름순으로 out에 넣는다. 이름이 같으면 id의 차례다. out은 먼저 비운다. 시작
// 노드가 없거나 읽을 수 없는 함수는 건너뛴다. 오류: 할당 실패.
//
// 사용 예(노드 메뉴):
//   Array<ControlRigFunctionEntry> functions(allocator);
//   auto collected = CollectControlRigFunctions(rig.document, catalog, functions);
//   for (const ControlRigFunctionEntry& each : functions) {
//       auto call = WriteControlRigFunctionCall(rigId, each.nodes, allocator);
//   }
ROCKS_CONTROLRIGTOOLS_API Result<void>
CollectControlRigFunctions(const nodegraph::GraphDocument& document,
                           const ControlRigCatalog& catalog,
                           Array<ControlRigFunctionEntry>& out) noexcept;

} // namespace rocks
