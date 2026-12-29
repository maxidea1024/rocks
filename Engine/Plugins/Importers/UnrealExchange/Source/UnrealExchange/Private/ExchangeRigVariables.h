#pragma once

#include "ExchangeRigDraft.h"
#include "ExchangeRigTypes.h"

#include <Base/Types.h>
#include <ControlRig/ControlRigVariable.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::exchange_detail {

// UE의 변수 하나를 옮긴 것이다.
struct ExchangeRigVariableCells {
    ExchangeRigTypeRef type;
    // 타입의 칸(ExchangeRigTypes::Flatten의 차례)마다 하나다. 없거나 옮기지 못한 변수면 비어 있다.
    // 변수를 더하면 무효다.
    Span<const ControlRigVariable> cells;
};

// rig의 변수와 함수의 지역 변수를 그래프에서 찾고 숨은 변수를 더한다(Docs/Design/UnrealExchange
// 27.4절, 27.7절, 27.11절).
//
// UE의 변수 하나는 칸마다 Rocks의 변수 하나다. 숨은 변수는 읽는 때를 맞추려고 임포터가 더하는
// 비공개 변수이고, 그래프를 다시 만들 때 BeginAttempt가 모두 뺀다.
//
// function은 함수의 UE 그래프 번호다. ExchangeRigNone이면 rig의 변수다. 함수 안에서 이름이 같으면
// 지역 변수가 rig의 변수를 가린다.
class ExchangeRigVariables {
public:
    // variables는 에셋의 변수 목록이고 이 객체보다 오래 산다.
    ExchangeRigVariables(Array<ControlRigVariable>& variables, Allocator& allocator) noexcept
        : variables_(variables), allocator_(allocator), rig_(allocator), functions_(allocator),
          byFunction_(allocator) {
    }

    ExchangeRigVariables(const ExchangeRigVariables&) = delete;
    ExchangeRigVariables& operator=(const ExchangeRigVariables&) = delete;

    // 함수의 빈 지역 변수 목록을 만든다. List가 준 것은 무효다. 오류: 할당 실패.
    Result<void> AddFunction(uint32 function) noexcept;

    // 변수의 목록이다. 함수는 AddFunction을 부른 것이다.
    Array<ControlRigVariable>& List(uint32 function) noexcept;
    Span<const ControlRigVariable> List(uint32 function) const noexcept;

    // 타입이 type인 UE의 변수 name이 목록의 first부터 count개임을 적는다. 오류: 할당 실패.
    Result<void> Add(uint32 function, Name name, const ExchangeRigTypeRef& type, usize first,
                     usize count) noexcept;

    // UE의 변수 name이다. 함수의 것을 찾으면 그 지역 변수만 본다.
    ExchangeRigVariableCells Find(uint32 function, Name name) const noexcept;

    // 앞에 더한 숨은 변수를 모두 뺀다. 변수를 모두 읽은 뒤에 부른다. 오류: 할당 실패.
    Result<void> BeginAttempt() noexcept;

    // 타입이 type인 숨은 변수를 더하고 이름을 준다. draft의 지금 주인이 함수에 있으면 그 함수의
    // 지역 변수이고, isShared면 언제나 rig의 변수다. 이름은 "node_pin"이고, 겹치면 뒤에 _1부터
    // 붙인다. 오류: 이름과 할당의 오류.
    Result<Name> AddHidden(ExchangeRigDraft& draft, StringView node, StringView pin,
                           nodegraph::PinTypeId type, bool isShared = false) noexcept;

    // Rocks의 변수 name을 읽거나(GetVariable) 쓰는(SetVariable) 노드를 draft에 더하고 번호를 준다.
    // isRig가 거짓이면 draft의 지금 주인이 든 함수의 지역 변수를 먼저 찾는다. UE의 rig 변수는
    // 이름이 같은 지역 변수가 가릴 수 있으므로 isRig로 적는다. 숨은 변수의 이름은 겹치지 않는다.
    Result<uint32> AddNode(ExchangeRigDraft& draft, StringView key, Name name,
                           nodegraph::PinTypeId type, bool isRig = false) const noexcept;

private:
    struct Range {
        ExchangeRigTypeRef type;
        usize first = 0;
        usize count = 0;
    };

    // 변수의 목록 하나와 그것을 찾는 표다.
    struct Scope {
        explicit Scope(Allocator& allocator) noexcept
            : locals(allocator), known(allocator), used(allocator) {
        }

        // 함수의 지역 변수다. rig의 것은 variables_에 있다.
        Array<ControlRigVariable> locals;
        HashMap<Name, Range> known;
        // 이 시도에서 쓰는 모든 이름이다.
        HashSet<Name> used;
        // 숨은 변수가 아닌 것의 수다.
        usize baseCount = 0;
    };

    Scope* FindScope(uint32 function) noexcept {
        const uint32* const index = byFunction_.Find(function);
        return index != nullptr ? &functions_[*index] : nullptr;
    }

    const Scope* FindScope(uint32 function) const noexcept {
        const uint32* const index = byFunction_.Find(function);
        return index != nullptr ? &functions_[*index] : nullptr;
    }

    // scope(nullptr이면 rig)에 더할 이름으로 쓸 수 없는지다. 서로 가리는 이름은 만들지 않는다.
    bool IsTaken(const Scope* scope, Name name) const noexcept;
    static Result<void> Begin(Array<ControlRigVariable>& list, Scope& scope, bool isFirst) noexcept;

    Array<ControlRigVariable>& variables_;
    Allocator& allocator_;
    Scope rig_;
    Array<Scope> functions_;
    HashMap<uint32, uint32> byFunction_;
    bool hasBase_ = false;
};

} // namespace rocks::exchange_detail
