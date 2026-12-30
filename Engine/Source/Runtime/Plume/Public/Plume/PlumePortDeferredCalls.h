#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumePortDeferredCall.h>

namespace rocks {

// 경고 한 번 표의 상한이다(닿으면 표를 비우고 새로 시작한다 — 9.15.5절).
inline constexpr usize PlumeDeferredWarnOnceLimit = 256;

// 포트가 무리 tick 밖으로 미룬 호출의 보관함이다(UE 전역 미룬 호출 큐 — Docs/Design/Plume/
// 09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.5절). 뒤 tick(PlumePortInstanceContext::deferred)이
// 넣고, World가 무리 tick 밖에서 Take로 꺼내 넣은 차례대로 부른다. 호스트(PlumeSimulationHost::
// DeferredCalls)가 하나를 가지고 호스트의 모든 묶음이 함께 쓴다. 호스트 없는 묶음은
// PlumeSystemSimSettings::deferredCalls나 묶음 자기 보관함을 쓴다.
//
// 사용 예:
//   PlumePortDeferredCalls calls(allocator);
//   if (auto pushed = calls.Push(Move(function)); !pushed) { ... }
//   Array<PlumePortDeferredCall> taken = calls.Take();
//
// 스레드: 한 스레드(뒤 tick과 World 전달이 같은 게임 스레드다). 수명: 남은 호출은 보관함과 함께
// 버린다.
class ROCKS_PLUME_API PlumePortDeferredCalls {
public:
    explicit PlumePortDeferredCalls(Allocator& allocator) noexcept;

    PlumePortDeferredCalls(const PlumePortDeferredCalls&) = delete;
    PlumePortDeferredCalls& operator=(const PlumePortDeferredCalls&) = delete;

    // 호출을 목록 끝에 넣는다. 빈 함수는 Fatal(호출자 계약). 오류: OutOfMemory(목록은 그대로,
    // call도 그대로 — 호출자가 버린다).
    Result<void> Push(Function<void(const PlumePortCallContext&)>&& call) noexcept;

    // 목록을 통째로 옮겨 돌려주고 비운다(배열 이동 — 할당하지 않아 실패가 없다).
    Array<PlumePortDeferredCall> Take() noexcept;

    // key가 처음이면 표에 넣고 참이다(할당 실패면 넣지 못해도 참 — 경고를 빠뜨리지 않는 쪽). 이미
    // 있으면 거짓이다. 표가 PlumeDeferredWarnOnceLimit에 닿으면 비우고 새로 시작한다.
    bool WarnOnce(ObjectHandle key) noexcept;

    // 남은 호출을 부르지 않고 버리고 그 수를 돌려준다(World 정리).
    usize Discard() noexcept;

    usize Count() const noexcept {
        return calls_.Size();
    }

private:
    Array<PlumePortDeferredCall> calls_;
    Array<ObjectHandle> warned_;
};

} // namespace rocks
