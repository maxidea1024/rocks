#include "RigTestHierarchy.h"
#include "RigTestNodes.h"

#include <ControlRig/RigRotationOrder.generated.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_node_registry_tests_file {

namespace {

RigNodeType AddNode() noexcept {
    return PureNode("Test.Add", AddPins, &EvaluateAdd);
}

template <typename Change>
ErrorCode RegisterChanged(const RigNodeType& base, Change change) noexcept {
    SystemAllocator allocator;
    RigNodeRegistry nodes(allocator);
    RigNodeType type = base;
    change(type);
    const auto registered = nodes.Register(type, ModuleLease());
    CHECK(nodes.Nodes().Size() == (registered ? 1u : 0u));
    return registered.Error();
}

template <typename Change>
bool IsInvalid(const RigNodeType& base, Change change) noexcept {
    return RegisterChanged(base, change) == ErrorCode::InvalidArgument;
}

// 핀 하나를 바꾼 Test.Add다.
template <typename Change>
bool IsPinInvalid(Change change) noexcept {
    RigNodePin pins[] = {AddPins[0], AddPins[1], AddPins[2]};
    change(pins);
    return IsInvalid(AddNode(), [&pins](RigNodeType& type) noexcept { type.pins = pins; });
}

Result<void> MigrateNothing(const nodegraph::NodeMigrationInput&,
                            nodegraph::NodeMigrationResult&) noexcept {
    return Result<void>::Success();
}

void ExecuteNothing(RigExecutionContext&, const void*, Span<const RigValueView>,
                    Span<const RigValueSlot>) noexcept {
}

constexpr RigValueType RepeatedTypes[] = {RigValueType::Float, RigValueType::Float};

} // namespace

TEST(RigNodeRegistry_RegistersAndFinds) {
    SystemAllocator allocator;
    RigNodeRegistry nodes(allocator);
    RegisterTestNodes(nodes);
    const uint64 revision = nodes.Revision();
    const RegisteredRigNode* const found = nodes.Find("Test.Add");
    REQUIRE(found != nullptr);
    CHECK(found->type.evaluate == &EvaluateAdd);
    CHECK(nodes.Find("test.add") == nullptr && nodes.Find("") == nullptr);
    CHECK(nodes.Register(AddNode(), ModuleLease()).Error() == ErrorCode::AlreadyExists);
    RigNodeType lower = AddNode();
    lower.key = "test.ADD";
    CHECK(nodes.Register(lower, ModuleLease()).Error() == ErrorCode::AlreadyExists);
    CHECK(nodes.Revision() == revision);
    const uint64 id = found->id;
    REQUIRE(nodes.Unregister(id));
    CHECK(nodes.Find("Test.Add") == nullptr && nodes.Revision() == revision + 1);
    CHECK(nodes.Unregister(id).Error() == ErrorCode::NotFound);
    auto again = nodes.Register(lower, ModuleLease());
    REQUIRE(again);
    CHECK(again.Value() != id);
    CHECK(&EngineRigNodes() == &EngineRigNodes());
}

TEST(RigNodeRegistry_ChecksTheDescription) {
    const RigNodeType add = AddNode();
    const auto key = [&add](StringView text) noexcept {
        return RegisterChanged(add, [text](RigNodeType& type) noexcept { type.key = text; });
    };
    CHECK(key("") == ErrorCode::InvalidArgument);
    CHECK(key("Test Add") == ErrorCode::InvalidArgument);
    CHECK(key("Graph.Add") == ErrorCode::InvalidArgument);
    CHECK(key("graph.Add") == ErrorCode::InvalidArgument);
    CHECK(key("None") == ErrorCode::InvalidArgument);
    CHECK(key("Graphs.Add_1") == ErrorCode::None);
    char longKey[RigNodeRegistry::MaxKeyBytes + 1];
    for (char& character : longKey) {
        character = 'a';
    }

    CHECK(key(StringView(longKey, RigNodeRegistry::MaxKeyBytes)) == ErrorCode::None);
    CHECK(key(StringView(longKey, RigNodeRegistry::MaxKeyBytes + 1)) == ErrorCode::InvalidArgument);
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.version = 0; }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.version = 2; }));
    CHECK(RegisterChanged(add, [](RigNodeType& type) noexcept {
              type.version = 2;
              type.migrate = &MigrateNothing;
          }) == ErrorCode::None);
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.displayName = ""; }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.evaluate = nullptr; }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.execute = &ExecuteAppend; }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.kind = RigNodeKind(2); }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept {
        type.stateSize = RigNodeRegistry::MaxNodeDataBytes + 1;
    }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.stateAlign = 32; }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.stateAlign = 3; }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.stateAlign = 0; }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.settingsSize = 8; }));
    CHECK(IsInvalid(add, [](RigNodeType& type) noexcept { type.describePins = &DescribeSumPins; }));
    CHECK(IsInvalid(SumNode(), [](RigNodeType& type) noexcept { type.properties = nullptr; }));
    CHECK(IsInvalid(SumNode(), [](RigNodeType& type) noexcept { type.readSettings = nullptr; }));
    CHECK(IsInvalid(SumNode(), [](RigNodeType& type) noexcept { type.settingsAlign = 32; }));
}

TEST(RigNodeRegistry_ChecksPins) {
    CHECK(!IsPinInvalid([](RigNodePin*) noexcept {}));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept { pins[0].key = ""; }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept { pins[0].key = "none"; }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept { pins[0].key = "b"; }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept { pins[0].key = "A.X"; }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept {
        pins[0].type = static_cast<RigValueType>(RigValueTypeCount);
    }));
    CHECK(
        IsPinInvalid([](RigNodePin* pins) noexcept { pins[0].kind = static_cast<RigPinKind>(3); }));
    CHECK(IsPinInvalid(
        [](RigNodePin* pins) noexcept { pins[0].direction = static_cast<RigPinDirection>(3); }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept {
        pins[0].defaultValue.numbers[0] = platform::PlatformMath::QuietNaN<double>();
    }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept { pins[0].defaultValue.numbers[1] = 1.0; }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept { pins[0].defaultValue.name = "x"; }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept {
        pins[0].isArray = true;
        pins[0].defaultValue.numbers[0] = 1.0;
    }));
    CHECK(!IsPinInvalid(
        [](RigNodePin* pins) noexcept { pins[0] = RigInputPin("A", RigValueType::Name, "hand"); }));
    CHECK(!IsPinInvalid([](RigNodePin* pins) noexcept {
        pins[0] = RigInputPin("A", RigValueType::Element, {RigElementKind::Control, "hand"});
        CHECK(pins[0].defaultValue.numbers[0] == static_cast<double>(RigElementKind::Control));
        CHECK(pins[0].defaultValue.name == StringView("hand"));
    }));
    // 값 노드에는 실행 핀과 고치는 핀이 없고 결과가 있다.
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept { pins[0] = RigExecuteInputPin(); }));
    CHECK(IsPinInvalid(
        [](RigNodePin* pins) noexcept { pins[0].direction = RigPinDirection::InOut; }));
    CHECK(IsPinInvalid(
        [](RigNodePin* pins) noexcept { pins[2].direction = RigPinDirection::Input; }));
    // 실행 노드에는 실행 입력과 출력이 하나씩이다.
    const RigNodeType append = ExecutionNode("Test.Append", AppendPins, &ExecuteAppend);
    CHECK(IsInvalid(append, [](RigNodeType& type) noexcept {
        type.pins = Span<const RigNodePin>(AppendPins, 3);
    }));
    CHECK(IsInvalid(append, [](RigNodeType& type) noexcept {
        type.pins = Span<const RigNodePin>(AppendPins + 1, 3);
    }));
    // Any 핀과 타입의 목록은 함께 있다.
    RigNodeType pass = PureNode("Test.Pass", PassPins, &EvaluatePass);
    CHECK(IsInvalid(pass, [](RigNodeType&) noexcept {}));
    CHECK(IsInvalid(pass, [](RigNodeType& type) noexcept { type.anyTypes = RepeatedTypes; }));
    CHECK(IsInvalid(AddNode(), [](RigNodeType& type) noexcept { type.anyTypes = PassTypes; }));
}

TEST(RigNodeRegistry_ChecksEnumPins) {
    // 열거형 핀은 열거형을 알려 주고 기본값이 그 안에 있다.
    CHECK(!IsPinInvalid([](RigNodePin* pins) noexcept {
        pins[0] = RigEnumPin("A", RigRotationOrder::YZX);
        CHECK(pins[0].type == RigValueType::Enum);
        CHECK(pins[0].defaultValue.numbers[0] == static_cast<double>(RigRotationOrder::YZX));
        CHECK(pins[0].enumType().id == GeneratedType<RigRotationOrder>::Id());
    }));
    CHECK(IsPinInvalid(
        [](RigNodePin* pins) noexcept { pins[0] = RigEnumPin("A", RigRotationOrder(77)); }));
    CHECK(IsPinInvalid(
        [](RigNodePin* pins) noexcept { pins[0] = RigInputPin("A", RigValueType::Enum); }));
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept {
        pins[0].enumType = &GeneratedType<RigRotationOrder>::Schema;
    }));
    // 출력과 배열은 기본값을 보지 않는다.
    CHECK(!IsPinInvalid([](RigNodePin* pins) noexcept {
        pins[2] = RigEnumPin("Result", RigRotationOrder(77), RigPinDirection::Output);
    }));
    CHECK(!IsPinInvalid([](RigNodePin* pins) noexcept {
        pins[0] = RigArrayPin(RigEnumPin("A", RigRotationOrder(77)));
    }));
}

// 성분의 핀까지 센 수가 문서의 상한을 넘으면 더하지 못한다.
TEST(RigNodeRegistry_CountsComponentPins) {
    SystemAllocator allocator;
    RigNodePinList pins(allocator);
    constexpr usize PinsPerTransform = 10;
    static_assert(RigNodePinList::MaxDocumentPins == 1024);
    const auto add = [&pins](RigNodePin pin) noexcept {
        auto key = pins.NumberedKey("Pin", static_cast<uint32>(pins.View().Size()));
        CHECK(key);
        pin.key = key ? key.Value() : StringView();
        return pins.Add(pin).Error();
    };
    for (usize index = 0; index < RigNodePinList::MaxDocumentPins / PinsPerTransform; ++index) {
        REQUIRE(add(RigInputPin("", RigValueType::Transform)) == ErrorCode::None);
    }

    // 넷이 남았다. Vec3은 넷이고 InOut은 둘씩이다.
    CHECK(add(RigInputPin("", RigValueType::Quaternion)) == ErrorCode::InvalidArgument);
    CHECK(add(RigInOutPin("", RigValueType::Vec2)) == ErrorCode::InvalidArgument);
    CHECK(add(RigArrayPin(RigInOutPin("", RigValueType::Transform))) == ErrorCode::None);
    CHECK(add(RigInOutPin("", RigValueType::Float)) == ErrorCode::None);
    CHECK(add(RigInputPin("", RigValueType::Float)) == ErrorCode::InvalidArgument);
    pins.Clear();
    CHECK(add(RigInputPin("", RigValueType::Transform)) == ErrorCode::None);
}

TEST(RigNodeRegistry_CollectsPinsFromProperties) {
    SystemAllocator allocator;
    RigNodePinList pins(allocator);
    REQUIRE(CollectRigNodePins(SumNode(), Span<const uint8>(), allocator, pins));
    CHECK(pins.View().Size() == 2);
    const auto collect = [&](uint32 count) noexcept {
        nodegraph::NodePropertyWriter writer(allocator,
                                             GeneratedType<nodegraph::GraphEdge>::Schema());
        CHECK(writer.WriteInteger("order", count));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? CollectRigNodePins(SumNode(), bytes.Value().View(), allocator, pins).Error()
                     : bytes.Error();
    };
    CHECK(collect(3) == ErrorCode::None);
    REQUIRE(pins.View().Size() == 5);
    CHECK(pins.View()[4].key == StringView("Item2"));
    CHECK(collect(RigNodePinList::MaxPins - 2) == ErrorCode::None);
    CHECK(pins.View()[2].key == StringView("Item0"));
    CHECK(collect(RigNodePinList::MaxPins - 1) == ErrorCode::InvalidArgument);
    const uint8 garbage[] = {1, 2, 3};
    CHECK(!CollectRigNodePins(SumNode(), garbage, allocator, pins));
}

// 실행 핀을 속성에서 내는 노드는 고정된 핀에 실행 핀이 모자라도 되고, 모은 핀에는 하나씩 있어야
// 한다.
TEST(RigNodeRegistry_ExecutionPinsMayComeFromProperties) {
    static constexpr RigNodePin Fixed[] = {RigExecuteInputPin(),
                                           RigInputPin("Value", RigValueType::Float)};
    static constexpr RigNodePin Doubled[] = {RigExecuteInputPin(), RigExecuteInputPin("Again")};
    SystemAllocator allocator;
    RigNodeType type = ExecutionNode("Test.Described", Fixed, &ExecuteAppend);
    CHECK(IsInvalid(type, [](RigNodeType&) noexcept {}));
    type.properties = &GeneratedType<nodegraph::GraphEdge>::Schema;
    type.describePins = [](nodegraph::NodePropertyReader&,
                           RigNodePinList& pins) noexcept -> Result<void> {
        return pins.Add(RigExecuteOutputPin());
    };
    CHECK(RegisterChanged(type, [](RigNodeType&) noexcept {}) == ErrorCode::None);
    CHECK(IsInvalid(type, [](RigNodeType& changed) noexcept { changed.pins = Doubled; }));
    RigNodePinList pins(allocator);
    CHECK(CollectRigNodePins(type, Span<const uint8>(), allocator, pins) &&
          pins.View().Size() == 3);
    type.describePins = [](nodegraph::NodePropertyReader&,
                           RigNodePinList&) noexcept -> Result<void> {
        return Result<void>::Success();
    };
    CHECK(RegisterChanged(type, [](RigNodeType&) noexcept {}) == ErrorCode::None);
    CHECK(CollectRigNodePins(type, Span<const uint8>(), allocator, pins).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(RigNodeRegistry_FailsCleanlyWithoutMemory) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    for (uint64 attempt = 1;; ++attempt) {
        RigNodeRegistry nodes(failing);
        failing.FailOnAttempt(attempt);
        const auto registered = nodes.Register(AddNode(), ModuleLease());
        failing.DisableFailure();
        if (registered) {
            CHECK(attempt > 1);
            break;
        }

        CHECK(registered.Error() == ErrorCode::OutOfMemory && nodes.Nodes().IsEmpty());
        CHECK(nodes.Revision() == 0);
    }
}

TEST(RigNodeRegistry_BuiltInNodesRegisterOnce) {
    SystemAllocator allocator;
    RigNodeRegistry nodes(allocator);
    REQUIRE(RegisterBuiltInRigNodes(nodes));
    const usize count = nodes.Nodes().Size();
    CHECK(count > 60 && count == EngineRigNodes().Nodes().Size());
    REQUIRE(RegisterBuiltInRigNodes(nodes));
    CHECK(nodes.Nodes().Size() == count);
}

// 먼저 등록한 엔진 노드는 그대로 두고 나머지를 더한다. 대소문자만 다른 키는 다른 노드라 실패하고,
// 그때 더하던 것은 모두 되돌린다.
TEST(RigNodeRegistry_BuiltInNodesJoinTheEarlierOnes) {
    SystemAllocator allocator;
    const RegisteredRigNode* const add = EngineRigNodes().Find("Rig.Math.Add");
    REQUIRE(add != nullptr);
    RigNodeRegistry nodes(allocator);
    CHECK(nodes.Register(add->type, ModuleLease()));
    REQUIRE(RegisterBuiltInRigNodes(nodes));
    CHECK(nodes.Nodes().Size() == EngineRigNodes().Nodes().Size());
    CHECK(nodes.Nodes()[0].type.key == "Rig.Math.Add");

    RigNodeRegistry clashing(allocator);
    RigNodeType other = add->type;
    other.key = "rig.math.divide";
    CHECK(clashing.Register(other, ModuleLease()));
    const auto registered = RegisterBuiltInRigNodes(clashing);
    CHECK(!registered && registered.Error() == ErrorCode::AlreadyExists);
    CHECK(clashing.Nodes().Size() == 1);
}

// 상태가 없는 노드에는 상태의 종류를 적을 수 없다.
TEST(RigNodeRegistry_StateUseNeedsAState) {
    SystemAllocator allocator;
    RigNodeRegistry nodes(allocator);
    RigNodeType type = AddNode();
    type.stateUse = RigStateUse::Kept;
    CHECK(nodes.Register(type, ModuleLease()).Error() == ErrorCode::InvalidArgument);
    type.stateSize = 8;
    CHECK(nodes.Register(type, ModuleLease()));
}

// 할당이 어디서 실패해도 엔진 노드가 일부만 남지 않고, 먼저 있던 노드는 그대로다.
TEST(RigNodeRegistry_BuiltInRegistrationRollsBack) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    uint64 attempts = 0;
    {
        RigNodeRegistry nodes(failing);
        failing.DisableFailure();
        CHECK(nodes.Register(AddNode(), ModuleLease()));
        const uint64 before = failing.Attempts();
        REQUIRE(RegisterBuiltInRigNodes(nodes));
        attempts = failing.Attempts() - before;
    }

    CHECK(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        RigNodeRegistry nodes(failing);
        failing.DisableFailure();
        CHECK(nodes.Register(AddNode(), ModuleLease()));
        failing.FailOnAttempt(attempt);
        const auto registered = RegisterBuiltInRigNodes(nodes);
        CHECK(!registered && registered.Error() == ErrorCode::OutOfMemory);
        CHECK(nodes.Nodes().Size() == 1);
        failing.DisableFailure();
        CHECK(RegisterBuiltInRigNodes(nodes));
    }
}

// 1에서 시작하는 것은 배열이 아닌 Any 입력뿐이다.
TEST(RigNodeRegistry_OnlyAnyInputsStartAtOne) {
    CHECK(RigPinDefaultAs(RigAnyFactorPin("B"), RigValueType::Vec3).numbers[2] == 1.0);
    CHECK(RigPinDefaultAs(RigAnyFactorPin("B"), RigValueType::Vec2).numbers[2] == 0.0);
    CHECK(RigPinDefaultAs(RigAnyFactorPin("B"), RigValueType::Transform).numbers[0] == 0.0);
    CHECK(RigPinDefaultAs(RigAnyFactorPin("B"), RigValueType::Bool).numbers[0] == 0.0);
    CHECK(RigPinDefaultAs(RigAnyPin("B", RigPinDirection::Input), RigValueType::Int).numbers[0] ==
          0.0);
    CHECK(IsPinInvalid([](RigNodePin* pins) noexcept { pins[1].startsAtOne = true; }));
    const auto isAnyInvalid = [](RigNodePin pin) noexcept {
        const RigNodePin pins[] = {pin, RigAnyPin("Result", RigPinDirection::Output)};
        const RigValueType types[] = {RigValueType::Float};
        return IsInvalid(AddNode(), [&](RigNodeType& type) noexcept {
            type.pins = pins;
            type.anyTypes = types;
        });
    };
    CHECK(!isAnyInvalid(RigAnyFactorPin("B")));
    CHECK(isAnyInvalid(RigArrayPin(RigAnyFactorPin("B"))));
    RigNodePin output = RigAnyFactorPin("B");
    output.direction = RigPinDirection::Output;
    CHECK(isAnyInvalid(output));
}

// 배포용 쿠킹이 빼는 노드다. 빼도 다른 값이 달라지지 않아야 한다.
TEST(RigNodeRegistry_DebugNodesGiveNoValues) {
    constexpr RigNodePin Pins[] = {RigExecuteInputPin(), RigInputPin("Value", RigValueType::Float),
                                   RigExecuteOutputPin()};
    constexpr RigNodePin OutputPins[] = {
        RigExecuteInputPin(), RigOutputPin("Value", RigValueType::Float), RigExecuteOutputPin()};
    constexpr RigNodePin InOutPins[] = {
        RigExecuteInputPin(), RigInOutPin("Value", RigValueType::Float), RigExecuteOutputPin()};
    RigNodeType debug;
    debug.key = "Test.Debug";
    debug.displayName = "Debug";
    debug.kind = RigNodeKind::Execution;
    debug.execute = &ExecuteNothing;
    debug.pins = Pins;
    debug.isDebug = true;
    CHECK(RegisterChanged(debug, [](RigNodeType&) noexcept {}) == ErrorCode::None);
    CHECK(IsInvalid(debug, [&](RigNodeType& type) noexcept { type.pins = OutputPins; }));
    CHECK(IsInvalid(debug, [&](RigNodeType& type) noexcept { type.pins = InOutPins; }));
    CHECK(IsInvalid(AddNode(), [](RigNodeType& type) noexcept { type.isDebug = true; }));
    CHECK(RegisterChanged(debug, [&](RigNodeType& type) noexcept {
              type.isDebug = false;
              type.pins = OutputPins;
          }) == ErrorCode::None);
}

} // namespace rig_node_registry_tests_file
