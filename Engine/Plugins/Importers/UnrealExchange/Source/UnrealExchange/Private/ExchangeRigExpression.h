#pragma once

#include "ExchangeRigDraft.h"
#include "ExchangeRigTypes.h"
#include "ExchangeRigValue.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::exchange_detail {

// UE 핀의 한 자리가 무엇으로 정해지는지다(Docs/Design/UnrealExchange 28.6절).
enum class ExchangeRigExpressionKind : uint8 {
    // 읽지 못했다. 놓을 자리는 타입의 기본값을 쓴다.
    Lost,
    // 덤프에 적힌 값이다.
    Constant,
    // Rocks 노드의 출력이나 그 성분이다.
    Output,
    // 구조의 칸마다 식 하나다. 구조의 배열이면 칸은 배열이다.
    Fields,
    // 배열의 원소마다 식 하나다.
    List
};

struct ExchangeRigExpression {
    ExchangeRigExpressionKind kind = ExchangeRigExpressionKind::Lost;
    ExchangeRigTypeRef type;
    // Constant의 값이다. 없는 값이면 타입의 기본값이다.
    JsonValue json;
    // Output의 핀이다. component는 그 안의 성분이고 전체면 비어 있다. 예: "Translation.X"
    ExchangeRigPort port;
    StringView component;
    // port 전체와 component의 Rocks 타입이다.
    nodegraph::PinTypeId portType = nodegraph::UnresolvedPinType;
    nodegraph::PinTypeId pinType = nodegraph::UnresolvedPinType;
    // 읽는 때마다 값이 다를 수 있다(변수). 바꾸는 노드를 읽는 쪽마다 따로 끼운다(28.7절).
    bool isLive = false;
    // Lost의 까닭이다. 비어 있으면 옮기지 못한 노드의 출력이라 다시 알리지 않는다.
    StringView reason;
    // Fields와 List의 아래 식이 있는 자리다.
    uint32 first = 0;
    uint32 count = 0;
};

// 식을 담고, 식의 안을 꺼내고, 식을 Rocks 노드의 입력에 놓는다. 필요하면 바꾸는 노드를 draft에
// 끼운다. 새 노드는 draft의 지금 주인의 것이다.
//
//   ExchangeRigExpressions expressions(draft, types, values, allocator);
//   auto value = expressions.Constant(json, type);
//   auto x = value ? expressions.Field(value.Value(), 0) : value;
//   if (!x) { return Result<void>::Failure(x.Error()); }
//   auto placed = expressions.Place(x.Value(), port);   // 거짓이면 LostReason()이 까닭이다
class ExchangeRigExpressions {
public:
    // 노드 하나로 이을 수 있는 원소의 수다.
    static constexpr usize MaxListPins = 64;

    // 인자는 모두 이 객체보다 오래 산다.
    ExchangeRigExpressions(ExchangeRigDraft& draft, const ExchangeRigTypes& types,
                           ExchangeRigValueReader& values, Allocator& allocator) noexcept
        : draft_(draft), types_(types), values_(values), allocator_(allocator), items_(allocator),
          children_(allocator), derived_(allocator), portTypes_(allocator) {
    }

    ExchangeRigExpressions(const ExchangeRigExpressions&) = delete;
    ExchangeRigExpressions& operator=(const ExchangeRigExpressions&) = delete;

    const ExchangeRigExpression& operator[](uint32 index) const noexcept {
        return items_[index];
    }

    // 아래의 만드는 함수는 모두 식의 번호를 준다. 오류: 할당과 이름의 오류.

    // reason은 정적인 글이다.
    Result<uint32> Lost(const ExchangeRigTypeRef& type, StringView reason) noexcept;
    Result<uint32> Constant(JsonValue json, const ExchangeRigTypeRef& type) noexcept;
    // node의 출력 pin이다. pin이 Any면 타입을 type에서 구한다.
    Result<uint32> Output(uint32 node, StringView pin, const ExchangeRigTypeRef& type,
                          bool isLive = false) noexcept;
    Result<uint32> Fields(const ExchangeRigTypeRef& type, Span<const uint32> fields) noexcept;
    Result<uint32> List(const ExchangeRigTypeRef& type, Span<const uint32> items) noexcept;
    // 값은 같고 UE의 타입만 다른 식이다(열거형과 수 사이).
    Result<uint32> Retyped(uint32 index, const ExchangeRigTypeRef& type) noexcept;
    // 타입 type의 칸(ExchangeRigTypes::Flatten의 차례)마다의 식 cells로 값 전체의 식을 만든다.
    Result<uint32> Compose(const ExchangeRigTypeRef& type, Span<const uint32> cells) noexcept;

    // 구조의 field번째 칸(ExchangeRigTypes::FieldAt의 차례)이다.
    Result<uint32> Field(uint32 index, uint32 field) noexcept;
    // 배열의 item번째 원소다. 배열보다 크면 기본값이다.
    Result<uint32> Item(uint32 index, uint32 item) noexcept;
    // 점으로 나뉜 자리로 내려간다. 배열에서 번호가 아닌 칸으로 내려가면 원소마다의 그 칸을 모은
    // 배열이다. 예: "Settings.Items.2.Weight", "Settings.Items.Weight"
    Result<uint32> Descend(uint32 index, StringView path) noexcept;
    // 칸 하나(ExchangeRigTypes::Flatten의 차례)다.
    Result<uint32> Cell(uint32 index, uint32 cell) noexcept;

    // 식 전체가 상수인지다.
    bool IsConstant(uint32 index) const noexcept;

    // 정수나 열거형인 식의 값 n을 values[n]으로 바꾼 값이다. type은 그 값의 Rocks 타입이고,
    // 열거형이면 values는 열거자의 값이다. values는 64개까지다.
    Result<uint32> Mapped(uint32 index, nodegraph::PinTypeId type,
                          Span<const double> values) noexcept;

    // 살아 있는 식(변수)을 처음 쓰일 때의 값 하나로 굳힌다. 살아 있는 부분마다 Constant 노드를
    // 거친다. 그런 부분이 없으면 index 그대로다.
    Result<uint32> Settle(uint32 index) noexcept;
    // 노드를 만들지 않고 내려간 자리의 식이다. 구조의 칸이 아니면 ExchangeRigNone이다.
    uint32 FindInside(uint32 index, StringView path) const noexcept;
    // 모든 칸이 변수 전체를 그대로 읽는지다. 입출력 핀에 이으면 그 변수가 바뀐다.
    bool IsLiveWhole(uint32 index) const noexcept;

    // 칸 하나의 식을 입력 port에 놓는다. 거짓이면 놓지 못했고 port에는 타입의 기본값이 있다. 까닭은
    // LostReason()이다. 오류: 할당과 이름의 오류.
    Result<bool> Place(uint32 index, const ExchangeRigPort& port) noexcept;

    StringView LostReason() const noexcept {
        return lostReason_;
    }

    // 놓는 값의 일부를 그대로 옮기지 못했다고 적는다.
    void MarkInexact() noexcept {
        isInexact_ = true;
    }

    // 놓은 값 가운데 그대로 옮기지 못한 것이 있었는지다. 부르면 지운다.
    bool TakeInexact() noexcept {
        const bool isInexact = isInexact_;
        isInexact_ = false;
        return isInexact;
    }

    // 놓은 상수 가운데 이름이 바뀐 요소의 옛 이름과 같은 것이 있었는지다. 부르면 지운다.
    bool TakeOldName() noexcept {
        const bool hasOldName = hasOldName_;
        hasOldName_ = false;
        return hasOldName;
    }

    // UE의 값 하나를 담는 Rocks의 타입이다. 구조면 UnresolvedPinType이다.
    nodegraph::PinTypeId PinTypeOf(const ExchangeRigTypeRef& type) const noexcept {
        Leaf leaf;
        return FindLeaf(type, leaf) ? leaf.type : nodegraph::UnresolvedPinType;
    }

    // 타입이 type인 Constant 노드다. 입력 Value를 준다. 출력은 Result다. 오류: 할당 실패.
    Result<ExchangeRigPort> AddConstantNode(nodegraph::PinTypeId type) noexcept;

    // Any 핀이면 식이 정한 타입, 아니면 핀의 타입이다. 모르면 UnresolvedPinType이다.
    nodegraph::PinTypeId OutputType(const ExchangeRigPort& port) const noexcept;

private:
    struct PortType {
        ExchangeRigPort port;
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
    };

    struct Leaf {
        ExchangeRigLeaf leaf = ExchangeRigLeaf::Float;
        JsonValue enumValues;
        // Rocks의 타입이다.
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
        bool isArray = false;
    };

    Result<uint32> Add(const ExchangeRigExpression& item) noexcept;
    Result<uint32> AddGroup(ExchangeRigExpressionKind kind, const ExchangeRigTypeRef& type,
                            Span<const uint32> children) noexcept;
    Result<uint32> ComposeAt(const ExchangeRigTypeRef& type, Span<const uint32> cells,
                             usize& next) noexcept;
    Result<uint32> OutputField(uint32 index, const ExchangeRigField& field) noexcept;
    // 앞에 만든 것이 있으면 그것이다. 살아 있는 식이면 언제나 새로 만든다.
    template <typename Make>
    Result<uint32> Derive(uint32 index, uint32 step, Make&& make) noexcept;
    bool FindLeaf(const ExchangeRigTypeRef& type, Leaf& out) const noexcept;
    Result<uint32> SettleOutput(uint32 index) noexcept;
    // 상수인 부분의 수와 이름을 out 뒤에 더한다. 나머지는 기본값이다.
    Result<void> Gather(uint32 index, const Leaf& leaf, ControlRigValue& out) noexcept;
    Result<void> GatherJson(JsonValue json, const Leaf& leaf, ControlRigValue& out) noexcept;
    Result<void> GatherFields(uint32 index, const Leaf& leaf, ControlRigValue& out) noexcept;
    static Result<void> AddDefault(RigValueType type, ControlRigValue& out) noexcept;

    Result<bool> PlaceConstant(uint32 index, const Leaf& leaf, const ExchangeRigPort& port,
                               nodegraph::PinTypeId portType) noexcept;
    Result<bool> PlaceOutput(const ExchangeRigExpression& item, const Leaf& leaf,
                             const ExchangeRigPort& port, nodegraph::PinTypeId portType) noexcept;
    // 열거형의 출력 from을 수로 바꿔 놓는다. item은 그 출력의 식이다.
    Result<bool> PlaceNumber(const ExchangeRigPort& from, const ExchangeRigExpression& item,
                             const Leaf& leaf, const ExchangeRigPort& port,
                             nodegraph::PinTypeId portType) noexcept;
    Result<bool> PlaceFields(uint32 index, const Leaf& leaf, const ExchangeRigPort& port,
                             nodegraph::PinTypeId portType) noexcept;
    Result<bool> PlaceElement(uint32 index, const ExchangeRigPort& port) noexcept;
    Result<bool> PlaceList(uint32 index, const Leaf& leaf, const ExchangeRigPort& port,
                           nodegraph::PinTypeId portType) noexcept;
    // 정수의 출력 from을 열거형의 핀 port에 잇는다. Rocks는 정수를 열거형으로 바꾸지 않으므로 값을
    // 고르는 노드를 거친다.
    Result<bool> PlaceEnumerator(const ExchangeRigPort& from, const Leaf& leaf,
                                 const ExchangeRigPort& port,
                                 nodegraph::PinTypeId portType) noexcept;
    // Index가 index인 Select 노드의 출력이다. n번째 값은 타입이 type인 상수 values[n]이다.
    Result<ExchangeRigPort> AddPick(const ExchangeRigPort& index, nodegraph::PinTypeId type,
                                    Span<const double> values) noexcept;
    // 타입이 정해진 Constant 노드에 놓고 그 출력을 port에 잇는다.
    Result<bool> PlaceThroughNode(uint32 index, const Leaf& leaf, const ExchangeRigPort& port,
                                  nodegraph::PinTypeId portType) noexcept;
    // 상수가 아닌 칸을 port의 성분에 놓는다.
    Result<bool> ConnectParts(uint32 index, const ExchangeRigPort& port) noexcept;
    Result<bool> PlaceLost(StringView reason, const Leaf& leaf, const ExchangeRigPort& port,
                           nodegraph::PinTypeId portType) noexcept;

    ExchangeRigDraft& draft_;
    const ExchangeRigTypes& types_;
    ExchangeRigValueReader& values_;
    Allocator& allocator_;
    Array<ExchangeRigExpression> items_;
    // Fields와 List의 아래 식의 번호다.
    Array<uint32> children_;
    // (식, 내려간 자리) → 앞에 만든 식이다.
    HashMap<uint64, uint32> derived_;
    // Any 출력의 정해진 타입이다.
    Array<PortType> portTypes_;
    StringView lostReason_;
    bool isInexact_ = false;
    bool hasOldName_ = false;
};

} // namespace rocks::exchange_detail
