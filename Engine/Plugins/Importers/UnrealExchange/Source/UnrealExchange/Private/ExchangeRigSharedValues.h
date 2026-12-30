#pragma once

#include "ExchangeRigAssembly.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>

namespace rocks::exchange_detail {

// UE의 입출력 핀이 값을 함께 쓰는 것을 맞춘다(Docs/Design/UnrealExchange 28.7절).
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
        : assembly_(assembly), isComputed_(assembly.allocator_), groupOf_(assembly.allocator_),
          roots_(assembly.allocator_), groups_(assembly.allocator_), byRoot_(assembly.allocator_),
          pending_(assembly.allocator_) {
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
        // 출력이나 변수의 일부를 이었다. 노드는 사본을 고치고, 뿌리는 그 핀 자신이다.
        Part,
        // 구조 변수의 칸을 이었다. 칸마다 Rocks의 변수이므로 노드가 그 변수를 고친다.
        VariablePart,
        // 아직 찾지 않았다.
        Unknown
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
        // 숨은 변수의 이름이다. 칸마다 하나다. 만들지 못했으면 비어 있다.
        Array<Name> names;
        // 변수를 읽는 식과, 그 전에 뿌리의 출력이던 식이다.
        uint32 value = ExchangeRigNone;
        uint32 previous = ExchangeRigNone;
    };

    // 이벤트의 실행 줄에 끼울 것이다. 자리는 모든 노드가 정해진 뒤에 찾는다.
    struct Pending {
        uint32 node = 0;
        uint32 made = 0;
        bool isBefore = false;
    };

    Result<void> Prepare() noexcept;
    Result<void> FindGroups() noexcept;
    Result<void> AddPin(uint32 pin, uint32 node) noexcept;
    // pin에서 뿌리까지 거슬러 간다. 앞의 입출력 핀에 닿을 때까지 값을 나눠 쓰는 것이 있으면
    // needsVariable이 참이다. 그 앞은 그 핀이 묶음에 들 때 본다.
    Root FindRoot(uint32 pin, uint32 node, bool& needsVariable) noexcept;
    // pin 전체나 그것을 담은 자리에 이은 출력이다. 없으면 nullptr이다.
    const ExchangeRigPinPlace* Giver(uint32 pin) const noexcept;
    // 구조 변수의 칸 하나나 여럿을 그대로 읽는 자리인지다.
    bool IsVariablePart(const ExchangeRigPinPlace& place) const noexcept;
    // node가 source보다 안쪽의 반복에 있어 source의 출력을 거듭 고치는지다.
    bool RepeatsInside(uint32 node, uint32 source) const noexcept;
    // 뿌리의 값을 담을 변수를 만들고 뿌리의 출력을 그 변수로 바꾼다.
    Result<void> MakeVariable(Group& group) noexcept;
    // 뿌리의 값을 변수에 담는다. 모든 묶음의 변수를 만든 뒤에 부른다.
    Result<void> FillVariable(Group& group) noexcept;
    Result<void> WriteComputed() noexcept;
    // computed의 결과를 임시 변수에 담는 노드를 stages에, 이어진 변수에 옮기는 노드를 moves에
    // 더한다. 칸이 하나이고 노드의 다른 핀이 없으면(hasOthers) 바로 적는다.
    Result<void> WritePin(const ExchangeRigAssembly::Computed& computed, bool hasOthers,
                          Array<uint32>& stages, Array<uint32>& moves) noexcept;
    Result<void> PlacePending() noexcept;
    ExchangeRigAssembly& assembly_;
    // UE 핀마다 WriteBack을 불렀는지와 든 묶음과 찾은 뿌리다. 뿌리는 출력의 식이 있는 입출력 핀의
    // 것만 적는다.
    Array<bool> isComputed_;
    Array<uint32> groupOf_;
    Array<Root> roots_;
    Array<Group> groups_;
    HashMap<uint32, uint32> byRoot_;
    Array<Pending> pending_;
};

} // namespace rocks::exchange_detail
