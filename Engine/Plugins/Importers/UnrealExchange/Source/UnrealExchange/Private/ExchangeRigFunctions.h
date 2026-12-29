#pragma once

#include "ExchangeRigContext.h"
#include "ExchangeRigDraft.h"
#include "ExchangeRigExecutionOrder.h"
#include "ExchangeRigFailures.h"
#include "ExchangeRigGraphSource.h"
#include "ExchangeRigTypes.h"
#include "ExchangeRigValue.h"
#include "ExchangeRigVariables.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigFunctionPinRecord.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>

namespace rocks::exchange_detail {

// 함수를 부르는 UE 노드가 부르는 것이다. 이 객체가 만들어진 문서를 가리킨다.
struct ExchangeRigCallee {
    explicit ExchangeRigCallee(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator) {
    }

    // 다른 에셋의 함수일 때 그 에셋의 id다.
    Guid rig;
    ControlRigFunctionNodes nodes;
    bool isPure = false;
    Array<ControlRigFunctionPinRecord> inputs;
    Array<ControlRigFunctionPinRecord> outputs;
};

// 덤프의 함수들과 함수를 부르는 관계다(Docs/Design/UnrealExchange 27.11절).
//
// 함수의 id는 함수 이름에서, 핀의 id는 (함수 이름, 핀 이름, 칸, 입력인지)에서 나온다. 그래서 다른
// 에셋을 읽지 않아도 부르는 쪽이 같은 id를 안다.
//
//   ExchangeRigFunctions functions(input, allocator);
//   if (auto read = functions.Read(context); !read) { return read; }
//   auto made = draft.Add(ControlRigFunctionInputNodeKey, functions.InputProperties(graph));
//
// function과 graph는 함수의 UE 그래프 번호다.
class ExchangeRigFunctions {
public:
    // 모두 이 객체보다 오래 산다.
    struct Input {
        const ExchangeRigGraphSource& source;
        const ExchangeRigExecutionOrder& order;
        const ExchangeRigTypes& types;
        const ExchangeRigVariables& variables;
        ExchangeRigValueReader& values;
        const ControlRigCatalog& catalog;
        // 에셋의 UE 경로다.
        StringView asset;
        // UE 경로마다의 에셋이다. null일 수 있다.
        const OrderedMap<String, AssetId>* references = nullptr;
        // 다른 rig의 문서다. null일 수 있다.
        const ControlRigFunctionSource* others = nullptr;
    };

    ExchangeRigFunctions(const Input& input, Allocator& allocator) noexcept
        : input_(input), allocator_(allocator), items_(allocator), byGraph_(allocator),
          byName_(allocator), document_(allocator) {
    }

    ExchangeRigFunctions(const ExchangeRigFunctions&) = delete;
    ExchangeRigFunctions& operator=(const ExchangeRigFunctions&) = delete;

    // 함수 이름 function의 그래프 id다. 오류: 할당 실패.
    static Result<Guid> FunctionId(StringView function, Allocator& allocator) noexcept;
    // 핀 pin의 칸 cell의 id다. 값 하나인 핀이면 cell은 비어 있다. 오류: 할당 실패.
    static Result<Guid> PinId(StringView function, StringView pin, StringView cell, bool isInput,
                              Allocator& allocator) noexcept;

    // 함수마다의 핀을 읽는다. 그래프와 실행 차례를 읽은 뒤 한 번 부른다. 오류: 덤프의 형식이
    // 틀림(context에 알린다) CorruptData, 이름과 할당의 오류.
    Result<void> Read(ExchangeRigContext& context) noexcept;

    bool IsPure(uint32 graph) const noexcept {
        return items_[*byGraph_.Find(graph)].isPure;
    }

    // 출력이 있는데 끝 노드가 실행 줄에 닿지 않는 함수인지다.
    bool NeedsDefaultOutput(uint32 graph) const noexcept {
        const Item& item = items_[*byGraph_.Find(graph)];
        return item.hasOutputs && !input_.order.IsReached(item.end);
    }

    StringView NameOf(uint32 graph) const noexcept {
        return items_[*byGraph_.Find(graph)].name;
    }

    Guid IdOf(uint32 graph) const noexcept {
        return items_[*byGraph_.Find(graph)].id;
    }

    // 시작 노드의 속성이다. 지역 변수는 없다.
    Span<const uint8> InputProperties(uint32 graph) const noexcept;
    Span<const uint8> OutputProperties(uint32 graph) const noexcept;

    // UE 노드 node가 부르는 함수를 찾는다. 거짓이면 없는 함수이고 reason이 정적인 까닭이다. 오류:
    // 이름과 할당의 오류.
    Result<bool> FindCallee(uint32 node, ExchangeRigCallee& out, StringView& reason) const noexcept;

    // UE의 함수가 바깥 변수로 rig의 변수 name을 쓰는지다.
    bool UsesVariable(uint32 graph, StringView name) const noexcept;

    // 부르는 노드의 입력 pin에 rig의 변수가 바로 이어져 있고, 불린 함수가 그 변수도 고칠 수
    // 있는지다. UE의 입력은 변수 자신이어서 함께 바뀐다. 다른 rig의 함수면 고치는지 보지 않고
    // 참이다. 오류: 할당 실패.
    Result<bool> MayChangeInput(uint32 pin) const noexcept;

    // 옮기지 못한 노드가 어느 함수를 망가뜨리는지, 어느 함수를 이벤트가 부르는지 셈한다.
    void FindBroken(const ExchangeRigFailures& failures) noexcept;
    // 이벤트를 돌릴 때 필요한데 옮기지 못한 노드인지다. FindBroken 뒤에 부른다.
    bool IsNeeded(uint32 node) const noexcept;

    // UE에서 쓰지 않던 rig 변수를 쓰게 된 노드들(ExchangeRigAssembly::PrivateUses)로, 다른 rig가
    // 부를 수 없는 함수를 셈한다.
    void FindPrivate(Span<const uint32> uses) noexcept;
    // UE에서 공개였는데 FindPrivate 때문에 공개하지 않는 함수를 알린다. 오류: 할당 실패.
    Result<void> WarnAboutPrivate(ExchangeRigContext& context) const noexcept;

    // draft에 만든 시작 노드들의 속성을 지금의 지역 변수로 다시 쓴다. 망가졌거나 다른 rig가 부를 수
    // 없는 함수는 공개하지 않는다. 오류: 이름과 할당의 오류.
    Result<void> UpdateInputs(ExchangeRigDraft& draft) const noexcept;

private:
    struct Item {
        uint32 graph = 0;
        uint32 entry = ExchangeRigNone;
        uint32 end = ExchangeRigNone;
        Guid id;
        // UE의 이름이다.
        StringView name;
        bool isPublic = false;
        bool isPure = false;
        bool hasOutputs = false;
        // 이벤트에서 닿는 부르기가 있는지와, 닿는 노드 가운데 옮기지 못한 것이 있는지다.
        bool isCalled = false;
        bool isBroken = false;
        // 다른 rig가 주지 못하는 변수를 쓴다.
        bool isPrivate = false;
    };

    // 함수 item이 rig의 변수 variable을 고치는지 아직 보지 않은 것이다.
    struct Change {
        uint32 item = 0;
        StringView variable;
    };

    Result<void> ReadFunction(uint32 graph, ExchangeRigContext& context) noexcept;
    // node의 핀을 칸마다 하나씩 records에 더한다.
    Result<void> WritePins(const Item& item, uint32 node, bool isInput, ExchangeRigContext& context,
                           Array<Array<uint8>>& records) noexcept;
    // 덤프에 적힌 입력 pin의 기본값(Record)이다. 없으면 비어 있다.
    Result<Array<uint8>> DefaultOf(const Item& item, StringView pin,
                                   const ExchangeRigCell& cell) noexcept;
    Result<Array<uint8>> WriteInput(const Item& item, Span<const Array<uint8>> pins,
                                    Span<const Array<uint8>> locals) const noexcept;
    Result<Array<uint8>> WriteOutput(const Item& item,
                                     Span<const Array<uint8>> pins) const noexcept;
    Result<Array<uint8>> WriteLocal(const ControlRigVariable& variable) const noexcept;
    // 핀 전체에 이어진 rig 변수를 읽는 노드다. Reroute는 지나간다. 없으면 ExchangeRigNone이다.
    uint32 VariableInto(uint32 pin) const noexcept;
    // 부르는 노드 node가 variable을 바깥 변수로 넘기면 불린 함수에서의 이름마다 한 번 out에 더한다.
    // 다른 rig의 함수에 넘기면 참이다.
    Result<bool> AddChanges(uint32 node, StringView variable, Array<Change>& out) const noexcept;
    // node가 rig의 변수 variable에 적는지다. 부르는 노드가 넘긴 것은 보지 않는다.
    bool WritesVariable(uint32 node, StringView variable) const noexcept;
    // 이 에셋의 함수를 부르는 노드면 그 함수의 items_ 번호다. 아니면 ExchangeRigNone이다.
    uint32 OwnCallee(uint32 node) const noexcept;
    const Item* ItemOf(uint32 graph) const noexcept {
        const uint32* const found = byGraph_.Find(graph);
        return found != nullptr ? &items_[*found] : nullptr;
    }

    Input input_;
    Allocator& allocator_;
    Array<Item> items_;
    HashMap<uint32, uint32> byGraph_;
    HashMap<Guid, uint32> byName_;
    // 함수마다 시작과 끝의 노드만 있는 문서다. 다른 에셋의 문서와 같은 방법으로 읽는다. 그래프의
    // 차례는 items_와 같다.
    nodegraph::GraphDocument document_;
};

} // namespace rocks::exchange_detail
