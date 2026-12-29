#pragma once

#include "ExchangeRigAssembly.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>

namespace rocks::exchange_detail {

// UE의 입출력 핀이 값을 함께 쓰는 것을 맞춘다(Docs/Design/UnrealExchange 27.7절).
//
// UE에서 입출력 핀에 이은 출력은 노드가 그 자리에서 고친다. 변수면 변수가, 다른 노드의 출력이면 그
// 출력이 바뀐다. Rocks의 InOut 핀은 변수에 바로 이은 것만 제자리에서 고치고 나머지는 사본을 낸다.
//
// - 변수에 이었으면 그대로 잇고, 그 핀의 출력은 변수를 읽는다.
// - 다른 출력에 이었고 그 값을 다른 노드도 읽거나 반복이 거듭 고치면, 출력을 숨은 변수에 담고 모두
//   그 변수를 쓴다.
// - 그 밖에는 고친 노드의 출력을 다음 노드가 받으므로 할 일이 없다.
//
// 값 노드로 셈한 결과(ExchangeRigAssembly::WriteBack)는 변수나 숨은 변수에 되적는다.
class ExchangeRigSharedValues {
public:
    explicit ExchangeRigSharedValues(ExchangeRigAssembly& assembly) noexcept
        : assembly_(assembly), readers_(assembly.allocator_), groups_(assembly.allocator_),
          byRoot_(assembly.allocator_), pending_(assembly.allocator_) {
    }

    // 규칙을 모두 부른 뒤, 실행 줄을 잇기 앞에 한 번 부른다. 오류: 이름과 할당의 오류.
    Result<void> Apply() noexcept;

private:
    enum class RootKind : uint8 {
        // 변수를 읽는 노드의 핀이다.
        Variable,
        // 다른 노드의 출력이다.
        Output,
        // 아무것도 잇지 않았다. 뿌리는 그 핀 자신이다.
        Own,
        // 출력이나 변수의 일부다. 노드는 사본을 고친다.
        Part
    };

    struct Root {
        RootKind kind = RootKind::Own;
        uint32 pin = 0;
    };

    // 뿌리가 같은 입출력 핀들이다.
    struct Group {
        explicit Group(Allocator& allocator) noexcept : pins(allocator), names(allocator) {
        }

        Root root;
        Array<uint32> pins;
        bool needsVariable = false;
        // 숨은 변수의 이름이다. 칸마다 하나다.
        Array<Name> names;
    };

    // 이벤트의 실행 줄에 끼울 것이다. 자리는 모든 노드가 정해진 뒤에 찾는다.
    struct Pending {
        uint32 node = 0;
        uint32 made = 0;
        bool isBefore = false;
    };

    Result<void> CountReaders() noexcept;
    Result<void> FindGroups() noexcept;
    Result<void> AddPin(uint32 pin, uint32 node) noexcept;
    // pin에서 뿌리까지 거슬러 간다. 가는 길에 값을 나눠 쓰는 것이 있으면 needsVariable이 참이다.
    Root FindRoot(uint32 pin, uint32 node, bool& needsVariable) const noexcept;
    // node가 source보다 안쪽의 반복에 있어 source의 출력을 거듭 고치는지다.
    bool RepeatsInside(uint32 node, uint32 source) const noexcept;
    Result<void> MakeVariable(Group& group) noexcept;
    // 식 value를 변수들에 적는 노드들을 UE 노드 owner의 것으로 만든다.
    Result<void> AddSetters(uint32 owner, uint32 value, Span<const Name> names,
                            Span<const ExchangeRigTypeRef> cells, Array<uint32>& out) noexcept;
    Result<void> WriteComputed() noexcept;
    Result<void> PlacePending() noexcept;
    // 뿌리의 노드가 있는 UE 노드다.
    uint32 NodeOf(uint32 pin) const noexcept;

    ExchangeRigAssembly& assembly_;
    // UE 핀마다 나가는 값 연결의 수다.
    Array<uint32> readers_;
    Array<Group> groups_;
    HashMap<uint32, uint32> byRoot_;
    Array<Pending> pending_;
};

} // namespace rocks::exchange_detail
