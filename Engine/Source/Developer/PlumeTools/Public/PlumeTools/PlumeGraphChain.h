#pragma once

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeTools/PlumeGraphBuilder.h>

namespace rocks {

// 단계 맵 사슬이다(Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.3절 PUD452):
// 맵 출력 하나(front)에서 시작해 노드를 차례로 잇고 마지막 맵을 단계 출력에 넣는다. 편집기 스택의
// 모듈 차례와 같다(UE 스택은 단계 출력 앞 맵 사슬).
//
// 사용 예(입자 갱신: 힘 풀기 → 출력):
//   PlumeGraphChain chain(graph, stages.map, "Output");
//   auto solve = graph.Call("SolveForcesAndVelocity", solveId, solveVersion);
//   (void)chain.Then(solve.Value());
//   (void)chain.End(stages.particleUpdate);
//
// 오류: 조립(PlumeGraphBuilder)의 오류. 실패하면 사슬 앞은 바뀌지 않는다(노드를 둘 더하는 호출은
// 앞 노드가 문서에 남을 수 있다 — 그 문서는 버린다). 수명: graph는 이 객체보다
// 오래 산다.
class ROCKS_PLUMETOOLS_API PlumeGraphChain final {
public:
    PlumeGraphChain(PlumeGraphBuilder& graph, Guid front, StringView frontPin) noexcept
        : graph_(graph), front_(front), frontPin_(frontPin) {
    }

    // next의 Source에 지금 맵을 넣고 next의 Dest를 다음 맵으로 둔다(호출·맵 쓰기 노드).
    Result<void> Then(Guid next) noexcept;

    // 이미터 참조 노드 refs를 차례로 지난다(InputMap → OutputMap — 시스템 그래프).
    Result<void> ThroughEmitterRefs(Span<const Guid> refs) noexcept;

    // name(타입 type)에 저장 값 bytes를 쓰는 맵 쓰기를 더한다(모듈 입력 덮기 `<호출 이름>.<입력>`,
    // 속성 `Particles.Color` 등). isStatic이면 static 맵 쓰기다(뒤 모듈의 static 읽기가 받는다 —
    // 6.12.7절 static 값 전파). 맵 쓰기 노드 id다.
    Result<Guid> Write(StringView name, StringView type, Span<const uint8> bytes,
                       bool isStatic = false) noexcept;
    Result<Guid> WriteFloats(StringView name, StringView type, Span<const float> values) noexcept;
    Result<Guid> WriteInts(StringView name, StringView type, Span<const int32> values) noexcept;

    // value 노드의 pin 출력을 target(타입 type)에 쓰는 맵 쓰기를 더한다. 맵 쓰기 노드 id다.
    Result<Guid> Store(Guid value, StringView pin, StringView target, StringView type) noexcept;

    // 지금 맵에서 from을 읽어 to(같은 타입)에 쓴다.
    Result<void> Copy(StringView from, StringView to, StringView type) noexcept;

    // 지금 맵을 output의 Source에 넣는다(사슬 끝).
    Result<void> End(Guid output) noexcept;

    Guid Front() const noexcept {
        return front_;
    }

    StringView FrontPin() const noexcept {
        return frontPin_;
    }

private:
    PlumeGraphBuilder& graph_;
    Guid front_;
    StringView frontPin_;
};

} // namespace rocks
