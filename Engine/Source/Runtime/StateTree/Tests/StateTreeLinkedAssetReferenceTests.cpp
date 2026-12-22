#include "StateTreeCompileMessages.h"
#include "StateTreeLinkedAssetTestSupport.h"
#include "StateTreeParameterRefTestSupport.h"

#include <Base/InitializerList.h>

// 부르는 상태가 부른 에셋에 넘기는 ref의 시험이다(Docs/Design/StateTree 10.11절, SR4d2): 부른
// 에셋의 노드가 부르는 에셋의 자리를 읽고 쓴다. 두 에셋의 참조 번호는 겹친다.
namespace rocks::test {

namespace state_tree_linked_asset_reference_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using state_tree_fixture::ParameterRefNodeData;
using state_tree_parameter_ref_test::HeldReference;
using state_tree_parameter_ref_test::MakeReferenceBag;
using state_tree_parameter_test::BagValue;
using state_tree_parameter_test::MakeValueBag;
using state_tree_parameter_test::ValueName;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr int32 SourceValue = 9;
constexpr int32 OtherValue = 4;
constexpr int32 WrittenValue = 42;
constexpr int32 EnterStep = 1;
constexpr int32 ExitStep = 100;

// 콜백 때마다 ref count로 읽고 하나 큰 값을 쓴다.
class Counter final : public PropertyRefCallback {
public:
    explicit Counter(TestCall when) noexcept : when_(when) {
    }

    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        if (call != when_) {
            return;
        }

        const PropertyRefData* const refs = context.InstanceDataAs<PropertyRefData>(node);
        ++calls;
        const Result<void> read = refs->count.TryRead(context, value);
        code = read ? ErrorCode::None : read.Error();
        if (read) {
            CHECK(refs->count.TryWrite(context, WrittenValue));
            CHECK(refs->count.GetMutablePtr<int32>(context) != nullptr);
        } else {
            CHECK(refs->count.GetMutablePtr<int32>(context) == nullptr);
        }
    }

    uint32 calls = 0;
    int32 value = -1;
    ErrorCode code = ErrorCode::None;

private:
    TestCall when_;
};

// Value 멤버가 struct value 하나인 묶음이다.
template <class T>
bool MakeStructBag(AssetScene& tree, const T& value, PropertyBag& out) noexcept {
    const TypeId type = GeneratedType<T>::Id();
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Struct, type}};
    return MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members, out) &&
           out.SetStruct(ValueName, type, &value).IsOk();
}

// 지금 에셋의 전역 매개변수를 ref 하나(held면 ref를 담은 struct)로 두고 binding id를
// 준다(실패하면 빈 id).
Guid AddGlobalReference(AssetScene& tree, bool held = false) noexcept {
    auto* const data = tree.Get<StateTree>(tree.tree);
    const bool made =
        held ? MakeStructBag(tree, ParameterRefNodeData{}, data->parameters)
             : MakeReferenceBag(tree, StateTreeParameterRef::To<int32>(), data->parameters);
    if (!made) {
        return Guid{};
    }

    data->parametersId = tree.scene.NextId();
    return data->parametersId;
}

// 지금 에셋에서 매개변수 from의 ref(held면 struct 안의 것) → 노드 node의 ref count다.
bool Follow(AssetScene& tree, const Guid& from, const Guid& node, bool held = false) noexcept {
    const StateTreeBindingSegment path[] = {BagValue(), HeldReference(tree)};
    const StateTreeBindingSegment to[] = {FieldSegment<PropertyRefData>(tree, "count")};
    return BindPath(tree, from, Segments(path, held ? 2 : 1), node, Segments(to));
}

// host의 Root task Source(result = SourceValue)를 Call이 asset의 전역 ref로 넘긴다. asset에도 같은
// 형식의 다른 자리를 가리키는 참조가 하나 있어 번호가 겹친다.
struct ReferenceAssets : AssetTree {
    explicit ReferenceAssets(bool held = false) noexcept
        : source(scene.env.allocator), own(scene.env.allocator) {
        source.result = SourceValue;
        own.result = OtherValue;
        sourceTask = AddRefTask(*this, root, "Source", source);
        callId = AddParametersId(*this, call);
        Use(asset);
        globals = AddGlobalReference(*this, held);
        ownTask = AddRefTask(*this, fightState, "Own", own);
        const Guid reader = AddRefTask(*this, fightState, "OwnReader", refs);
        ready = ready && sourceTask != Guid{} && callId != Guid{} && globals != Guid{} &&
                ownTask != Guid{} && reader != Guid{} && Reference(ownTask, reader);
        Use(host);
        ready = ready && Pass(sourceTask, callId, held);
    }

    // 노드 from의 result → 노드 to의 ref count다.
    bool Reference(const Guid& from, const Guid& to) noexcept {
        const StateTreeBindingSegment path[] = {
            FieldSegment<PropertyRefSourceData>(*this, "result")};
        const StateTreeBindingSegment target[] = {FieldSegment<PropertyRefData>(*this, "count")};
        return BindPath(*this, from, Segments(path), to, Segments(target));
    }

    // 노드 from의 result → 매개변수 to의 ref(held면 struct 안의 것)다.
    bool Pass(const Guid& from, const Guid& to, bool held) noexcept {
        const StateTreeBindingSegment path[] = {
            FieldSegment<PropertyRefSourceData>(*this, "result")};
        const StateTreeBindingSegment target[] = {BagValue(), HeldReference(*this)};
        return BindPath(*this, from, Segments(path), to, Segments(target, held ? 2 : 1));
    }

    // 매개변수 from의 ref → 매개변수 to의 ref다.
    bool Forward(const Guid& from, const Guid& to) noexcept {
        const StateTreeBindingSegment path[] = {BagValue()};
        return BindPath(*this, from, Segments(path), to, Segments(path));
    }

    PropertyRefSourceData source;
    PropertyRefSourceData own;
    PropertyRefData refs;
    Guid sourceTask;
    Guid ownTask;
    Guid callId;
    Guid globals;
};

int32 ResultOf(ExecRun& run, const StateTreeTemplate& templ, const Guid& task) noexcept {
    const StateTreeRuntimeNode& node = state_tree_binding_test::NodeOf(templ, task);
    const auto* const data = static_cast<const PropertyRefSourceData*>(
        run.data.GetMutable(templ, node.InstanceDataHandle()));
    return data != nullptr ? data->result : -1;
}

} // namespace

// 부른 에셋의 노드가 부르는 에셋의 task 출력을 읽고 쓴다. ref가 struct 안에 있어도 같다. 번호가
// 같은 자기 에셋의 자리는 그대로다.
TEST(StateTreeLinkedAssetReference_ReadAndWrite) {
    for (const bool held : {false, true}) {
        ReferenceAssets tree(held);
        REQUIRE(tree.ready);
        Counter counter(TestCall::EnterState);
        tree.Use(tree.asset);
        const Guid writer = AddRefTask(tree, tree.x, "Writer", tree.refs, &counter);
        REQUIRE(writer != Guid{} && Follow(tree, tree.globals, writer, held));
        AssetRun run(tree);
        REQUIRE(run.started && run.ActiveIs("Root.Call.Fight.X"));
        CHECK(counter.calls == 1 && counter.code == ErrorCode::None);
        CHECK(counter.value == SourceValue);
        CHECK(ResultOf(run, *run.data.Template(), tree.sourceTask) == WrittenValue);
        CHECK(ResultOf(run, *run.asset, tree.ownTask) == OtherValue);
        CHECK(run.Stops());
    }
}

// 전역이 끝난 에셋을 다시 열어도 새 tree의 노드가 같은 자리에 닿는다(10.12절).
TEST(StateTreeLinkedAssetReference_Reopened) {
    ReferenceAssets tree;
    REQUIRE(tree.ready);
    tree.scene.Schema(tree.host)->selectionRules = StateTreeStateSelectionRules::None;
    tree.Finish(tree.ag, Status::Succeeded);
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.call).IsNull());
    Counter counter(TestCall::EnterState);
    tree.Use(tree.asset);
    const Guid writer = AddRefTask(tree, tree.x, "Writer", tree.refs, &counter);
    REQUIRE(writer != Guid{} && Follow(tree, tree.globals, writer));
    AssetRun run(tree);
    REQUIRE(run.started && counter.calls == 1 && counter.value == SourceValue);
    const uint32 before = run.context.ActiveStates().TreeOf(2);
    CHECK(run.Ticks("Root.Call.Fight.X"));
    CHECK(run.context.ActiveStates().TreeOf(2) != before);
    CHECK(counter.calls == 2 && counter.code == ErrorCode::None);
    // 앞에서 쓴 값이다.
    CHECK(counter.value == WrittenValue);
    CHECK(run.Stops());
}

// 부른 에셋 안의 Subtree와 세 번째 에셋까지 넘겨도 처음 자리에 닿는다.
TEST(StateTreeLinkedAssetReference_Nested) {
    ReferenceAssets tree;
    REQUIRE(tree.ready);
    Counter counter(TestCall::EnterState);
    tree.third = tree.scene.Tree(3);
    tree.Use(tree.third);
    const Guid deepGlobals = AddGlobalReference(tree);
    const ObjectHandle deep = tree.Root("Deep");
    const Guid writer = AddRefTask(tree, deep, "Writer", tree.refs, &counter);
    REQUIRE(deepGlobals != Guid{} && writer != Guid{} && Follow(tree, deepGlobals, writer));
    tree.Use(tree.asset);
    const ObjectHandle sub = tree.Subtree(ObjectHandle{}, "Sub");
    const Guid subReference =
        state_tree_parameter_ref_test::AddReference(tree, sub, StateTreeParameterRef::To<int32>());
    const ObjectHandle toSub = tree.Linked(tree.fightState, "ToSub", sub);
    const Guid toSubId = AddParametersId(tree, toSub);
    const ObjectHandle toDeep = tree.CallAsset(sub, "ToDeep", tree.third);
    const Guid toDeepId = AddParametersId(tree, toDeep);
    REQUIRE(subReference != Guid{} && toSubId != Guid{} && toDeepId != Guid{});
    REQUIRE(tree.Forward(tree.globals, toSubId) && tree.Forward(subReference, toDeepId));
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, toSub).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.Call.Fight.ToSub.Sub.ToDeep.Deep"));
    CHECK(counter.calls == 1 && counter.code == ErrorCode::None && counter.value == SourceValue);
    CHECK(ResultOf(run, *run.data.Template(), tree.sourceTask) == WrittenValue);
    CHECK(ResultOf(run, *run.asset, tree.ownTask) == OtherValue);
    CHECK(run.Stops());
}

// 부른 에셋의 전역 task는 고르는 동안 시작한다. 부르는 상태의 부모가 이미 활성이면 그 자리에
// 닿고, 아직 들어가지 않았으면 NotFound다.
TEST(StateTreeLinkedAssetReference_WhileSelecting) {
    for (const bool entered : {false, true}) {
        ReferenceAssets tree;
        REQUIRE(tree.ready);
        if (entered) {
            tree.Get<StateTreeState>(tree.root)->selectionBehavior =
                StateTreeStateSelectionBehavior::TryEnterState;
            REQUIRE(!tree.Goto(tree.root, Trigger::OnTick, tree.call).IsNull());
        }

        Counter counter(TestCall::EnterState);
        tree.Use(tree.asset);
        const Guid writer = AddRefTask(tree, ObjectHandle{}, "Writer", tree.refs, &counter);
        REQUIRE(writer != Guid{} && Follow(tree, tree.globals, writer));
        AssetRun run(tree);
        REQUIRE(run.started);
        if (entered) {
            CHECK(run.Ticks("Root.Call.Fight.X"));
        }

        CHECK(counter.calls == 1);
        CHECK(counter.code == (entered ? ErrorCode::None : ErrorCode::NotFound));
        CHECK(ResultOf(run, *run.data.Template(), tree.sourceTask) ==
              (entered ? WrittenValue : SourceValue));
        CHECK(run.Stops());
    }
}

// 상태 매개변수를 가리키는 ref는 고르는 동안 그 선택의 임시 값에 닿는다. 더 높은 전환에 밀려난
// 선택의 tree가 멈출 때도 같고, 유지되는 상태의 값은 바뀌지 않는다.
TEST(StateTreeLinkedAssetReference_Displaced) {
    AssetTree tree;
    REQUIRE(tree.ready);
    const Guid parameters = state_tree_parameter_test::AddParameters(tree, tree.root, SourceValue);
    const Guid callId = AddParametersId(tree, tree.call);
    const StateTreeBindingSegment value[] = {BagValue()};
    REQUIRE(parameters != Guid{} && callId != Guid{});
    REQUIRE(BindPath(tree, parameters, Segments(value), callId, Segments(value)));
    // 새 Root와 Call을 고르는 전환을 Root를 유지하는 전환이 밀어낸다.
    const ObjectHandle again = tree.Goto(tree.root, Trigger::OnTick, tree.root);
    REQUIRE(!again.IsNull());
    tree.Get<StateTreeTransition>(again)->reactivateTargetState =
        StateTreeTransitionChangeTypeRules::ForceChanged;
    REQUIRE(
        !tree.Goto(tree.root, Trigger::OnTick, tree.b, StateTreeTransitionPriority::High).IsNull());

    constexpr usize ExpectedCalls = 4;
    int32 values[ExpectedCalls] = {};
    usize calls = 0;
    state_tree_property_ref_test::CallbackOf count([&](StateTreeExecutionContext& context,
                                                       const StateTreeRuntimeNode& node,
                                                       TestCall call) noexcept {
        if (call != TestCall::EnterState && call != TestCall::ExitState) {
            return;
        }

        const StateTreePropertyRef& reference =
            context.InstanceDataAs<PropertyRefData>(node)->count;
        int32 read = -1;
        CHECK(reference.TryRead(context, read));
        CHECK(reference.TryWrite(context,
                                 read + (call == TestCall::EnterState ? EnterStep : ExitStep)));
        if (calls < ExpectedCalls) {
            values[calls] = read;
        }

        ++calls;
    });
    const PropertyRefData refs;
    tree.Use(tree.asset);
    const Guid globals = AddGlobalReference(tree);
    const Guid writer = AddRefTask(tree, ObjectHandle{}, "Writer", refs, &count);
    REQUIRE(globals != Guid{} && writer != Guid{} && Follow(tree, globals, writer));
    AssetRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Fight.X"));
    CHECK(run.Ticks("Root.B"));
    // 시작, 밀려난 선택의 시작과 멈춤, 활성이던 tree의 멈춤이다.
    REQUIRE(calls == ExpectedCalls);
    CHECK(values[0] == SourceValue && values[1] == SourceValue);
    CHECK(values[2] == SourceValue + EnterStep && values[3] == SourceValue + EnterStep);
    CHECK(state_tree_parameter_test::ActiveValue(run, "Root") ==
          SourceValue + EnterStep + ExitStep);
    CHECK(run.Stops());
}

// 첫 에셋과 바꾸기로 부른 에셋의 전역 ref는 채울 상태가 없다.
TEST(StateTreeLinkedAssetReference_Unbound) {
    for (const bool overridden : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        PropertyRefData refs;
        Counter counter(TestCall::EnterState);
        ObjectHandle owner = tree.root;
        if (overridden) {
            tree.Get<StateTreeState>(tree.call)->tag.id = tree.fight;
            tree.third = tree.scene.Tree(3);
            tree.Use(tree.third);
            owner = tree.Root("Bow");
        }

        const Guid globals = AddGlobalReference(tree);
        const Guid writer = AddRefTask(tree, owner, "Writer", refs, &counter);
        REQUIRE(globals != Guid{} && writer != Guid{} && Follow(tree, globals, writer));
        AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
        if (overridden) {
            StateTreeLinkedOverride item;
            item.stateTag.id = tree.fight;
            item.asset = tree.third;
            REQUIRE(run.data.SetLinkedOverrides(tree.scene.registry.Types(), {&item, 1}));
        }

        REQUIRE(run.Starts());
        CHECK(run.ActiveIs(overridden ? "Root.Call.Bow" : "Root.Call.Fight.X"));
        CHECK(counter.calls == 1 && counter.code == ErrorCode::NotReady);
        CHECK(run.Stops());
    }
}

// ref를 담은 struct를 전역 매개변수에서 통째로 복사하면 번호가 다른 에셋의 것으로 읽히므로
// 막는다(SRD93). 노드의 property ref를 담은 struct도 같다. 그 안의 매개변수 ref는 하나씩 묶을 수
// 있다.
TEST(StateTreeLinkedAssetReference_HolderCopy) {
    enum class Case : uint8 {
        ParameterReference,
        PropertyReference,
        Member
    };

    for (const Case item : {Case::ParameterReference, Case::PropertyReference, Case::Member}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        AssetScene tree;
        REQUIRE(tree.Ready());
        const ObjectHandle root = tree.Root("Root");
        auto* const data = tree.Get<StateTree>(tree.host);
        REQUIRE(item == Case::PropertyReference
                    ? MakeStructBag(tree, PropertyRefRequiredData{}, data->parameters)
                    : MakeStructBag(tree, ParameterRefNodeData{}, data->parameters));
        data->parametersId = tree.scene.NextId();
        const StateTreeBindingSegment whole[] = {BagValue()};
        const PropertyRefData refs;
        const PropertyRefNestedData nested(tree.scene.env.allocator);
        switch (item) {
        case Case::ParameterReference: {
            const Guid own =
                state_tree_parameter_ref_test::AddHolder(tree, root, ParameterRefNodeData{});
            REQUIRE(own != Guid{} &&
                    BindPath(tree, data->parametersId, Segments(whole), own, Segments(whole)));
            break;
        }
        case Case::PropertyReference: {
            const Guid node = AddRefTask(tree, root, "Copy", nested);
            const StateTreeBindingSegment input[] = {
                FieldSegment<PropertyRefNestedData>(tree, "input")};
            REQUIRE(node != Guid{} &&
                    BindPath(tree, data->parametersId, Segments(whole), node, Segments(input)));
            break;
        }
        case Case::Member: {
            const Guid writer = AddRefTask(tree, root, "Writer", refs);
            REQUIRE(writer != Guid{} && Follow(tree, data->parametersId, writer, true));
            break;
        }
        }

        const bool copies = item != Case::Member;
        const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(tree.host);
        CHECK((templ.Get() != nullptr) == !copies);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::GlobalReferenceCopyTemplate) ==
              (copies ? 1u : 0u));
        CHECK(logs.CountContaining(LogLevel::Error, "") == (copies ? 1u : 0u));
    }
}

} // namespace state_tree_linked_asset_reference_tests_file

} // namespace rocks::test
