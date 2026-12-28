#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

class ControlRigCatalog;

// 함수 그래프의 domainRole이다. 그래프의 역할은 DomainDefined다.
inline constexpr uint32 ControlRigFunctionGraphRole = 1;

inline bool IsControlRigFunction(const nodegraph::Graph& graph) noexcept {
    return graph.role == nodegraph::GraphRole::DomainDefined &&
           graph.domainRole == ControlRigFunctionGraphRole;
}

// 문서의 함수 하나와 그 시작과 끝의 노드다(Docs/Design/ControlRig 16.2절). 문서를 가리킨다.
struct ControlRigFunctionNodes {
    // 없는 함수면 nullptr이고 나머지도 그렇다.
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* input = nullptr;
    // 출력이 없는 함수에는 없을 수 있다.
    const nodegraph::GraphNode* output = nullptr;
    // input이 꼭 하나이고 output이 하나 이하인지다.
    bool isValid = false;
};

// 그래프의 id가 function인 함수를 찾는다.
//
// 사용 예:
//   const ControlRigFunctionNodes found = FindControlRigFunction(document, id, catalog);
//   if (found.isValid) { Show(*found.input); }
ROCKS_CONTROLRIGTOOLS_API ControlRigFunctionNodes
FindControlRigFunction(const nodegraph::GraphDocument& document, Guid function,
                       const ControlRigCatalog& catalog) noexcept;

// 함수를 부르는 노드의 속성 call에서 이름, 핀, 실행 핀이 있는지를 function의 지금 것으로 바꾼
// 바이트다. 어느 함수인지와 변수의 이음은 그대로다. function은 isValid인 것이다.
//
// 오류: 읽을 수 없는 속성 InvalidArgument나 CorruptData, 이 버전보다 새 속성이나 옛 속성
// Unsupported, 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<Array<uint8>>
RefreshControlRigFunctionCall(Span<const uint8> call, const ControlRigFunctionNodes& function,
                              Allocator& allocator) noexcept;

// rig의 function을 부르는 새 노드의 속성이다. 부르는 문서의 함수면 rig를 비운다. function은
// isValid인 것이다. 오류: 읽을 수 없는 함수의 속성, 할당 실패.
ROCKS_CONTROLRIGTOOLS_API Result<Array<uint8>>
WriteControlRigFunctionCall(Guid rig, const ControlRigFunctionNodes& function,
                            Allocator& allocator) noexcept;

} // namespace rocks
