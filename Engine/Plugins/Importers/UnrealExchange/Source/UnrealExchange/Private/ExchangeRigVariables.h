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

// rig의 변수를 그래프에서 찾고 숨은 변수를 더한다(Docs/Design/UnrealExchange 27.4절, 27.7절).
//
// UE의 변수 하나는 칸마다 Rocks의 변수 하나다. 숨은 변수는 읽는 때를 맞추려고 임포터가 더하는
// 비공개 변수이고, 그래프를 다시 만들 때 BeginAttempt가 모두 뺀다.
class ExchangeRigVariables {
public:
    // variables는 에셋의 변수 목록이고 이 객체보다 오래 산다.
    ExchangeRigVariables(Array<ControlRigVariable>& variables, Allocator& allocator) noexcept
        : variables_(variables), allocator_(allocator), known_(allocator), used_(allocator) {
    }

    ExchangeRigVariables(const ExchangeRigVariables&) = delete;
    ExchangeRigVariables& operator=(const ExchangeRigVariables&) = delete;

    // UE의 변수 name이 variables의 first부터 count개임을 적는다. 오류: 할당 실패.
    Result<void> Add(Name name, usize first, usize count) noexcept;

    // UE의 변수 name의 칸들이다. 없거나 옮기지 못한 변수면 비어 있다. 변수를 더하면 무효다.
    Span<const ControlRigVariable> Find(Name name) const noexcept;

    // 앞에 더한 숨은 변수를 모두 뺀다. 변수를 모두 읽은 뒤에 부른다. 오류: 할당 실패.
    Result<void> BeginAttempt() noexcept;

    // 타입이 type인 숨은 변수를 더하고 이름을 준다. 이름은 "node_pin"이고, 겹치면 뒤에 _1부터
    // 붙인다. 오류: 이름과 할당의 오류.
    Result<Name> AddHidden(ExchangeRigDraft& draft, StringView node, StringView pin,
                           nodegraph::PinTypeId type) noexcept;

    // 변수를 읽거나(GetVariable) 쓰는(SetVariable) 노드를 draft에 더하고 번호를 준다.
    static Result<uint32> AddNode(ExchangeRigDraft& draft, StringView key, Name name,
                                  nodegraph::PinTypeId type) noexcept;

private:
    struct Range {
        usize first = 0;
        usize count = 0;
    };

    Array<ControlRigVariable>& variables_;
    Allocator& allocator_;
    HashMap<Name, Range> known_;
    // 이 시도에서 쓰는 모든 이름이다.
    HashSet<Name> used_;
    // 숨은 변수가 아닌 것의 수다.
    usize baseCount_ = 0;
    bool hasBase_ = false;
};

} // namespace rocks::exchange_detail
