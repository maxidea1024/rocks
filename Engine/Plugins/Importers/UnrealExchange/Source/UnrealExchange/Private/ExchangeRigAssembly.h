#pragma once

#include "ExchangeRigDraft.h"
#include "ExchangeRigExecutionOrder.h"
#include "ExchangeRigExpression.h"
#include "ExchangeRigFailures.h"
#include "ExchangeRigGraphSource.h"
#include "ExchangeRigTypes.h"
#include "ExchangeRigValue.h"
#include "ExchangeRigVariables.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// 그래프를 만들 때 함께 보는 것이다. 모두 ExchangeRigAssembly보다 오래 산다.
struct ExchangeRigAssemblyInput {
    const ExchangeRigGraphSource& source;
    const ExchangeRigExecutionOrder& order;
    const ExchangeRigTypes& types;
    ExchangeRigVariables& variables;
    ExchangeRigValueReader& values;
    ExchangeRigFailures& failures;
    // UE 그래프마다 노드의 자리에 더하는 값이다.
    Span<const Vec2> offsets;
};

// UE 그래프를 Rocks 노드로 만드는 한 번의 시도다(Docs/Design/UnrealExchange 27.6절–27.8절). 옮기지
// 못한 노드가 새로 나오면 버리고 처음부터 다시 만든다.
//
// 두 단계다. 먼저 규칙(ExchangeRigRules.h)이 UE 노드마다 Rocks 노드를 만들고 출력의 식을 적는다.
// 입력은 놓을 자리만 적어 두었다가 출력의 식이 모두 정해진 뒤 Finish가 한꺼번에 놓는다.
//
// 규칙은 이렇게 쓴다. 이름은 모두 지금 UE 노드의 핀이다:
//   auto node = assembly.Add(ControlRigBranchNodeKey);
//   if (!node) { return Result<void>::Failure(node.Error()); }
//   auto done = assembly.Enter(node.Value());
//   done = done ? assembly.Input("Condition", node.Value(), "Condition") : Move(done);
//   return done ? assembly.Exit("True", node.Value(), "True") : Move(done);
//
// 노드의 번호는 ExchangeRigGraphSource::Nodes()의 것, 핀의 번호는 Pins()의 것이다. 오류는 모두
// 할당과 이름의 오류다. 옮기지 못한 것은 오류가 아니라 failures에 적힌다.
class ExchangeRigAssembly {
public:
    ExchangeRigAssembly(const ExchangeRigAssemblyInput& input, ExchangeRigDraft& draft,
                        Allocator& allocator) noexcept
        : source_(input.source), order_(input.order), variables_(input.variables),
          types_(input.types), failures_(input.failures), offsets_(input.offsets), draft_(draft),
          expressions_(draft, input.types, input.values, allocator), allocator_(allocator),
          outputs_(allocator), sharesInput_(allocator), entries_(allocator), exits_(allocator),
          executeLinks_(allocator), placements_(allocator), computed_(allocator),
          inserts_(allocator), copied_(allocator), inexact_(allocator), oldNames_(allocator) {
    }

    ExchangeRigAssembly(const ExchangeRigAssembly&) = delete;
    ExchangeRigAssembly& operator=(const ExchangeRigAssembly&) = delete;

    // 규칙을 부르기 전에 한 번 부른다.
    Result<void> Prepare() noexcept;
    // 이제부터 만드는 것은 UE 노드 node의 것이다.
    void Begin(uint32 node) noexcept;
    // 값을 함께 쓰는 핀을 맞추고, 실행 줄을 잇고, 입력을 놓는다.
    Result<void> Finish() noexcept;

    // --- 규칙이 쓰는 것 ---

    const ExchangeRigSourceNode& Node() const noexcept {
        return source_.Nodes()[node_];
    }

    const ExchangeRigGraphSource& Source() const noexcept {
        return source_;
    }

    const ExchangeRigTypes& Types() const noexcept {
        return types_;
    }

    ExchangeRigVariables& Variables() noexcept {
        return variables_;
    }

    ExchangeRigDraft& Draft() noexcept {
        return draft_;
    }

    ExchangeRigExpressions& Expressions() noexcept {
        return expressions_;
    }

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // 지금 노드의 핀의 번호다. 없으면 ExchangeRigNone이다.
    uint32 FindPin(StringView name) const noexcept;
    // 지금 노드의 실행 핀이다. 출력이면 Completed가 아닌 첫 핀이다.
    uint32 FindExecutePin(bool isOutput) const noexcept;
    // 핀 전체나 그 안으로 들어오는 연결이 있는지다.
    bool IsLinked(uint32 pin) const noexcept {
        return !source_.LinksInto(pin).IsEmpty();
    }

    // 지금 노드가 노드가 되지 않고 식으로 풀리는지다.
    bool IsExpression() const noexcept;
    // 실행 출력의 배열 pin에서 이어진 원소의 번호를 작은 것부터 out에 더한다.
    Result<void> LinkedExits(uint32 pin, Array<uint32>& out) const noexcept;

    // 핀의 값의 타입을 칸으로 펼친다. 거짓이면 Rocks에 없는 타입이고 노드를 실패로 적었다.
    Result<bool> CellsOf(StringView pin, Array<ExchangeRigTypeRef>& cells) noexcept;

    Result<uint32> Add(StringView key, Span<const uint8> properties = {}) noexcept {
        return draft_.Add(key, properties);
    }

    // 실행 줄이 made의 Execute로 들어온다.
    Result<void> Enter(uint32 made) noexcept;
    // UE의 실행 출력 pin(배열이면 item번째)은 made의 port다.
    Result<void> Exit(uint32 pin, uint32 item, uint32 made, StringView port) noexcept;
    Result<void> Exit(StringView pin, uint32 made, StringView port) noexcept {
        return Exit(FindPin(pin), ExchangeRigNone, made, port);
    }

    // 실행 노드 여럿을 차례로 잇고 앞뒤를 실행 줄에 놓는다. made는 비어 있지 않다.
    Result<void> Chain(Span<const uint32> made) noexcept;

    // UE의 입력 pin의 cell번째 칸을 made의 port에 놓는다. item을 주면 배열의 원소 하나의 칸이다.
    Result<void> Input(StringView pin, uint32 made, StringView port, uint32 cell = 0,
                       uint32 item = ExchangeRigNone) noexcept;

    // made의 출력 port의 식이다.
    Result<uint32> Value(uint32 made, StringView port, const ExchangeRigTypeRef& type,
                         bool isLive = false) noexcept {
        return expressions_.Output(made, port, type, isLive);
    }

    // UE의 출력 pin은 칸마다의 식 cells다.
    Result<void> Output(StringView pin, Span<const uint32> cells) noexcept;
    // 입출력 핀 pin을 값 노드로 셈했다. 결과 cells를 이어진 변수에 되적는다. 실행 줄의 자리도
    // 여기서 생긴다.
    Result<void> WriteBack(StringView pin, Span<const uint32> cells) noexcept;

    // 지금 노드를 옮기지 못한다. reason은 정적인 영어 문장이다.
    Result<void> Fail(ExchangeRigNodeProblem problem, StringView reason) noexcept {
        return failures_.Add(node_, problem, reason);
    }

    // --- 만든 뒤에 보는 것 ---

    // 새 실행 노드 made를 실행 출력 exit의 바로 뒤에 넣는다.
    Result<void> InsertAfter(const ExchangeRigPort& exit, uint32 made) noexcept;

    // 이벤트 노드 event에서 나가는 실행 연결의 번호다. 이어진 것이 없으면 ExchangeRigNone이다.
    uint32 FindEventEdge(uint32 event) const noexcept;

    // 상수를 그대로 옮기지 못한 UE 노드와, 이름이 바뀐 요소의 옛 이름과 같은 상수가 있는 UE
    // 노드다. 같은 노드가 여러 번 있을 수 있다.
    Span<const uint32> InexactNodes() const noexcept {
        return inexact_.View();
    }

    Span<const uint32> OldNameNodes() const noexcept {
        return oldNames_.View();
    }

    // 입출력 핀이 변수나 출력의 일부에 이어져 사본을 고치는 UE 노드다.
    Span<const uint32> CopiedNodes() const noexcept {
        return copied_.View();
    }

private:
    friend class ExchangeRigSharedValues;

    struct Placement {
        // 읽는 UE 노드다.
        uint32 node = 0;
        // 이미 만든 식이다. 없으면 아래의 핀을 읽는다.
        uint32 expression = ExchangeRigNone;
        uint32 pin = 0;
        uint32 item = ExchangeRigNone;
        uint32 cell = 0;
        ExchangeRigPort target;
    };

    // WriteBack이 적은 것이다.
    struct Computed {
        uint32 node = 0;
        uint32 pin = 0;
        uint32 expression = 0;
    };

    struct Insert {
        ExchangeRigPort place;
        uint32 made = 0;
        bool isBefore = false;
    };

    static uint64 ExitKey(uint32 pin, uint32 item) noexcept {
        return (static_cast<uint64>(pin) << 32) | item;
    }

    // --- 읽기 ---

    // 핀 안의 자리 path의 타입과 덤프의 값이다. 거짓이면 그런 자리가 없다.
    bool Walk(uint32 pin, StringView path, ExchangeRigTypeRef& type,
              JsonValue& json) const noexcept;
    // 받는 핀의 자리에 들어오는 값이다.
    Result<uint32> ReadInput(uint32 pin, StringView path, uint32 depth) noexcept;
    // 자리의 안쪽에만 연결이 있을 때 칸이나 원소마다 읽는다.
    Result<uint32> ReadParts(uint32 pin, StringView path, const ExchangeRigTypeRef& type,
                             usize itemCount, uint32 depth) noexcept;
    // 내는 핀의 자리의 값이다.
    Result<uint32> ReadOutput(const ExchangeRigPinPlace& place, uint32 depth) noexcept;
    // 노드가 되지 않고 다른 핀의 값을 그대로 내는 핀이면 그 핀의 번호다. 없으면
    // ExchangeRigNone이다. isCast면 타입만 바뀐다.
    uint32 FindAlias(uint32 pin, uint32 node, bool& isCast) const noexcept;
    bool IsLoopIndexAfter(const ExchangeRigPinPlace& place) const noexcept;

    // --- 마무리 ---

    Result<void> ConnectExecution() noexcept;
    // 실행 연결 link가 닿는 Rocks의 입력이다. 노드가 없는 UE 노드는 건너뛴다.
    ExchangeRigPort FollowExecution(uint32 link) const noexcept;
    Result<void> InsertBefore(const ExchangeRigPort& entry, uint32 made) noexcept;
    Result<void> ApplyInserts() noexcept;
    Result<void> ApplyPlacements() noexcept;
    Result<void> Place(const Placement& placement) noexcept;

    const ExchangeRigGraphSource& source_;
    const ExchangeRigExecutionOrder& order_;
    ExchangeRigVariables& variables_;
    const ExchangeRigTypes& types_;
    ExchangeRigFailures& failures_;
    Span<const Vec2> offsets_;
    ExchangeRigDraft& draft_;
    ExchangeRigExpressions expressions_;
    Allocator& allocator_;
    // UE 핀마다의 출력의 식이다.
    Array<uint32> outputs_;
    // 출력으로 읽어도 이어진 입력을 읽는 입출력 핀이다.
    Array<bool> sharesInput_;
    // UE 노드마다 실행 줄이 들어가는 핀이다.
    Array<ExchangeRigPort> entries_;
    // (실행 출력 핀, 원소) → Rocks의 실행 출력이다.
    HashMap<uint64, ExchangeRigPort> exits_;
    // (실행 출력 핀, 원소) → UE의 연결이다.
    HashMap<uint64, uint32> executeLinks_;
    Array<Placement> placements_;
    Array<Computed> computed_;
    Array<Insert> inserts_;
    Array<uint32> copied_;
    Array<uint32> inexact_;
    Array<uint32> oldNames_;
    uint32 node_ = 0;
    // 지금 입력을 읽는 UE 노드다.
    uint32 reader_ = 0;
};

} // namespace rocks::exchange_detail
