#include "StateTreeCompileMessages.h"
#include "StateTreeNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <PropertyBinding/PropertyCopyRules.h>
#include <PropertyBinding/PropertyCopyValues.h>
#include <StateTree/Conditions/StateTreeCompareEnumCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareEnumCondition.h>
#include <StateTreeTestFixtures/AnyEnumBindingData.generated.h>
#include <StateTreeTestFixtures/AnyEnumBindingData.h>
#include <StateTreeTestFixtures/TestContextEnum.generated.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestWideEnum.generated.h>
#include <StateTreeTestFixtures/TestWideEnum.h>

// 아무 enum 값의 binding 시험이다(Docs/Design/StateTree 11.8절, SR5b).
namespace rocks::test {

namespace state_tree_any_enum_tests_file {

namespace {

using namespace state_tree_node_test;
using state_tree_binding_test::BindingValues;
using state_tree_fixture::AnyEnumBindingData;
using state_tree_fixture::TestContextEnum;
using state_tree_fixture::TestWideEnum;
using Node = StateTreeCompareEnumCondition;
using NodeData = StateTreeCompareEnumConditionInstanceData;

constexpr const char* OtherEnumError =
    "State Tree ({Asset}) {Owner}: {Target} takes enum ({TargetEnum}), but {Source} is enum "
    "({SourceEnum})";

template <class T>
bool Widens(ValueKind kind, T value) noexcept {
    int64 wide = 0;
    PropertyCopyValues::Promote(kind, &value, ValueKind::Int64, &wide);
    return wide == static_cast<int64>(value);
}

template <class T>
bool WidensLimits(ValueKind kind) noexcept {
    return Widens<T>(kind, NumericLimits<T>::Min()) && Widens<T>(kind, NumericLimits<T>::Max());
}

// enum 값 하나를 담은 묶음이다.
template <class Enum>
bool MakeEnumBag(ExecScene& exec, Enum value, PropertyBag& bag) noexcept {
    const TypeId type = GeneratedType<Enum>::Id();
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Enum, type}};
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, bag) &&
           bag.SetEnum(state_tree_parameter_test::ValueName, type, static_cast<int64>(value))
               .IsOk();
}

// left(기본값 0)에 enum 매개변수 value를 이은 `left == right`의 답이다.
template <class Enum>
Answer BoundEquals(Enum value, Enum right) noexcept {
    ConditionTree<Node> tree([&](Node& node) noexcept {
        node.instance.left.enumType = GeneratedType<Enum>::Id();
        node.instance.right = StateTreeAnyEnum::Of(right);
    });
    PropertyBag bag;
    if (!tree.ready || !MakeEnumBag(tree, value, bag) ||
        !FeedBag<NodeData>(tree, tree.Get<Node>(tree.node)->id, "left", Move(bag))) {
        return Answer::Error;
    }

    return tree.Ask();
}

// Root에 instance 기본값이 data인 task를 두고 그 id를 준다(실패하면 빈 id).
Guid AddDataTask(ExecScene& exec, const AnyEnumBindingData& data) noexcept {
    using state_tree_fixture::BindingTask;
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle task =
        state_tree_binding_test::BindingNode<BindingTask>(exec.scene, exec.tree, "T", &data);
    return exec.scene.AddTask(root, task)
               ? state_tree_binding_test::NodeId<BindingTask>(exec.scene, task)
               : Guid{};
}

// items의 첫 원소에 enum 매개변수를 이으면 컴파일되는지다. exists면 기본값에 그 원소가 있다.
bool BindsElement(bool exists) noexcept {
    ExecScene exec(1);
    AnyEnumBindingData data(exec.scene.env.allocator);
    StateTreeAnyEnum item;
    item.enumType = GeneratedType<TestContextEnum>::Id();
    if (exists && !data.items.TryPushBack(item)) {
        return false;
    }

    const Guid task = AddDataTask(exec, data);
    PropertyBag bag;
    if (!exec.scene.registered || task == Guid{} ||
        !MakeEnumBag(exec, TestContextEnum::Second, bag)) {
        return false;
    }

    StateTree* const asset = exec.Get<StateTree>(exec.tree);
    asset->parameters = Move(bag);
    asset->parametersId = exec.scene.NextId();
    return state_tree_parameter_test::Link(exec, asset->parametersId,
                                           state_tree_parameter_test::BagValue(), task,
                                           FieldSegment<AnyEnumBindingData>(exec, "items", 0)) &&
           exec.Build().Get() != nullptr;
}

} // namespace

// enum의 underlying 여덟 종류가 int64로 넓어진다. uint64는 bit를 그대로 옮긴다.
TEST(StateTreeAnyEnum_WidensEveryUnderlying) {
    CHECK(WidensLimits<uint8>(ValueKind::UInt8));
    CHECK(WidensLimits<uint16>(ValueKind::UInt16));
    CHECK(WidensLimits<uint32>(ValueKind::UInt32));
    CHECK(WidensLimits<uint64>(ValueKind::UInt64));
    CHECK(WidensLimits<int8>(ValueKind::Int8));
    CHECK(WidensLimits<int16>(ValueKind::Int16));
    CHECK(WidensLimits<int32>(ValueKind::Int32));
    CHECK(WidensLimits<int64>(ValueKind::Int64));
}

// 매개변수의 enum 값이 value로 들어간다. 음수와 32 bit를 넘는 값도 온전하다.
TEST(StateTreeAnyEnum_BindsEnumParameter) {
    CHECK(BoundEquals(TestContextEnum::Second, TestContextEnum::Second) == Answer::True);
    CHECK(BoundEquals(TestContextEnum::First, TestContextEnum::Second) == Answer::False);
    CHECK(BoundEquals(TestWideEnum::Low, TestWideEnum::Low) == Answer::True);
    CHECK(BoundEquals(TestWideEnum::High, TestWideEnum::High) == Answer::True);
    CHECK(BoundEquals(TestWideEnum::High, TestWideEnum::Low) == Answer::False);
}

// 노드 instance의 C++ enum 멤버도 소스다. 복사는 value로 넓히는 하나다.
TEST(StateTreeAnyEnum_BindsNodeEnum) {
    ConditionTree<Node> tree([](Node& node) noexcept {
        node.instance.left.enumType = GeneratedType<TestContextEnum>::Id();
        node.instance.right = StateTreeAnyEnum::Of(TestContextEnum::Second);
    });
    REQUIRE(tree.ready);
    BindingValues values(tree.scene.env.allocator);
    values.mode = TestContextEnum::Second;
    const ObjectHandle evaluator =
        state_tree_binding_test::BindingNode<state_tree_fixture::BindingEvaluator>(
            tree.scene, tree.tree, "E", &values);
    const Guid source = state_tree_binding_test::NodeId<state_tree_fixture::BindingEvaluator>(
        tree.scene, evaluator);
    const Guid target = tree.Get<Node>(tree.node)->id;
    REQUIRE(tree.scene.Add(tree.tree, &StateTree::evaluators, evaluator) &&
            state_tree_parameter_test::Link(tree, source, FieldSegment<BindingValues>(tree, "mode"),
                                            target, FieldSegment<NodeData>(tree, "left")));
    CHECK(tree.Ask() == Answer::True);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr && templ->Copies().Size() == 1);
    const StateTreePropertyCopy& copy = templ->Copies()[0];
    CHECK(copy.kind == PropertyCopyKind::Promote);
    CHECK(copy.promoteFrom == ValueKind::UInt8 && copy.promoteTo == ValueKind::Int64);
}

// StateTreeAnyEnum끼리는 통째로 옮긴다.
TEST(StateTreeAnyEnum_CopiesWhole) {
    for (const TestContextEnum value : {TestContextEnum::First, TestContextEnum::Second}) {
        ConditionTree<Node> tree([&](Node& node) noexcept {
            node.instance.left = StateTreeAnyEnum::Of(value);
            node.instance.right = StateTreeAnyEnum::Of(TestContextEnum::Second);
        });
        REQUIRE(tree.Feed());
        CHECK(tree.Ask() == AnswerOf(value == TestContextEnum::Second));
    }
}

// 대상이 정한 enum과 다른 enum은 받지 않는다. 정하지 않은 대상도 받지 않는다.
TEST(StateTreeAnyEnum_RejectsOtherEnum) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    {
        ConditionTree<Node> tree([](Node& node) noexcept {
            node.instance.left.enumType = GeneratedType<TestContextEnum>::Id();
            node.instance.right.enumType = GeneratedType<TestContextEnum>::Id();
        });
        PropertyBag bag;
        REQUIRE(tree.ready && MakeEnumBag(tree, TestWideEnum::Low, bag) &&
                FeedBag<NodeData>(tree, tree.Get<Node>(tree.node)->id, "left", Move(bag)));
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Count(LogLevel::Error, OtherEnumError) == 1);
    }

    for (const bool typed : {false, true}) {
        ExecScene exec(1);
        const ObjectHandle root = exec.Root("Root");
        REQUIRE(exec.scene.registered && !exec.Task(root, "RT").IsNull());
        PropertyBag source;
        REQUIRE(MakeEnumBag(exec, TestContextEnum::Second, source));
        StateTree* const asset = exec.Get<StateTree>(exec.tree);
        asset->parameters = Move(source);
        asset->parametersId = exec.scene.NextId();
        const BagMember members[] = {InputMember<StateTreeAnyEnum>()};
        StateTreeAnyEnum stored;
        stored.enumType = typed ? GeneratedType<TestContextEnum>::Id() : Guid{};
        PropertyBag target;
        REQUIRE(MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, target) &&
                SetInput(exec.scene.env.allocator, target, stored));
        StateTreeState* const state = exec.Get<StateTreeState>(root);
        state->parameters = Move(target);
        state->parametersId = exec.scene.NextId();
        REQUIRE(state_tree_parameter_test::FeedParameters(exec, asset->parametersId,
                                                          state->parametersId));
        CHECK((exec.Build().Get() != nullptr) == typed);
        CHECK(logs.Count(LogLevel::Error, OtherEnumError) == 2);
    }
}

// 거꾸로 enum에 넣지는 않는다. 출력 binding도 같은 판정이다.
TEST(StateTreeAnyEnum_NeverIntoEnum) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    PropertyCopyRules::EndType any;
    any.kind = ValueKind::Struct;
    any.target = GeneratedType<StateTreeAnyEnum>::Id();
    PropertyCopyRules::EndType mode;
    mode.kind = ValueKind::Enum;
    mode.target = GeneratedType<TestContextEnum>::Id();
    mode.underlying = ValueKind::UInt8;
    TypeRegistry& types = scene.registry.Types();
    CHECK(!PropertyCopyRules::Decide(types, any, mode).compatible);
    CHECK(!PropertyCopyRules::Decide(types, mode, any).compatible);

    ExecScene exec(1);
    const ObjectHandle root = exec.Root("Root");
    BindingValues values(exec.scene.env.allocator);
    const ObjectHandle task = state_tree_binding_test::BindingNode<state_tree_fixture::BindingTask>(
        exec.scene, exec.tree, "T", &values);
    REQUIRE(exec.scene.registered && exec.scene.AddTask(root, task));
    CHECK(FeedInput<BindingValues>(exec, exec.Get<state_tree_fixture::BindingTask>(task)->id,
                                   "mode", StateTreeAnyEnum::Of(TestContextEnum::Second)));
    CHECK(exec.Build().Get() == nullptr);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::IncompatibleTemplate) == 1);
}

// 출력 멤버의 StateTreeAnyEnum은 enum 자리에 쓰지 못한다(입력처럼 넓혀 뒤집힌 복사를 만들지
// 않는다). StateTreeAnyEnum 자리에는 쓴다.
TEST(StateTreeAnyEnum_OutputNeverIntoEnum) {
    for (const bool whole : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Error);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        AnyEnumBindingData data(exec.scene.env.allocator);
        data.output.enumType = GeneratedType<TestContextEnum>::Id();
        const Guid task = AddDataTask(exec, data);
        REQUIRE(task != Guid{});
        if (whole) {
            REQUIRE(FeedInput<AnyEnumBindingData>(exec, task, "output",
                                                  StateTreeAnyEnum::Of(TestContextEnum::Second)));
        } else {
            PropertyBag bag;
            REQUIRE(MakeEnumBag(exec, TestContextEnum::Second, bag) &&
                    FeedBag<AnyEnumBindingData>(exec, task, "output", Move(bag)));
        }

        CHECK((exec.Build().Get() != nullptr) == whole);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::IncompatibleTemplate) ==
              (whole ? 0 : 1));
    }
}

// 기본값에 없는 배열 원소는 enum을 정하지 않은 것이다.
TEST(StateTreeAnyEnum_MissingElement) {
    for (const bool exists : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Error);
        LogInstallScope installed(logs.logs);
        CHECK(BindsElement(exists) == exists);
        CHECK(logs.Count(LogLevel::Error, OtherEnumError) == (exists ? 0 : 1));
    }
}

} // namespace state_tree_any_enum_tests_file

} // namespace rocks::test
