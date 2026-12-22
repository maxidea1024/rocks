#include "StateTreeLinkedAssetTestSupport.h"
#include "StateTreeParameterRefTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTreeTestFixtures/TestOtherSchema.generated.h>
#include <StateTreeTestFixtures/TestOtherSchema.h>

// 상태 태그로 연결 에셋을 바꾸는 시험이다(Docs/Design/StateTree 10.11절, SR4d2): 맞는 항목 찾기,
// 부를 수 없는 까닭, 매개변수, 실행 중 바꾸기, 할당 실패.
namespace rocks::test {

namespace state_tree_linked_override_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using state_tree_fixture::ParameterRefNodeData;
using state_tree_parameter_test::AddGlobals;
using state_tree_parameter_test::AddParameters;
using state_tree_parameter_test::FeedNode;
using state_tree_parameter_test::FeedParameters;
using state_tree_parameter_test::MakeValueBag;
using state_tree_parameter_test::ValueName;
using Rule = StateTreeTransitionChangeTypeRules;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr int32 ArcherValue = 3;
constexpr int32 OverrideValue = 30;
constexpr int32 OwnValue = 10;
constexpr int32 SpeedValue = 7;
constexpr uint64 MaxAttempts = 1000;
constexpr Guid UnknownId{0x5354C0DE00000002ull, 1};

constexpr const char* NoDictionaryError =
    "State Tree ({Asset}) needs a tag dictionary to match linked asset overrides ({Code})";
constexpr const char* NoTemplateError =
    "State Tree ({Asset}) state '{State}' can't enter its linked asset: no template was added for "
    "it";
constexpr const char* RecursionError =
    "State Tree ({Asset}) state '{State}' can't recursively enter linked asset '{Target}'";
constexpr const char* SchemaError =
    "State Tree ({Asset}) state '{State}' can't enter: linked asset '{Target}' does not have a "
    "compatible schema";
constexpr const char* BoundWarning =
    "State Tree ({Asset}) state '{State}' can't be overridden: its parameters have bindings";
constexpr const char* MissingWarning =
    "State Tree ({Asset}) override for tag '{Tag}': parameter {Id} is not in the given parameters";
constexpr const char* ReferenceWarning =
    "State Tree ({Asset}) override for tag '{Tag}': parameter {Id} holds a property reference and "
    "can't be overridden";
constexpr const char* MismatchWarning =
    "State Tree ({Asset}) override for tag '{Tag}': parameter {Id} does not match linked asset "
    "'{Target}'. The default value is used";

StateTreeLinkedOverride Item(const Guid& tag, ObjectHandle asset) noexcept {
    StateTreeLinkedOverride item;
    item.stateTag.id = tag;
    item.asset = asset;
    return item;
}

// AssetTree의 Call에 태그 Game.Mode.Fight를 주고, 바꿀 에셋 third(전역 Value = ArcherValue,
// 뿌리 Bow[BW(value ← Value)])를 더한 것이다.
struct OverrideTree : AssetTree {
    explicit OverrideTree(
        TypeId schema = GeneratedType<state_tree_fixture::TestSchema>::Id()) noexcept {
        Get<StateTreeState>(call)->tag.id = fight;
        third = scene.Tree(3, schema);
        Use(third);
        bow = Root("Bow");
        const ObjectHandle task = Task(bow, "BW");
        globals = AddGlobals(*this, ArcherValue);
        ready = ready && globals != Guid{} && !task.IsNull() &&
                FeedNode(*this, globals, IdOf<ProbeTask>(*this, task));
        Use(host);
    }

    // run의 표를 items로 바꾼다.
    bool Set(ExecRun& run, Span<const StateTreeLinkedOverride> items) noexcept {
        return run.data.SetLinkedOverrides(scene.registry.Types(), items).IsOk();
    }

    ObjectHandle bow;
    Guid globals;
};

// Value·Speed 묶음이다(서술 id는 ValueId·SpeedId).
bool MakePairBag(ExecScene& exec, int32 value, PropertyBag& out) noexcept {
    const BagMember members[] = {{"Value", PropertyBagPropertyType::Int32},
                                 {"Speed", PropertyBagPropertyType::Int32}};
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out) &&
           out.SetInt64(ValueName, value).IsOk() && out.SetInt64(SpeedName, SpeedValue).IsOk();
}

// 원래 에셋의 전역 매개변수를 Value·Speed로 두고 Call이 Value를 OwnValue로 바꾸게 한다. 바꿀
// 에셋(Value 하나)과 배치가 다르다.
bool GiveCallParameters(OverrideTree& tree) noexcept {
    auto* const data = tree.Get<StateTree>(tree.asset);
    data->parametersId = tree.scene.NextId();
    return MakePairBag(tree, 0, data->parameters) &&
           AddPair(tree, tree.call, OwnValue, SpeedValue) != Guid{} &&
           Override(tree, tree.call, ValueId);
}

} // namespace

// 태그가 맞는 상태는 원래 에셋 대신 바꾼 에셋을 부른다. 원래 에셋이 비어 있어도 된다.
TEST(StateTreeLinkedOverride_Replaces) {
    for (const bool empty : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        OverrideTree tree;
        REQUIRE(tree.ready);
        ObjectHandle target = tree.call;
        if (empty) {
            tree.Get<StateTreeState>(tree.call)->enabled = false;
            target = tree.CallAsset(tree.root, "Empty", ObjectHandle{});
            tree.Get<StateTreeState>(target)->tag.id = tree.fight;
            REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, target).IsNull());
        }

        AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
        const StateTreeLinkedOverride item = Item(tree.fight, tree.third);
        REQUIRE(run.ready && tree.Set(run, {&item, 1}) && run.Starts());
        CHECK(empty ? run.Ticks("Root.Empty.Bow") : run.ActiveIs("Root.Call.Bow"));
        CHECK(ValuesAre(tree.log, "BW", TestCall::EnterState, ArcherValue));
        CHECK(tree.log.Count("AG", TestCall::EnterState) == 0);
        CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
        CHECK(run.Stops());
    }
}

// 상태 태그의 부모 태그도 맞고, 목록에서 처음 맞는 항목을 쓴다. 다른 태그와 빈 태그는 맞지 않는다.
TEST(StateTreeLinkedOverride_Matching) {
    enum class Case : uint8 {
        Parent,
        FirstWins,
        OtherTag,
        EmptyTag,
        UntaggedState
    };

    for (const Case item :
         {Case::Parent, Case::FirstWins, Case::OtherTag, Case::EmptyTag, Case::UntaggedState}) {
        OverrideTree tree;
        REQUIRE(tree.ready);
        if (item == Case::UntaggedState) {
            tree.Get<StateTreeState>(tree.call)->tag = tags::Tag{};
        }

        AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
        StateTreeLinkedOverride items[] = {Item(tree.game, tree.third),
                                           Item(tree.fight, tree.asset)};
        switch (item) {
        case Case::Parent:
        case Case::FirstWins:
        case Case::UntaggedState:
            break;
        case Case::OtherTag:
            items[0].stateTag.id = tree.other;
            break;
        case Case::EmptyTag:
            items[0].stateTag = tags::Tag{};
            break;
        }

        const usize count = item == Case::Parent ? 1 : 2;
        REQUIRE(run.ready && tree.Set(run, {items, count}) && run.Starts());
        const bool replaced = item == Case::Parent || item == Case::FirstWins;
        CHECK(run.ActiveIs(replaced ? "Root.Call.Bow" : "Root.Call.Fight.X"));
        CHECK(run.Stops());
    }
}

// 부를 수 없으면 원래 에셋으로 돌아가지 않고 그 상태를 고르지 못한다.
TEST(StateTreeLinkedOverride_CannotEnter) {
    enum class Case : uint8 {
        NoDictionary,
        NoAsset,
        NoTemplate,
        OtherSchema,
        Recursion
    };

    struct Row {
        Case item;
        // null이면 진단이 없다.
        const char* error;
    };

    for (const Row row :
         {Row{Case::NoDictionary, NoDictionaryError}, Row{Case::NoAsset, nullptr},
          Row{Case::NoTemplate, NoTemplateError}, Row{Case::OtherSchema, SchemaError},
          Row{Case::Recursion, RecursionError}}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        OverrideTree tree(row.item == Case::OtherSchema
                              ? GeneratedType<state_tree_fixture::TestOtherSchema>::Id()
                              : GeneratedType<state_tree_fixture::TestSchema>::Id());
        REQUIRE(tree.ready);
        AssetTemplates templates(tree);
        REQUIRE(templates.ready);
        if (row.item == Case::NoTemplate) {
            templates.third = SharedPtr<const StateTreeTemplate>();
        }

        AssetRun run(templates, tree, tree.scene.env.allocator);
        REQUIRE(run.ready);
        ObjectHandle asset = tree.third;
        if (row.item == Case::NoAsset) {
            asset = ObjectHandle{};
        } else if (row.item == Case::Recursion) {
            asset = tree.host;
            REQUIRE(run.data.AddLinkedTemplate(templates.host));
        }

        const StateTreeLinkedOverride item = Item(tree.fight, asset);
        REQUIRE(tree.Set(run, {&item, 1}));
        if (row.item == Case::NoDictionary) {
            StateTreeExecutionContext bare(run.data);
            CHECK(bare.Start() == Status::Running);
        } else {
            CHECK(run.Starts());
        }

        CHECK(run.ActiveIs("Root.B"));
        CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
        CHECK(logs.CountContaining(LogLevel::Error, "") == (row.error != nullptr ? 1u : 0u));
        if (row.error != nullptr) {
            CHECK(logs.Count(LogLevel::Error, row.error) == 1);
        }

        CHECK(run.Stops());
    }
}

// 바꾼 에셋의 매개변수는 그 기본값에 항목의 값을 얹은 것이다. 상태의 매개변수는 쓰지 않는다. 맞지
// 않는 id는 알리고 기본값을 쓴다.
TEST(StateTreeLinkedOverride_Parameters) {
    enum class Case : uint8 {
        Default,
        NotListed,
        Listed,
        Missing,
        OtherType,
        Reference,
        ReferenceHolder
    };

    struct Row {
        Case item;
        int32 value;
        const char* warning;
    };

    for (const Row row :
         {Row{Case::Default, ArcherValue, nullptr}, Row{Case::NotListed, ArcherValue, nullptr},
          Row{Case::Listed, OverrideValue, nullptr},
          Row{Case::Missing, ArcherValue, MissingWarning},
          Row{Case::OtherType, ArcherValue, MismatchWarning},
          Row{Case::Reference, ArcherValue, nullptr},
          Row{Case::ReferenceHolder, ArcherValue, ReferenceWarning}}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        OverrideTree tree;
        REQUIRE(tree.ready);
        const AssetTemplates templates(tree);
        REQUIRE(templates.ready);
        AssetRun run(templates, tree, tree.scene.env.allocator);
        PropertyBag bag;
        Guid ids[] = {ValueId, ValueId};
        TypeRegistry& types = tree.scene.registry.Types();
        Allocator& allocator = tree.scene.env.allocator;
        switch (row.item) {
        case Case::Default:
        case Case::NotListed:
        case Case::Listed:
            REQUIRE(MakeValueBag(tree, OverrideValue, bag));
            break;
        case Case::Missing:
            REQUIRE(MakeValueBag(tree, OverrideValue, bag));
            ids[0] = UnknownId;
            ids[1] = UnknownId;
            break;
        case Case::OtherType: {
            const BagMember members[] = {{"Value", PropertyBagPropertyType::String}};
            REQUIRE(MakeBag(types, allocator, members, bag));
            break;
        }
        case Case::Reference:
            REQUIRE(state_tree_parameter_ref_test::MakeReferenceBag(
                tree, StateTreeParameterRef::To<int32>(), bag));
            break;
        case Case::ReferenceHolder: {
            const BagMember members[] = {{"Value", PropertyBagPropertyType::Struct,
                                          GeneratedType<ParameterRefNodeData>::Id()}};
            REQUIRE(MakeBag(types, allocator, members, bag));
            break;
        }
        }

        StateTreeLinkedOverride item = Item(tree.fight, tree.third);
        item.parameters = row.item == Case::Default ? nullptr : &bag;
        if (row.item != Case::Default && row.item != Case::NotListed) {
            item.parameterOverrides = ids;
        }

        REQUIRE(run.ready && tree.Set(run, {&item, 1}));
        // 받는 쪽이 사본을 가진다.
        bag.Reset();
        REQUIRE(run.Starts() && run.ActiveIs("Root.Call.Bow"));
        CHECK(ValuesAre(tree.log, "BW", TestCall::EnterState, row.value));
        CHECK(run.Stops());
        REQUIRE(run.Starts());
        CHECK(ValuesAre(tree.log, "BW", TestCall::EnterState, row.value, row.value));
        CHECK(run.Stops());
        // 값은 template마다 한 번 만들므로 알림도 한 번이다.
        CHECK(logs.CountContaining(LogLevel::Warning, "") == (row.warning != nullptr ? 1u : 0u));
        if (row.warning != nullptr) {
            CHECK(logs.Count(LogLevel::Warning, row.warning) == 1);
        }

        // template을 바꿔 넣으면 새 기본값으로 다시 만든다.
        tree.Use(tree.third);
        auto* const data = tree.Get<StateTree>(tree.third);
        REQUIRE(data->parameters.SetInt64(ValueName, OwnValue));
        const SharedPtr<const StateTreeTemplate> newer = tree.BuildOf(tree.third);
        REQUIRE(newer.Get() != nullptr && run.data.AddLinkedTemplate(newer) && run.Starts());
        CHECK(state_tree_parameter_test::ActiveValue(run, "Call") ==
              (row.item == Case::Listed ? OverrideValue : OwnValue));
        CHECK(run.Stops());
    }
}

// 항목이 바꾸지만 부를 에셋에 없는 매개변수도 알린다. 전역 매개변수가 아예 없는 에셋도 같다.
TEST(StateTreeLinkedOverride_ParametersNotInAsset) {
    for (const bool hasGlobals : {true, false}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        OverrideTree tree;
        REQUIRE(tree.ready);
        if (!hasGlobals) {
            tree.third = tree.scene.Tree(4);
            tree.Use(tree.third);
            REQUIRE(!tree.Root("Bow").IsNull());
            tree.Use(tree.host);
        }

        PropertyBag bag;
        REQUIRE(MakePairBag(tree, OverrideValue, bag));
        const Guid ids[] = {ValueId, SpeedId};
        StateTreeLinkedOverride item = Item(tree.fight, tree.third);
        item.parameters = &bag;
        item.parameterOverrides = ids;
        AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
        REQUIRE(run.ready && tree.Set(run, {&item, 1}) && run.Starts());
        CHECK(run.ActiveIs("Root.Call.Bow"));
        if (hasGlobals) {
            CHECK(ValuesAre(tree.log, "BW", TestCall::EnterState, OverrideValue));
        }

        CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == (hasGlobals ? 1u : 2u));
        CHECK(logs.CountContaining(LogLevel::Warning, "") == (hasGlobals ? 1u : 2u));
        CHECK(run.Stops());
    }
}

// 상태가 원래 에셋에 준 매개변수는 바꾼 에셋에 쓰이지 않는다. 표를 비우면 다시 쓰인다.
TEST(StateTreeLinkedOverride_IgnoresStateParameters) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    OverrideTree tree;
    REQUIRE(tree.ready && GiveCallParameters(tree));
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    const StateTreeLinkedOverride item = Item(tree.fight, tree.third);
    REQUIRE(run.ready && tree.Set(run, {&item, 1}) && run.Starts());
    CHECK(run.ActiveIs("Root.Call.Bow"));
    CHECK(ValuesAre(tree.log, "BW", TestCall::EnterState, ArcherValue));
    CHECK(state_tree_parameter_test::ActiveValue(run, "Call") == ArcherValue);
    CHECK(run.Stops());
    REQUIRE(tree.Set(run, {}) && run.Starts());
    CHECK(run.ActiveIs("Root.Call.Fight.X"));
    CHECK(state_tree_parameter_test::ActiveValue(run, "Call") == OwnValue);
    CHECK(run.Stops());
    CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
}

// 첫 event 후보로 바꾼 에셋을 부르다 표가 비고 그 후보가 실패하면, 다음 후보는 상태의 매개변수로
// 원래 에셋을 부른다.
TEST(StateTreeLinkedOverride_ClearedBetweenCandidates) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    OverrideTree tree;
    REQUIRE(tree.ready && GiveCallParameters(tree));
    const TypeId payload = GeneratedType<state_tree_fixture::TestContextValue>::Id();
    REQUIRE(state_tree_event_test::RequireEvent(
        tree, tree.call, state_tree_event_test::EventDesc(tree.mode, payload)));
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
    AssetRun* running = nullptr;
    uint32 cleared = 0;
    state_tree_property_ref_test::CallbackOf clear(
        [&](StateTreeExecutionContext&, const StateTreeRuntimeNode&, TestCall call) noexcept {
            if (call == TestCall::EnterState) {
                ++cleared;
                CHECK(tree.Set(*running, {}));
            }
        });
    const state_tree_fixture::PropertyRefData refs;
    tree.Use(tree.third);
    REQUIRE(AddRefTask(tree, ObjectHandle{}, "Clear", refs, &clear) != Guid{});
    // 바꾼 에셋에는 들어갈 상태가 없다.
    tree.Get<StateTreeState>(tree.bow)->enabled = false;
    tree.Use(tree.host);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    running = &run;
    const StateTreeLinkedOverride item = Item(tree.fight, tree.third);
    REQUIRE(run.ready && tree.Set(run, {&item, 1}) && run.Starts());
    REQUIRE(run.ActiveIs("Root.B"));
    REQUIRE(state_tree_event_test::Send(tree, run.context, tree.mode, 1));
    REQUIRE(state_tree_event_test::Send(tree, run.context, tree.mode, 2));
    CHECK(run.Ticks("Root.Call.Fight.X"));
    CHECK(cleared == 1);
    CHECK(state_tree_parameter_test::ActiveValue(run, "Call") == OwnValue);
    CHECK(run.Stops());
    CHECK(logs.CountContaining(LogLevel::Error, "") == 0);
}

// 매개변수에 binding이 있는 상태(대상이든 소스든)는 바꿀 수 없다. 한 번 알리고 원래 에셋을 부른다.
TEST(StateTreeLinkedOverride_BoundParameters) {
    for (const bool asSource : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        OverrideTree tree;
        REQUIRE(tree.ready);
        const Guid hostGlobals = AddGlobals(tree, OwnValue);
        tree.Use(tree.asset);
        REQUIRE(AddGlobals(tree, OwnValue) != Guid{});
        tree.Use(tree.host);
        const Guid own = AddParameters(tree, tree.call, OwnValue);
        REQUIRE(hostGlobals != Guid{} && own != Guid{});
        REQUIRE(asSource ? FeedNode(tree, own, IdOf<ProbeTask>(tree, tree.ct))
                         : FeedParameters(tree, hostGlobals, own));
        AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
        const StateTreeLinkedOverride item = Item(tree.fight, tree.third);
        REQUIRE(run.ready && tree.Set(run, {&item, 1}));
        for (uint32 round = 0; round < 2; ++round) {
            REQUIRE(run.Starts());
            CHECK(run.ActiveIs("Root.Call.Fight.X"));
            CHECK(run.Stops());
        }

        CHECK(logs.Count(LogLevel::Warning, BoundWarning) == 1);
        CHECK(logs.CountContaining(LogLevel::Warning, "") == 1);
    }
}

// 실행 중에 바꾼 표는 새로 들어가는 상태부터 쓴다. 유지되는 상태는 부르던 에셋을 계속 쓴다. Stop
// 뒤에도 남고 Initialize가 비운다.
TEST(StateTreeLinkedOverride_ChangeWhileRunning) {
    for (const bool changed : {false, true}) {
        OverrideTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle again = tree.Goto(tree.root, Trigger::OnTick, tree.call);
        REQUIRE(!again.IsNull());
        if (changed) {
            tree.Get<StateTreeTransition>(again)->reactivateTargetState = Rule::ForceChanged;
        }

        const AssetTemplates templates(tree);
        AssetRun run(templates, tree, tree.scene.env.allocator);
        REQUIRE(run.Starts() && run.ActiveIs("Root.Call.Fight.X"));
        const StateTreeLinkedOverride item = Item(tree.fight, tree.third);
        REQUIRE(tree.Set(run, {&item, 1}));
        CHECK(run.Ticks(changed ? "Root.Call.Bow" : "Root.Call.Fight.X"));
        CHECK(run.Stops());
        REQUIRE(run.Starts());
        CHECK(run.ActiveIs("Root.Call.Bow"));
        // 바꾼 에셋이 도는 동안 표를 비워도 같다.
        REQUIRE(tree.Set(run, {}));
        CHECK(run.Ticks(changed ? "Root.Call.Fight.X" : "Root.Call.Bow"));
        CHECK(run.Stops());

        REQUIRE(tree.Set(run, {&item, 1}));
        REQUIRE(run.data.Initialize(templates.host));
        REQUIRE(run.data.AddLinkedTemplate(templates.asset) && run.Starts());
        CHECK(run.ActiveIs("Root.Call.Fight.X"));
        CHECK(run.Stops());
    }
}

// 이어 쓰는 상태가 전역이 끝난 에셋을 다시 열 때는 표를 다시 보지 않는다. 그 사이 표를 비워도
// 부르던 에셋과 바꾼 매개변수를 쓴다(10.12절).
TEST(StateTreeLinkedOverride_ReopenedKeepsAsset) {
    OverrideTree tree;
    REQUIRE(tree.ready);
    tree.scene.Schema(tree.host)->selectionRules = StateTreeStateSelectionRules::None;
    tree.Use(tree.third);
    const ObjectHandle global = tree.Task(ObjectHandle{}, "BG");
    tree.Use(tree.host);
    REQUIRE(!global.IsNull());
    tree.Finish(global, Status::Succeeded);
    REQUIRE(!tree.Goto(tree.call, Trigger::OnStateSucceeded, tree.call).IsNull());
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    PropertyBag bag;
    REQUIRE(run.ready && MakeValueBag(tree, OverrideValue, bag));
    const Guid ids[] = {ValueId};
    StateTreeLinkedOverride item = Item(tree.fight, tree.third);
    item.parameters = &bag;
    item.parameterOverrides = ids;
    REQUIRE(tree.Set(run, {&item, 1}) && run.Starts() && run.ActiveIs("Root.Call.Bow"));
    const uint32 before = run.context.ActiveStates().TreeOf(2);
    REQUIRE(tree.Set(run, {}));
    CHECK(run.Ticks("Root.Call.Bow"));
    CHECK(run.context.ActiveStates().TreeOf(2) != before);
    CHECK(ValuesAre(tree.log, "BW", TestCall::EnterState, OverrideValue, OverrideValue));
    CHECK(run.Stops());
}

// 넣기의 오류는 앞의 표를 그대로 둔다. 어느 할당이 실패해도 남는 자리와 블록이 없다.
TEST(StateTreeLinkedOverride_AllocationFailure) {
    OverrideTree tree;
    REQUIRE(tree.ready);
    const AssetTemplates templates(tree);
    REQUIRE(templates.ready);
    PropertyBag bag;
    REQUIRE(MakeValueBag(tree, OverrideValue, bag));
    const Guid ids[] = {ValueId};
    StateTreeLinkedOverride item = Item(tree.fight, tree.third);
    item.parameters = &bag;
    item.parameterOverrides = ids;
    {
        StateTreeInstanceData data(tree.scene.env.allocator);
        auto early = data.SetLinkedOverrides(tree.scene.registry.Types(), {&item, 1});
        CHECK(!early && early.Error() == ErrorCode::NotReady);
    }

    TreeLiveAllocator allocator(tree.scene.env.allocator);
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    const auto runAll = [&](uint64 failFrom, bool whileSetting) noexcept {
        tree.log.Clear();
        allocator.FailFrom(0);
        AssetRun run(templates, tree, allocator);
        CHECK(run.ready);
        const StateTreeLinkedOverride first = Item(tree.fight, tree.third);
        CHECK(tree.Set(run, {&first, 1}));
        if (whileSetting) {
            allocator.FailFrom(failFrom);
        }

        const bool set = tree.Set(run, {&item, 1});
        if (whileSetting) {
            allocator.FailFrom(0);
        } else {
            allocator.FailFrom(failFrom);
        }

        const bool running = run.context.Start() == Status::Running;
        allocator.FailFrom(0);
        // 넣지 못했으면 앞의 표(매개변수를 바꾸지 않는 항목)를 쓴다.
        const bool reached =
            running && run.ActiveIs("Root.Call.Bow") &&
            ValuesAre(tree.log, "BW", TestCall::EnterState, set ? OverrideValue : ArcherValue);
        CHECK(!whileSetting || reached);
        static_cast<void>(run.context.Stop());
        CHECK(run.data.ActiveSlotCount() == 0 && run.data.GlobalSlotCount() == 0);
        CHECK(Balanced(tree.log));
        return set && reached;
    };
    for (const bool whileSetting : {true, false}) {
        bool succeeded = false;
        // 실패할 할당이 없을 때까지 하나씩 뒤로 민다.
        for (uint64 attempt = 1; !succeeded && attempt < MaxAttempts; ++attempt) {
            succeeded = runAll(attempt, whileSetting);
            CHECK(allocator.live == 0);
        }

        CHECK(succeeded);
    }
}

} // namespace state_tree_linked_override_tests_file

} // namespace rocks::test
