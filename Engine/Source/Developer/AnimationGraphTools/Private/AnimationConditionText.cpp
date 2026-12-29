#include "AnimationNodeNames.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationPinType.h>
#include <AnimationGraphTools/AnimationConditionText.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 조건의 결과에서 간선을 거꾸로 따라가며 글을 짓는다.
namespace rocks {

namespace animation_condition_text {

// 결과에서 푸는 연산과 함수의 단계다.
constexpr uint32 MaxOperations = 2;
// 이 글에서 지나가는 타입 변환의 수다. 그린 문서에서는 간선마다 하나라 닿지 않고, 고친 파일에서
// 변환이 자기에게 돌 때 멈춘다.
constexpr uint32 MaxConversions = 8;
// 함수 하나에 보이는 입력의 수다. 게임의 노드는 핀이 많을 수 있다.
constexpr usize MaxShownArguments = 8;

constexpr TextLiteral Shortened = Invariant("…");
constexpr TextLiteral Unreadable = Invariant("?");

// 기호나 낱말로 쓰는 노드다. 키는 그대로이거나 뒤에 ".타입"이 붙는다.
struct ConditionOperator {
    StringView key;
    TextLiteral pattern;
    bool isUnary = false;
};

constexpr ConditionOperator Operators[] = {
    {"Animation.And", Loc("AnimationCondition.And", "{Left} and {Right}",
                          {.note = "Both conditions must be true. Example: Grounded and Moving"})},
    {"Animation.Or", Loc("AnimationCondition.Or", "{Left} or {Right}",
                         {.note = "One condition must be true. Example: Falling or Swimming"})},
    {"Animation.Not",
     Loc("AnimationCondition.Not", "not {Value}",
         {.note = "The condition must be false. Example: not Jumping"}),
     true},
    {"Animation.Less", Invariant("{Left} < {Right}")},
    {"Animation.LessEqual", Invariant("{Left} <= {Right}")},
    {"Animation.Greater", Invariant("{Left} > {Right}")},
    {"Animation.GreaterEqual", Invariant("{Left} >= {Right}")},
    {"Animation.Equal", Invariant("{Left} == {Right}")},
    {"Animation.NotEqual", Invariant("{Left} != {Right}")},
    {"Animation.Add", Invariant("{Left} + {Right}")},
    {"Animation.Subtract", Invariant("{Left} - {Right}")},
    {"Animation.Multiply", Invariant("{Left} * {Right}")},
    {"Animation.Divide", Invariant("{Left} / {Right}")},
};

// 핀이 아니라 속성으로 무엇을 읽을지 정하는 노드와 그 속성이다. 비어 있는 것은 쓰지 않는다.
struct ConditionNameFields {
    StringView key;
    StringView fields[3];
};

constexpr ConditionNameFields NameFields[] = {
    {AnimationStateSecondsNodeKey, {AnimationNodeMachineField}},
    {AnimationStateWeightNodeKey, {AnimationNodeMachineField, AnimationNodeStateField}},
    {AnimationStateRemainingSecondsNodeKey, {AnimationNodeMachineField, AnimationNodeStateField}},
    {AnimationStateRemainingFractionNodeKey, {AnimationNodeMachineField, AnimationNodeStateField}},
    {AnimationTransitionRequestedNodeKey, {AnimationNodeNameField}},
    {AnimationPoseCurveNodeKey, {AnimationNodeNameField}},
    {AnimationSyncBetweenMarkersNodeKey, {"syncGroup", "previous", "next"}},
    {AnimationSyncMarkerPassedNodeKey, {"syncGroup", "marker"}},
    {AnimationSyncMarkerTimeNodeKey, {"syncGroup", "marker"}},
};

// 타입마다 있는 노드의 표시 이름 끝에 붙는 것이다. 글에서는 뺀다.
constexpr StringView TypeSuffixes[] = {" (Boolean)", " (Integer)", " (Float)",
                                       " (Vector2)", " (Vector3)", " (Name)"};

// 입력이 앞에 놓인 count개뿐인가.
bool HasOnlyLeadingInputs(Span<const AnimationNodePin> pins, usize count) noexcept {
    usize inputs = 0;
    for (usize index = 0; index < pins.Size(); ++index) {
        if (pins[index].input) {
            if (index >= count) {
                return false;
            }

            ++inputs;
        }
    }

    return inputs == count;
}

// 게임의 노드도 같은 말로 시작하는 키를 쓸 수 있으므로 핀까지 맞아야 한다.
const ConditionOperator* FindOperator(StringView key, Span<const AnimationNodePin> pins) noexcept {
    for (const ConditionOperator& each : Operators) {
        const usize length = each.key.ByteCount();
        if (key == each.key ||
            (key.ByteCount() > length && key.StartsWith(each.key) && key.Data()[length] == '.')) {
            return HasOnlyLeadingInputs(pins, each.isUnary ? 1 : 2) ? &each : nullptr;
        }
    }

    return nullptr;
}

StringView WithoutTypeSuffix(StringView name) noexcept {
    for (const StringView suffix : TypeSuffixes) {
        if (name.EndsWith(suffix)) {
            return name.LeftBytesAtCodePoint(name.ByteCount() - suffix.ByteCount());
        }
    }

    return name;
}

// 결과에서 이 입력까지 지나온 것의 수다.
struct ConditionDepth {
    // 연산과 함수다.
    uint32 operations = 0;
    // 저절로 들어간 타입 변환이다.
    uint32 conversions = 0;
};

// 글 하나와, 다른 연산의 안에 들어갈 때 괄호가 있어야 하는지다.
struct ConditionPhrase {
    Text text;
    bool isOperation = false;
};

// 입력 핀 하나다. pin이 비었으면 하나뿐인 입력이다(재경유).
struct ConditionPlace {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
    Name pin;

    bool operator==(const ConditionPlace& other) const noexcept {
        return graph == other.graph && node == other.node && pin == other.pin;
    }
};

// 입력 핀에서 재경유와 접힌 그래프를 지나 닿은 곳이다.
struct ConditionSource {
    // 값을 주는 노드다. 없으면 nullptr이다.
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
    Name pin;
    // 노드 없이 끝난 길에 적힌 값이다. 받는 핀의 값보다 먼저 쓴다.
    Span<const uint8> value;
    // 돌고 도는 길이다.
    bool isLoop = false;
};

class ConditionWriter {
public:
    using Written = Result<ConditionPhrase>;

    ConditionWriter(const nodegraph::GraphReadView& view, const AnimationGraphCatalog& catalog,
                    Allocator& allocator) noexcept
        : view_(view), catalog_(catalog), allocator_(allocator) {
    }

    // graph의 결과 노드 output에 이어진 것을 쓴다.
    Result<void> WriteResult(const nodegraph::Graph& graph, const nodegraph::GraphNode& output,
                             const AnimationNodeType& type, AnimationConditionText& out) noexcept {
        const AnimationNodePin& pin = type.pins[0];
        auto key = view_.Registry().Names().TryIntern(pin.key);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        const ConditionPlace place{&graph, &output, key.Value()};
        const ConditionSource source = Follow(place);
        out.isConnected = source.node != nullptr || source.isLoop;
        if (out.isConnected) {
            auto phrase = WriteSource(place, pin, source, ConditionDepth{});
            if (!phrase) {
                return Result<void>::Failure(phrase.Error());
            }

            out.text = Move(phrase.Value().text);
            return Result<void>::Success();
        }

        const Span<const uint8> record = source.value.IsEmpty() ? ValueAt(place) : source.value;
        bool isTrue = pin.defaultValue.AsBool();
        if (!record.IsEmpty()) {
            auto fields = ReadAnimationValueFields(AnimationValueType::Bool, record, allocator_);
            if (!fields) {
                out.text = Unreadable;
                return fields.Error() == ErrorCode::OutOfMemory
                           ? Result<void>::Failure(fields.Error())
                           : Result<void>::Success();
            }

            isTrue = fields.Value().boolValue;
        }

        out.text = isTrue ? Loc("AnimationCondition.Always", "Always",
                                {.note = "The condition of a transition is always true."})
                          : Loc("AnimationCondition.Never", "Never (no condition)",
                                {.note = "Nothing is connected to the condition of a transition, "
                                         "so it never happens."});
        return Result<void>::Success();
    }

private:
    const nodegraph::GraphEdge* FindEdge(const ConditionPlace& place) const noexcept {
        for (const nodegraph::GraphEdge& edge : view_.EdgesInto(*place.graph, place.node->id)) {
            if (place.pin.IsNone() || edge.toPin == place.pin) {
                return &edge;
            }
        }

        return nullptr;
    }

    // 핀에 적은 값이다. 적지 않았으면 비어 있다.
    static Span<const uint8> ValueAt(const ConditionPlace& place) noexcept {
        for (const nodegraph::PinValueEntry& entry : place.node->inputDefaults) {
            if (place.pin.IsNone() || entry.pin == place.pin) {
                return entry.value.bytes.View();
            }
        }

        return {};
    }

    // node의 출력 pin이 재경유나 접힌 그래프의 것이면 그 값이 오는 입력 핀을 out에 담는다.
    bool StepThrough(const nodegraph::Graph& graph, const nodegraph::GraphNode& node, Name pin,
                     ConditionPlace& out) const noexcept {
        const nodegraph::NodeTypeRegistry& registry = view_.Registry();
        if (registry.IsReroute(node.type)) {
            out = ConditionPlace{&graph, &node, Name()};
            return true;
        }

        if (registry.IsGraphInput(node.type)) {
            const nodegraph::Graph* owner = nodegraph::FindOwnerGraph(view_.Document(), graph);
            const nodegraph::GraphNode* collapsed =
                owner != nullptr ? view_.FindNode(*owner, graph.ownerNode) : nullptr;
            out = ConditionPlace{owner, collapsed, pin};
            return collapsed != nullptr;
        }

        if (!registry.IsCollapsed(node.type)) {
            return false;
        }

        for (const nodegraph::Graph& inner : view_.Document().graphs) {
            if (inner.role != nodegraph::GraphRole::Collapsed || !(inner.ownerNode == node.id)) {
                continue;
            }

            for (const nodegraph::GraphNode& each : inner.nodes) {
                if (registry.IsGraphOutput(each.type)) {
                    out = ConditionPlace{&inner, &each, pin};
                    return true;
                }
            }
        }

        return false;
    }

    // 길이 노드 없이 끝나면 값은 컴파일러가 접힌 그래프를 펼 때와 같다: 끝에 적은 값, 없으면
    // 지나온 자리 가운데 끝에 가까운 접힌 노드의 핀에 적은 값이다. 재경유를 만나면 그 값에서
    // 그치고, 안쪽 결과 핀의 값은 끝일 때만 쓴다.
    ConditionSource Follow(ConditionPlace place) const noexcept {
        ConditionSource out;
        Span<const uint8> passed;
        // 고친 파일에는 도는 길이 있을 수 있다. 지난 자리 하나를 점점 드물게 바꿔 적어 두고 다시
        // 만나는지 본다.
        ConditionPlace mark = place;
        uint64 untilMark = 1;
        for (uint64 step = 0;; ++step) {
            const nodegraph::GraphEdge* edge = FindEdge(place);
            const nodegraph::GraphNode* from =
                edge != nullptr ? view_.FindNode(*place.graph, edge->fromNode) : nullptr;
            if (from == nullptr) {
                const Span<const uint8> last = step != 0 ? ValueAt(place) : Span<const uint8>();
                out.value = last.IsEmpty() ? passed : last;
                return out;
            }

            ConditionPlace next;
            if (!StepThrough(*place.graph, *from, edge->fromPin, next)) {
                out.graph = place.graph;
                out.node = from;
                out.pin = edge->fromPin;
                return out;
            }

            if (next == mark) {
                out.isLoop = true;
                return out;
            }

            place = next;
            if (view_.Registry().IsReroute(place.node->type)) {
                passed = ValueAt(place);
            } else if (view_.Registry().IsCollapsed(place.node->type)) {
                const Span<const uint8> value = ValueAt(place);
                passed = value.IsEmpty() ? passed : value;
            }

            if (step + 1 == untilMark) {
                mark = place;
                untilMark *= 2;
            }
        }
    }

    static Written Phrase(Text&& text, bool isOperation = false) noexcept {
        return Written::Success(ConditionPhrase{.text = Move(text), .isOperation = isOperation});
    }

    // 할당 실패만 오류다. 그 밖에는 fallback을 보인다.
    static Written PhraseUnless(ErrorCode error, Text&& fallback) noexcept {
        return error == ErrorCode::OutOfMemory ? Written::Failure(error) : Phrase(Move(fallback));
    }

    Written WriteInput(const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                       const AnimationNodePin& pin, ConditionDepth depth) noexcept {
        auto key = view_.Registry().Names().TryIntern(pin.key);
        if (!key) {
            return Written::Failure(key.Error());
        }

        const ConditionPlace place{&graph, &node, key.Value()};
        return WriteSource(place, pin, Follow(place), depth);
    }

    Written WriteSource(const ConditionPlace& place, const AnimationNodePin& pin,
                        const ConditionSource& source, ConditionDepth depth) noexcept {
        if (source.isLoop) {
            return Phrase(Shortened);
        }

        if (source.node != nullptr) {
            return WriteNode(source, depth);
        }

        const Span<const uint8> record = source.value.IsEmpty() ? ValueAt(place) : source.value;
        if (!record.IsEmpty()) {
            return WriteRecord(pin.type, record);
        }

        AnimationValueFields fields;
        fields.boolValue = pin.type == AnimationPinType::Bool && pin.defaultValue.AsBool();
        fields.intValue = pin.type == AnimationPinType::Int ? pin.defaultValue.AsInt() : 0;
        for (uint32 index = 0; index < AnimationValueSlot::ComponentCount; ++index) {
            fields.components[index] = pin.defaultValue.Component(index);
        }

        return WriteValue(pin.type, fields);
    }

    Written WriteRecord(AnimationPinType pinType, Span<const uint8> record) noexcept {
        if (!IsAnimationValuePin(pinType)) {
            return Phrase(Unreadable);
        }

        auto fields = ReadAnimationValueFields(ToAnimationValueType(pinType), record, allocator_);
        return fields ? WriteValue(pinType, fields.Value())
                      : PhraseUnless(fields.Error(), Unreadable);
    }

    Written WriteValue(AnimationPinType type, const AnimationValueFields& fields) noexcept {
        StringBuilder<> text(allocator_);
        Result<void> written = Result<void>::Success();
        switch (type) {
        case AnimationPinType::Bool:
            return Phrase(fields.boolValue ? Invariant("true") : Invariant("false"));
        case AnimationPinType::Int:
            written = text.TryAppendFormat("{}", fields.intValue);
            break;
        case AnimationPinType::Float:
            written = text.TryAppendFormat("{}", fields.components[0]);
            break;
        case AnimationPinType::Vec2:
            written = text.TryAppendFormat("({}, {})", fields.components[0], fields.components[1]);
            break;
        case AnimationPinType::Vec3:
            written = text.TryAppendFormat("({}, {}, {})", fields.components[0],
                                           fields.components[1], fields.components[2]);
            break;
        case AnimationPinType::Name:
            written = text.TryAppendFormat("\"{}\"", fields.name);
            break;
        case AnimationPinType::Pose:
        case AnimationPinType::State:
        case AnimationPinType::Transition:
            return Phrase(Unreadable);
        }

        return written ? Phrase(Text::FromValue(text.View())) : Written::Failure(written.Error());
    }

    Written WriteNode(const ConditionSource& source, ConditionDepth depth) noexcept {
        const nodegraph::GraphNode& node = *source.node;
        const AnimationNodeType* type = catalog_.Find(node.type);
        if (type == nullptr) {
            auto name = view_.Registry().Names().Acquire(node.type);
            return name ? Phrase(Text::FromValue(name.Value().View()))
                        : Written::Failure(name.Error());
        }

        const StringView displayName = WithoutTypeSuffix(type->displayName);
        if (type->kind == AnimationNodeKind::Parameter) {
            auto name = ReadAnimationNodeName(node, *type, allocator_);
            if (!name || name.Value().IsEmpty()) {
                return name ? Phrase(Text::FromValue(displayName))
                            : PhraseUnless(name.Error(), Text::FromValue(displayName));
            }

            return Phrase(Text::FromValue(name.Value()));
        }

        if (type->kind == AnimationNodeKind::Constant) {
            return WriteRecord(type->pins[0].type, node.properties.bytes.View());
        }

        AnimationNodePinList pins(allocator_);
        if (auto collected =
                CollectAnimationNodePins(*type, node.properties.bytes.View(), allocator_, pins);
            !collected) {
            return PhraseUnless(collected.Error(), Text::FromValue(displayName));
        }

        // 저절로 바꾸는 노드는 화면에서도 간선의 일부로 본다.
        if (const AnimationNodePin* converted = FindConverted(node.type, pins.View())) {
            if (depth.conversions == MaxConversions) {
                return Phrase(Shortened);
            }

            ++depth.conversions;
            return WriteInput(*source.graph, node, *converted, depth);
        }

        if (depth.operations == MaxOperations) {
            return Phrase(Shortened);
        }

        ++depth.operations;
        if (const ConditionOperator* found = FindOperator(type->key, pins.View())) {
            return WriteOperator(source, *found, pins.View(), depth);
        }

        return WriteFunction(source, *type, displayName, pins.View(), depth);
    }

    // 간선을 이을 때 저절로 들어가는 변환 노드면 그 입력이다.
    const AnimationNodePin* FindConverted(Name type,
                                          Span<const AnimationNodePin> pins) const noexcept {
        if (pins.Size() != 2 || !pins[0].input || pins[1].input) {
            return nullptr;
        }

        const Name conversion = catalog_.ConversionType(pins[0].type, pins[1].type);
        return !conversion.IsNone() && conversion == type ? &pins[0] : nullptr;
    }

    // 연산의 안에 있는 것이다. 연산이면 괄호를 친다.
    Written WriteOperand(const ConditionSource& source, const AnimationNodePin& pin,
                         ConditionDepth depth) noexcept {
        auto phrase = WriteInput(*source.graph, *source.node, pin, depth);
        if (!phrase || !phrase.Value().isOperation) {
            return phrase;
        }

        return Phrase(Invariant("({Value})").Format({{"Value", phrase.Value().text}}));
    }

    Written WriteOperator(const ConditionSource& source, const ConditionOperator& found,
                          Span<const AnimationNodePin> pins, ConditionDepth depth) noexcept {
        auto left = WriteOperand(source, pins[0], depth);
        if (!left) {
            return left;
        }

        if (found.isUnary) {
            return Phrase(found.pattern.Format({{"Value", left.Value().text}}), true);
        }

        auto right = WriteOperand(source, pins[1], depth);
        if (!right) {
            return right;
        }

        return Phrase(
            found.pattern.Format({{"Left", left.Value().text}, {"Right", right.Value().text}}),
            true);
    }

    Written WriteFunction(const ConditionSource& source, const AnimationNodeType& type,
                          StringView displayName, Span<const AnimationNodePin> pins,
                          ConditionDepth depth) noexcept {
        Text arguments;
        usize count = 0;
        const auto add = [&](const Text& argument) noexcept {
            const Text shown = count < MaxShownArguments ? argument.Clone() : Text(Shortened);
            if (count == 0) {
                arguments = shown.Clone();
            } else if (count <= MaxShownArguments) {
                arguments =
                    Invariant("{List}, {Next}").Format({{"List", arguments}, {"Next", shown}});
            }

            ++count;
        };
        if (auto named = AddNames(*source.node, type, add); !named) {
            return Written::Failure(named.Error());
        }

        usize outputs = 0;
        for (const AnimationNodePin& pin : pins) {
            outputs += pin.input ? 0 : 1;
            if (!pin.input || count > MaxShownArguments) {
                continue;
            }

            auto argument = WriteInput(*source.graph, *source.node, pin, depth);
            if (!argument) {
                return argument;
            }

            add(argument.Value().text);
        }

        Text text = Text::FromValue(displayName);
        if (count != 0) {
            text = Invariant("{Name}({List})").Format({{"Name", text}, {"List", arguments}});
        }

        // 결과가 여럿이면 어느 것인지 적는다.
        if (outputs > 1) {
            auto key = view_.Registry().Names().Acquire(source.pin);
            if (!key) {
                return Written::Failure(key.Error());
            }

            text = Invariant("{Value}.{Pin}")
                       .Format({{"Value", text}, {"Pin", Text::FromValue(key.Value().View())}});
        }

        return Phrase(Move(text));
    }

    // 속성에 적은 이름을 add에 준다. 비었거나 읽을 수 없는 것은 건너뛴다.
    template <typename Add>
    Result<void> AddNames(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                          const Add& add) noexcept {
        const ConditionNameFields* found = nullptr;
        for (const ConditionNameFields& each : NameFields) {
            found = each.key == type.key ? &each : found;
        }

        if (found == nullptr || type.properties == nullptr) {
            return Result<void>::Success();
        }

        auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator_);
        if (!reader) {
            return KeepOutOfMemory(reader.Error());
        }

        for (const StringView field : found->fields) {
            if (field.IsEmpty()) {
                break;
            }

            auto name = reader.Value().ReadText(field);
            if (!name) {
                if (auto kept = KeepOutOfMemory(name.Error()); !kept) {
                    return kept;
                }

                continue;
            }

            if (!name.Value().IsEmpty()) {
                add(Text::FromValue(name.Value()));
            }
        }

        return Result<void>::Success();
    }

    static Result<void> KeepOutOfMemory(ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error)
                                               : Result<void>::Success();
    }

    const nodegraph::GraphReadView& view_;
    const AnimationGraphCatalog& catalog_;
    Allocator& allocator_;
};

} // namespace animation_condition_text

Result<void> DescribeAnimationCondition(const nodegraph::GraphReadView& view,
                                        const AnimationGraphCatalog& catalog, Guid node,
                                        Allocator& allocator,
                                        AnimationConditionText& out) noexcept {
    using namespace animation_condition_text;
    out = AnimationConditionText{};
    const nodegraph::GraphNode* found = nullptr;
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        found = found != nullptr ? found : view.FindNode(graph, node);
    }

    const AnimationNodeType* type = found != nullptr ? catalog.Find(found->type) : nullptr;
    if (type == nullptr || (type->kind != AnimationNodeKind::StateTransition &&
                            type->kind != AnimationNodeKind::StateJunction)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const nodegraph::Graph* condition = nodegraph::FindOwnedGraph(
        view.Document(), node, static_cast<uint32>(AnimationGraphRole::Condition));
    if (condition != nullptr) {
        for (const nodegraph::GraphNode& each : condition->nodes) {
            const AnimationNodeType* output = catalog.Find(each.type);
            if (output == nullptr || output->kind != AnimationNodeKind::ConditionOutput) {
                continue;
            }

            if (auto written = ConditionWriter(view, catalog, allocator)
                                   .WriteResult(*condition, each, *output, out);
                !written) {
                return written;
            }

            break;
        }
    }

    if (type->kind != AnimationNodeKind::StateTransition) {
        return Result<void>::Success();
    }

    auto reader = OpenAnimationNodeProperties(*type, found->properties.bytes.View(), allocator);
    auto automatic = reader ? reader.Value().ReadBool("automatic", false)
                            : Result<bool>::Failure(reader.Error());
    if (!automatic) {
        // 읽을 수 없는 속성은 컴파일이 알린다.
        return automatic.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(automatic.Error())
                   : Result<void>::Success();
    }

    out.isAutomatic = automatic.Value();
    if (out.isAutomatic) {
        out.text = Loc("AnimationCondition.Automatic", "Automatic",
                       {.note = "The transition happens when the animation ends."});
    }

    return Result<void>::Success();
}

} // namespace rocks
