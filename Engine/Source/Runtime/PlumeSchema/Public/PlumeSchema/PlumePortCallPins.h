#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <NodeGraph/GraphDocument.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 포트 함수 호출 노드의 핀 목록과 입력 기본값이다(PlumeMakePortCallPins의 결과 —
// Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.4절).
// - inputs: [Source(RequiresExecPin)] → 멤버 포트 핀 → 서명 입력 차례.
// - outputs: [Dest(RequiresExecPin)] → 서명 출력 차례.
// - inputDefaults: 서술에 기본값이 있는 입력마다 PlumePinValue Record 하나(서명 차례 — 문서에
// 넣으면
//   CanonicalizeGraphDocument가 PinKey 차례로 정렬한다).
// 수명: 배열은 생성 allocator를 쓴다.
struct PlumePortCallPins {
    explicit PlumePortCallPins(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator), inputDefaults(allocator) {
    }

    Array<PlumeGraphPin> inputs;
    Array<PlumeGraphPin> outputs;
    Array<nodegraph::PinValueEntry> inputDefaults;
};

} // namespace rocks
