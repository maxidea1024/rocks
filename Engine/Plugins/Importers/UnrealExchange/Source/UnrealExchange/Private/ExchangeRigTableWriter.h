#pragma once

#include "ExchangeRigAssembly.h"
#include "ExchangeRigNodeTable.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// 표의 대응(ExchangeRigNodeTable.h) 하나를 지금 UE 노드에 쓴다(Docs/Design/UnrealExchange 28.8절).
//
//   const StringView block = assembly.Table().Find(type);
//   if (!block.IsEmpty()) {
//       ExchangeRigTableWriter writer(assembly);
//       return writer.Write(block);
//   }
//
// 노드의 모양을 정하는 설정("when"과 노드의 속성)은 상수여야 한다. 이어진 설정이 하나이고 고를 수
// 있는 값이 적으면 값마다 만들어 두고 실행할 때 고른다.
//
// UE의 실행 노드가 낸 출력은 그 노드가 돈 자리의 값이다. Rocks의 실행 노드가 낸 것이 아니면 숨은
// 변수에 담는다.
class ExchangeRigTableWriter {
public:
    // 이어진 설정이 가질 수 있는 값의 수다.
    static constexpr usize MaxChoices = 8;

    // assembly는 이 객체보다 오래 산다.
    explicit ExchangeRigTableWriter(ExchangeRigAssembly& assembly) noexcept
        : assembly_(assembly), allocator_(assembly.GetAllocator()), lines_(allocator_),
          formulas_(allocator_), choicePath_(allocator_), names_(allocator_), anyTypes_(allocator_),
          steps_(allocator_), gives_(allocator_), variants_(allocator_) {
    }

    ExchangeRigTableWriter(const ExchangeRigTableWriter&) = delete;
    ExchangeRigTableWriter& operator=(const ExchangeRigTableWriter&) = delete;

    // 한 번만 부른다. 옮기지 못하면 assembly에 적는다. 오류: 표의 결함 InvalidArgument나 NotFound,
    // 이름과 할당의 오류.
    Result<void> Write(StringView block) noexcept;

private:
    // 만든 노드의 출력 하나다. expression은 UE에 그 타입이 없으면 ExchangeRigNone이다.
    struct Value {
        uint32 expression = ExchangeRigNone;
        ExchangeRigPort port;
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
        bool isInOut = false;
    };

    struct NodeName {
        StringView name;
        uint32 node = 0;
    };

    // Any 핀들이 함께 갖는 원소의 타입이다.
    struct AnyType {
        uint32 node = 0;
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
    };

    struct Give {
        ExchangeRigGive give;
        // 실행 노드의 출력인지와, 그 노드가 제자리에서 고친 핀인지다.
        bool isExecuted = false;
        bool isInOut = false;
    };

    // 이어진 설정의 값 하나로 만든 것이다.
    struct Variant {
        explicit Variant(Allocator& allocator) noexcept
            : condition(ExchangeRigNone), steps(allocator), gives(allocator) {
        }

        // 이 값인지를 보는 식이다. 마지막 것은 없다.
        uint32 condition;
        Array<uint32> steps;
        Array<Give> gives;
    };

    // 합친 노드에서 첫 두 입력의 자리에 놓을 것이다.
    struct Operands {
        StringView first;
        StringView second;
        uint32 previous = ExchangeRigNone;
        StringView next;
    };

    enum class SettingState : uint8 {
        Constant,
        Linked,
        Missing
    };

    Result<void> Read(StringView block) noexcept;
    // 대응에 나오지 않는 입력이 있으면 알린다.
    Result<void> WarnAboutUnknownPins() noexcept;
    Result<void> Stop(ExchangeRigNodeProblem problem, StringView reason) noexcept;

    // line의 아래 줄들의 끝이다.
    usize BodyEnd(usize line) const noexcept;
    const ExchangeRigFormula& FormulaAt(uint32 index) const noexcept {
        return assembly_.Formulas()[index];
    }

    ExchangeRigReading With(const ExchangeRigReading& place, uint32 formula) const noexcept {
        ExchangeRigReading reading = place;
        reading.formula = formula;
        return reading;
    }

    // --- 설정 ---

    // 상수여야 하는 식이다. Constant면 out에 값이 있고, Missing이면 핀이나 대응하는 값이 없다.
    Result<SettingState> ReadSetting(const ExchangeRigReading& reading, JsonValue& out) noexcept;
    // "any(설정 …)"는 하나라도 참이면 참이고, "pick(설정, 참일 때, 거짓일 때)"는 고른 쪽이다.
    Result<SettingState> ReadJoinedSetting(const ExchangeRigReading& reading,
                                           JsonValue& out) noexcept;
    // "each"가 도는 원소의 수다. 배열이 통째로 이어져 있으면 노드를 실패로 적는다.
    // "typeOf(핀)"은 값의 UE 타입의 이름이고(예: "FVector"), "isArray(핀)"은 배열인지다.
    Result<SettingState> ReadTypeSetting(const ExchangeRigReading& reading,
                                         JsonValue& out) noexcept;
    // "isRead(핀)"은 UE 출력을 읽는 노드가 있는지, "hasMany(핀)"은 배열의 원소가 둘 이상일 수
    // 있는지다. "isLongerThan(핀, 수)"는 적힌 원소가 그 수보다 많은지다. 통째로 이어진 배열은
    // 모른다.
    Result<SettingState> ReadUseSetting(const ExchangeRigReading& reading, JsonValue& out) noexcept;
    // "columns(핀, 칸…)"은 구조의 배열에서 적은 칸만 담은 값이다. 다른 칸은 이어져 있어도 된다.
    Result<SettingState> ReadColumns(const ExchangeRigReading& reading, JsonValue& out) noexcept;
    Result<uint32> CountItems(StringView name) noexcept;
    // 배열의 핀 pin에 적히거나 이어진 원소의 수다. 통째로 이어져 있으면 isLinked가 참이다.
    Result<uint32> CountKnownItems(uint32 pin, bool& isLinked) noexcept;
    // 값이 정해지지 않은 설정을 찾아 choice에 둔다.
    Result<void> FindChoice(usize first, usize end, const ExchangeRigReading& place) noexcept;
    Result<void> FindChoiceIn(const ExchangeRigReading& reading) noexcept;
    Result<void> AddChoice(const ExchangeRigReading& reading) noexcept;
    // 고를 수 있는 값들이다. 비어 있으면 고를 수 없다.
    Result<void> ListChoices(Array<JsonValue>& out) noexcept;
    Result<uint32> AddCondition(JsonValue value) noexcept;

    // --- 줄 ---

    Result<void> Run(usize first, usize end, const ExchangeRigReading& place) noexcept;
    Result<void> RunWhen(usize line, const ExchangeRigReading& place) noexcept;
    // "when" line의 아래에 경고만 있는지다. 그 설정은 이어져 있어도 된다. 다를 수 있으므로 알린다.
    bool OnlyWarns(usize line) const noexcept;
    Result<void> RunEach(usize line, const ExchangeRigReading& place) noexcept;
    Result<void> RunGive(usize line, const ExchangeRigReading& place) noexcept;
    Result<void> RunDrop(usize line, const ExchangeRigReading& place) noexcept;
    Result<bool> MatchesAny(JsonValue value, StringView words) const noexcept;

    // --- 노드 ---

    Result<uint32> MakeNode(const ExchangeRigReading& reading) noexcept;
    Result<uint32> AddNode(const ExchangeRigReading& reading) noexcept;
    Result<void> Place(const ExchangeRigReading& argument, uint32 node,
                       const ExchangeRigPort& port) noexcept;
    Result<void> PlaceValue(const Value& value, uint32 node, const ExchangeRigPort& port,
                            nodegraph::PinTypeId type) noexcept;
    // 합친 노드의 입력을 바꾼 식이다. 앞의 결과면 거짓이다.
    Result<bool> Retarget(ExchangeRigReading& argument) noexcept;
    // 식이 읽는 값의 Rocks 타입이다. 모르면 UnresolvedPinType이다.
    Result<nodegraph::PinTypeId> TypeOf(const ExchangeRigReading& reading) noexcept;
    // node의 Any 핀 pin에 type의 값을 이으면 정해지는 타입을 적는다.
    void SetAnyType(uint32 node, nodegraph::PinTypeId pin, nodegraph::PinTypeId type) noexcept;
    nodegraph::PinTypeId FindAnyType(uint32 node) const noexcept;
    // 앞에서 이름을 붙인 노드다. 없으면 ExchangeRigNone이다.
    uint32 FindNode(StringView path) const noexcept;
    Result<Value> ReadMade(uint32 node, StringView pin, StringView inner) noexcept;
    Result<Value> ReadMadePath(uint32 node, StringView path) noexcept;
    Result<Value> ReadFirstOutput(uint32 node) noexcept;

    // --- 결과 ---

    Result<void> WriteAggregate() noexcept;
    Result<void> WriteVariant(Variant& variant) noexcept;
    Result<void> WriteVariants() noexcept;
    // 고른 값마다의 출력 pin을 하나로 모은다.
    Result<void> JoinValues(uint32 pin, Span<const ExchangeRigTypeRef> cells) noexcept;
    Result<void> JoinSteps(uint32 pin, Span<const ExchangeRigTypeRef> cells) noexcept;
    Result<void> WriteBranches() noexcept;
    Result<uint32> ComposeVariant(const Variant& variant, uint32 pin) noexcept;
    Result<void> CollectGives(const Variant& variant, uint32 pin, Array<ExchangeRigGive>& out,
                              bool& isExecuted, bool& isInOut) const noexcept;
    bool IsExecuted() const noexcept;

    ExchangeRigAssembly& assembly_;
    Allocator& allocator_;
    Array<ExchangeRigTableLine> lines_;
    // 줄마다의 식이다. 식이 없는 줄은 ExchangeRigNoFormula다.
    Array<uint32> formulas_;

    // 이어진 설정이다. pin이 ExchangeRigNone이면 없다. choiceValue_는 지금 만드는 값이다.
    uint32 choicePin_ = ExchangeRigNone;
    String choicePath_;
    ExchangeRigReading choiceReading_;
    JsonValue choiceValue_;

    Operands operands_;
    Array<NodeName> names_;
    Array<AnyType> anyTypes_;
    Array<uint32> steps_;
    Array<Give> gives_;
    Array<Variant> variants_;
    bool isStopped_ = false;
};

} // namespace rocks::exchange_detail
