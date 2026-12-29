#pragma once

#include "ExchangeRigDraft.h"
#include "ExchangeRigGraphSource.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::exchange_detail {

// UE 그래프의 실행 차례다(Docs/Design/UnrealExchange 27.7절). UE의 실행 핀은 연결을 하나만 가지므로
// 실행 줄은 이벤트를 뿌리로 하는 나무다. 값 노드의 자리는 그것을 쓰는 노드들에서 나온다.
//
// 노드는 ExchangeRigGraphSource::Nodes()의 번호이고, 없는 것은 ExchangeRigNone이다.
class ExchangeRigExecutionOrder {
public:
    // source는 이 객체보다 오래 산다.
    ExchangeRigExecutionOrder(const ExchangeRigGraphSource& source, Allocator& allocator) noexcept
        : source_(source), allocator_(allocator), places_(allocator) {
    }

    // 오류: 할당 실패.
    Result<void> Build() noexcept;

    // 실행 줄에서 바로 앞의 노드다.
    uint32 Parent(uint32 node) const noexcept {
        return places_[node].parent;
    }

    // node가 계산되는 자리다. 실행 노드면 자신이고, 값 노드면 그 값을 쓰는 모든 실행 노드의 앞에
    // 있는 가장 가까운 실행 노드다(그 가운데 하나일 수 있다). 쓰는 노드가 없거나 서로 다른 이벤트에
    // 있으면 없다.
    uint32 Where(uint32 node) const noexcept {
        return places_[node].where;
    }

    // 값 노드 node가 계산되는 자리를 이벤트마다 하나씩 out에 더한다. 이벤트 하나에서만 쓰면 Where와
    // 같다. 오류: 할당 실패.
    Result<void> FindPlaces(uint32 node, Array<uint32>& out) const noexcept;

    // 이벤트에서 닿는 노드인지다. 닿는 실행 노드가 쓰는 값 노드도 그렇다.
    bool IsReached(uint32 node) const noexcept {
        return places_[node].isReached;
    }

    // node를 몸통에 담은 가장 안쪽의 반복이다.
    uint32 Loop(uint32 node) const noexcept;
    // node가 반복 loop의 몸통에 있는지다. 더 안쪽의 반복에 있어도 그렇다.
    bool IsInLoop(uint32 node, uint32 loop) const noexcept;
    // node가 반복 loop가 끝난 뒤에만 계산되는지다.
    bool IsAfterLoop(uint32 node, uint32 loop) const noexcept;

    // 둘 다의 앞이거나 둘 가운데 하나인 가장 가까운 실행 노드다.
    uint32 Common(uint32 left, uint32 right) const noexcept;

private:
    struct Place {
        uint32 parent = ExchangeRigNone;
        // parent의 어느 실행 핀에서 왔는지다(Pins()의 번호).
        uint32 parentPin = ExchangeRigNone;
        uint32 depth = 0;
        uint32 where = ExchangeRigNone;
        bool isExecuted = false;
        bool isReached = false;
        // 쓰는 노드 하나의 자리를 이미 더했다.
        bool hasUser = false;
        // 값 노드에서 아직 보지 않은 쓰는 값 노드의 수다.
        uint32 waiting = 0;
    };

    void FindParents() noexcept;
    Result<void> FindDepths() noexcept;
    Result<void> FindUsers() noexcept;
    void AddUser(uint32 node, const Place& user) noexcept;
    // node가 loop의 몸통이나 끝난 뒤에 있으면 loop에서 나가는 핀이다. 없으면 ExchangeRigNone이다.
    uint32 PinFrom(uint32 loop, uint32 node) const noexcept;

    const ExchangeRigGraphSource& source_;
    Allocator& allocator_;
    Array<Place> places_;
};

} // namespace rocks::exchange_detail
