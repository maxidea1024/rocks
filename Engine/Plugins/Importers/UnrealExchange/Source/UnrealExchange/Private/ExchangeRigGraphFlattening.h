#pragma once

#include "ExchangeRigContext.h"
#include "ExchangeRigGraphSource.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// 접은 그래프를 펴서 없앤다(Docs/Design/UnrealExchange 27.11절).
//
// - 접은 그래프의 경계에 있는 값 핀은 저마다 재경유 노드 하나가 된다. 적힌 값은 그대로다.
// - 실행 연결은 경계를 건너 바로 잇는다. 갈 곳이 없으면 뺀다.
// - 접은 노드와 그 안의 시작과 끝은 핀이 없는 Boundary가 된다.
// - 함수의 인자를 이름으로 읽는 변수 노드는 함수의 시작 노드를 바로 읽는다.
// - 함수의 핀으로 드러난 바깥 변수는 그 변수를 읽는 노드가 된다.
//
// 새 노드는 nodes의 끝에 붙으므로 앞의 번호는 그대로다. 안의 그래프를 모르는 접은 노드는 그대로
// 남는다.
class ExchangeRigGraphFlattening {
public:
    // 셋 다 이 객체보다 오래 산다.
    ExchangeRigGraphFlattening(ExchangeRigGraphData& data, ExchangeRigContext& context,
                               Allocator& allocator) noexcept
        : data_(data), context_(context), allocator_(allocator), entries_(allocator),
          returns_(allocator), givers_(allocator), nextLinks_(allocator) {
    }

    // 한 번만 부른다. data의 pinNodes도 채운다. 오류: 짝이 없는 경계의 핀처럼 틀린 문서(context에
    // 알린다) CorruptData, 할당 실패.
    Result<void> Run() noexcept;

private:
    Result<void> FindOwners() noexcept;
    void FindRoots() noexcept;
    Result<void> FindBoundaries() noexcept;
    void ReadArguments() noexcept;
    Result<void> AddOuterVariables() noexcept;
    Result<void> OpenBoundaries() noexcept;
    Result<void> OpenBoundary(uint32 node, uint32 inner) noexcept;
    Result<void> IndexExecution() noexcept;
    Result<void> MoveLinks() noexcept;

    // 핀 하나만 있는 새 노드를 더한다. like의 이름과 자리를 쓴다.
    Result<void> AddNode(ExchangeRigNodeKind kind, uint32 like, uint32 pin) noexcept;
    // node의 핀 name이다. 없으면 ExchangeRigNone이다.
    uint32 FindPin(uint32 node, StringView name) const noexcept;
    // 접은 노드 node의 안쪽 그래프다. 펴지 않는 노드면 ExchangeRigNone이다.
    uint32 InnerOf(uint32 node) const noexcept;
    // 펴는 그래프의 시작과 끝인지다.
    bool IsInnerBoundary(uint32 node) const noexcept;
    // 실행 연결 link가 경계를 건너 닿는 연결이다. 갈 곳이 없으면 ExchangeRigNone이다.
    uint32 FollowExecution(uint32 link) const noexcept;

    ExchangeRigGraphData& data_;
    ExchangeRigContext& context_;
    Allocator& allocator_;
    // 그래프마다의 시작과 끝의 노드다.
    Array<uint32> entries_;
    Array<uint32> returns_;
    // 경계의 핀에서 읽던 연결이 읽을 핀이다.
    HashMap<uint32, uint32> givers_;
    // 경계의 실행 출력에서 나가는 연결이다.
    HashMap<uint32, uint32> nextLinks_;
};

} // namespace rocks::exchange_detail
