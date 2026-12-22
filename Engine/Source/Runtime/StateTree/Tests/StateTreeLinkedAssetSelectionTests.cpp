#include "StateTreeLinkedAssetTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeExternalDataCollector.h>
#include <StateTree/StateTreeExternalDataDesc.h>
#include <StateTreeTestFixtures/TestExternalDataTask.generated.h>
#include <StateTreeTestFixtures/TestExternalDataTask.h>

// 다른 에셋을 부르는 상태의 선택 시험이다(Docs/Design/StateTree 10.10절, SR4d1b): 부를 수 없는
// 까닭마다의 진단, 고르다 만 에셋의 정리, 고르는 동안 읽는 값.
namespace rocks::test {

namespace state_tree_linked_asset_selection_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using Behavior = StateTreeStateSelectionBehavior;
using Priority = StateTreeTransitionPriority;
using Requirement = StateTreeExternalDataRequirement;
using Rule = StateTreeTransitionChangeTypeRules;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

// 두 에셋이 나눠 쓰는 문맥 서술 id다(scene이 주는 id와 겹치지 않는다).
constexpr Guid SharedContextId{0x5354C0DE00000001ull, 1};
constexpr int32 GlobalValue = 5;
constexpr int32 StartValue = 7;

constexpr const char* NoTemplateError =
    "State Tree ({Asset}) state '{State}' can't enter its linked asset: no template was added for "
    "it";
constexpr const char* RecursionError =
    "State Tree ({Asset}) state '{State}' can't recursively enter linked asset '{Target}'";
constexpr const char* TooManyError =
    "State Tree ({Asset}) state '{State}' can't enter linked asset '{Target}': more than {Limit} "
    "subtrees would be active";
constexpr const char* SchemaError =
    "State Tree ({Asset}) state '{State}' can't enter: linked asset '{Target}' does not have a "
    "compatible schema";
constexpr const char* ParametersError =
    "State Tree ({Asset}) state '{State}' parameters don't match linked asset '{Target}'. Compile "
    "the calling asset again";
constexpr const char* ExternalDataDebug =
    "State Tree ({Asset}) state '{State}' can't enter linked asset '{Target}': its external data "
    "is not available";
constexpr const char* GlobalsDebug =
    "State Tree ({Asset}) state '{State}' can't enter linked asset '{Target}': its global tasks "
    "completed ({Status})";

// 부른 에셋의 상태를 고르지 못해 Root.B로 시작했을 때의 드나들기다.
constexpr StringView OpenedAndClosed =
    "GT.Enter+ AE.TreeStart AG.Enter+ AG.Exit+ AE.TreeStop RT.Enter+ BT.Enter+";
constexpr StringView NeverOpened = "GT.Enter+ RT.Enter+ BT.Enter+";

// 필수 외부 data 하나를 바라는 전역 task를 지금 에셋에 더한다.
bool NeedExternalData(AssetScene& tree) noexcept {
    const ObjectHandle node =
        tree.scene.Node<state_tree_fixture::TestExternalDataTask>(tree.tree, "XD");
    auto* const task = tree.Get<state_tree_fixture::TestExternalDataTask>(node);
    if (task == nullptr) {
        return false;
    }

    task->firstType = GeneratedType<TestContextValue>::Id();
    task->firstRequirement = Requirement::Required;
    return tree.scene.Add(tree.tree, &StateTree::globalTasks, node);
}

// value 하나를 주거나(available) 거절하는 수집기다. 부른 template마다 한 번 불려야 한다.
class ValueCollector final : public StateTreeExternalDataCollector {
public:
    explicit ValueCollector(state_tree_test::TreeScene& scene) noexcept
        : type_(scene.registry.Types().AcquireValueType(GeneratedType<TestContextValue>::Id(),
                                                        TypeKind::Struct)) {
    }

    bool CollectExternalData(const StateTreeExecutionContext&, const StateTreeTemplate&,
                             Span<const StateTreeDataDesc>,
                             Span<StateTreeDataView> out) noexcept override {
        ++calls;
        if (!available || !type_) {
            return false;
        }

        for (StateTreeDataView& view : out) {
            view = StateTreeDataView::Struct(type_.Value(), &value);
        }

        return true;
    }

    TestContextValue value;
    bool available = true;
    uint32 calls = 0;

private:
    Result<TypeLease> type_;
};

} // namespace

// template을 넣지 않은 에셋은 고르지 못한다. 실행 한 번에 에셋마다 한 번만 알린다.
TEST(StateTreeLinkedAsset_SelectWithoutTemplate) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
    const AssetTemplates templates(tree);
    REQUIRE(templates.ready);
    REQUIRE(templates.host->LinkedAssets().Size() == 1);
    CHECK(templates.host->LinkedAssets()[0] == tree.asset);
    ExecRun run(templates.host, tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    CHECK(CallsAre(tree.log, NeverOpened, EnterExitGlobals));
    CHECK(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
    CHECK(logs.Count(LogLevel::Error, NoTemplateError) == 1);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(logs.Count(LogLevel::Error, NoTemplateError) == 2);

    // 실행 중에 넣으면 다음에 고를 때부터 쓴다. Stop 뒤에도 남고 Initialize가 비운다.
    REQUIRE(run.data.AddLinkedTemplate(templates.asset));
    CHECK(run.context.Tick(Step) == Status::Running && FrameCount(run) == 2);
    CHECK(run.context.Stop() == Status::Stopped);
    CHECK(run.context.Start() == Status::Running && FrameCount(run) == 2);
    CHECK(run.context.Stop() == Status::Stopped);
    REQUIRE(run.data.Initialize(templates.host));
    CHECK(run.context.Start() == Status::Running && FrameCount(run) == 1);
    CHECK(logs.Count(LogLevel::Error, NoTemplateError) == 3);
}

// 넣기의 오류와 바꾸기다. 도는 것은 옛 template을 계속 쓴다.
TEST(StateTreeLinkedAsset_AddTemplate) {
    AssetTree tree;
    REQUIRE(tree.ready);
    const AssetTemplates templates(tree);
    REQUIRE(templates.ready);
    StateTreeInstanceData data(tree.scene.env.allocator);
    auto early = data.AddLinkedTemplate(templates.asset);
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    REQUIRE(data.Initialize(templates.host));
    auto empty = data.AddLinkedTemplate(SharedPtr<const StateTreeTemplate>());
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);

    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.call).IsNull());
    AssetRun run(tree);
    REQUIRE(run.started);
    const SharedPtr<const StateTreeTemplate> newer = tree.BuildOf(tree.asset);
    REQUIRE(newer.Get() != nullptr && newer.Get() != run.asset.Get());
    REQUIRE(run.data.AddLinkedTemplate(newer));
    const StateTreeActiveStates& active = run.context.ActiveStates();
    CHECK(run.data.TemplateOf(active.Frames()[1].tree) == run.asset.Get());
    REQUIRE(run.Ticks("Root.B") && run.Ticks("Root.Call.Fight.X"));
    CHECK(run.data.TemplateOf(active.Frames()[1].tree) == newer.Get());
    CHECK(run.Stops());
}

// 에셋이 없는 상태는 조용히 고르지 못한다.
TEST(StateTreeLinkedAsset_SelectWithoutAsset) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    AssetScene tree;
    REQUIRE(tree.Ready());
    const ObjectHandle root = tree.Root("Root");
    const ObjectHandle empty = tree.CallAsset(root, "Empty", ObjectHandle{});
    REQUIRE(!empty.IsNull() && !tree.Child(root, "B").IsNull());
    tree.Get<StateTreeState>(empty)->tag.id = tree.mode;
    const SharedPtr<const StateTreeTemplate> templ = tree.BuildOf(tree.host);
    REQUIRE(templ.Get() != nullptr && templ->LinkedAssets().IsEmpty());
    ExecRun run(templ, tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(logs.CountContaining(LogLevel::Error, "") == 0);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 전역이 바로 끝나거나 뿌리에 들어가지 못하면 시작한 것을 멈추고 다음 자식으로 간다.
TEST(StateTreeLinkedAsset_SelectFails) {
    enum class Case : uint8 {
        GlobalFails,
        GlobalSucceeds,
        RootCondition
    };

    for (const Case item : {Case::GlobalFails, Case::GlobalSucceeds, Case::RootCondition}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        switch (item) {
        case Case::GlobalFails:
            tree.Get<ProbeTask>(tree.ag)->enterResult = Status::Failed;
            break;
        case Case::GlobalSucceeds:
            tree.Get<ProbeTask>(tree.ag)->enterResult = Status::Succeeded;
            break;
        case Case::RootCondition:
            tree.Use(tree.asset);
            REQUIRE(!tree.EnterCondition(tree.fightState, "FC", false).IsNull());
            tree.Use(tree.host);
            break;
        }

        state_tree_test::TreeLogs logs;
        LogInstallScope installed(logs.logs);
        AssetRun run(tree);
        REQUIRE(run.started);
        CHECK(run.ActiveIs("Root.B"));
        CHECK(CallsAre(tree.log, OpenedAndClosed, EnterExitGlobals));
        CHECK(run.data.GlobalSlotCount() == 1);
        CHECK(logs.CountContaining(LogLevel::Error, "") == 0);
        CHECK(logs.Count(LogLevel::Debug, GlobalsDebug) == (item == Case::RootCondition ? 0u : 1u));
        CHECK(run.Stops());
    }
}

// 서로 부르는 에셋은 같은 에셋이 다시 나오는 데서 멈춘다(SRD87).
TEST(StateTreeLinkedAsset_SelectRecursion) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.third = tree.scene.Tree(3);
    tree.Use(tree.third);
    const ObjectHandle deep = tree.Root("Deep");
    REQUIRE(!tree.CallAsset(deep, "Again", tree.asset).IsNull());
    REQUIRE(!tree.CallAsset(deep, "Host", tree.host).IsNull());
    REQUIRE(!tree.Child(deep, "Z").IsNull());
    tree.Use(tree.asset);
    const ObjectHandle inner = tree.CallAsset(tree.fightState, "Inner", tree.third);
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, inner).IsNull());
    tree.Use(tree.host);
    const AssetTemplates templates(tree);
    REQUIRE(templates.ready);
    AssetRun run(templates, tree, tree.scene.env.allocator);
    // 뿌리 에셋도 표에 넣어야 부르려 한다.
    REQUIRE(run.data.AddLinkedTemplate(templates.host) && run.Starts());
    CHECK(run.Ticks("Root.Call.Fight.Inner.Deep.Z"));
    CHECK(logs.Count(LogLevel::Error, RecursionError) == 2);
    CHECK(run.Stops());
}

// frame은 여덟까지다. 같은 에셋의 Subtree들이 자리를 다 쓰면 에셋을 부르지 못한다.
TEST(StateTreeLinkedAsset_SelectTooManyFrames) {
    for (const bool fits : {true, false}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        AssetScene tree;
        REQUIRE(tree.Ready());
        ObjectHandle parent = tree.Root("Root");
        const uint32 subtrees = StateTreeMaxActiveFrames - (fits ? 2 : 1);
        for (uint32 index = 0; index < subtrees; ++index) {
            const ObjectHandle sub = tree.Subtree(ObjectHandle{}, "S");
            REQUIRE(!tree.Linked(parent, "L", sub).IsNull());
            parent = sub;
        }

        REQUIRE(!tree.CallAsset(parent, "Call", tree.asset).IsNull());
        REQUIRE(!tree.Child(parent, "Z").IsNull());
        tree.Use(tree.asset);
        REQUIRE(!tree.Root("Fight").IsNull());
        AssetRun run(tree);
        REQUIRE(run.started);
        CHECK(run.data.Template()->MaxActiveFrames() == StateTreeMaxActiveFrames);
        CHECK(FrameCount(run) == (fits ? StateTreeMaxActiveFrames : StateTreeMaxActiveFrames - 1));
        CHECK(logs.Count(LogLevel::Error, TooManyError) == (fits ? 0u : 1u));
        CHECK(run.Stops());
    }
}

// 컴파일한 뒤 부르는 에셋이 바뀌면 부르지 않는다: 문맥 data 서술과 전역 매개변수의 배치다(SRD89).
TEST(StateTreeLinkedAsset_SelectMismatch) {
    for (const bool parameters : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        AssetTree tree;
        REQUIRE(tree.ready);
        const StateTreeExternalDataDesc descs[] = {{GeneratedType<TestContextValue>::Id(), "Value",
                                                    SharedContextId, Requirement::Optional}};
        const AssetTemplates before(tree);
        REQUIRE(before.ready);
        if (parameters) {
            tree.Use(tree.asset);
            REQUIRE(AddGlobals(tree, GlobalValue) != Guid{});
        } else {
            tree.scene.Schema(tree.asset)->contextDescs = descs;
        }

        AssetTemplates templates = before;
        templates.asset = tree.BuildOf(tree.asset);
        REQUIRE(templates.asset.Get() != nullptr);
        AssetRun run(templates, tree, tree.scene.env.allocator);
        REQUIRE(run.Starts());
        CHECK(run.ActiveIs("Root.B"));
        CHECK(CallsAre(tree.log, NeverOpened, EnterExitGlobals));
        CHECK(logs.Count(LogLevel::Error, parameters ? ParametersError : SchemaError) == 1);
        CHECK(logs.CountContaining(LogLevel::Error, "") == 1);
        CHECK(run.Stops());
    }
}

// 부른 에셋의 외부 data는 고를 때 모은다. 없으면 그 상태만 고르지 못하고 전체는 돈다. 한 문맥은
// 에셋마다 한 번 모은다.
TEST(StateTreeLinkedAsset_SelectExternalData) {
    for (const bool available : {true, false}) {
        state_tree_test::TreeLogs logs;
        LogInstallScope installed(logs.logs);
        AssetTree tree;
        REQUIRE(tree.ready);
        tree.Use(tree.asset);
        REQUIRE(NeedExternalData(tree));
        ValueCollector collector(tree.scene);
        collector.available = available;
        AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
        run.context.SetExternalDataCollector(&collector);
        REQUIRE(run.Starts());
        CHECK(run.ActiveIs(available ? "Root.Call.Fight.X" : "Root.B"));
        CHECK(collector.calls == 1);
        CHECK(logs.Count(LogLevel::Debug, ExternalDataDebug) == (available ? 0u : 1u));
        CHECK(logs.CountContaining(LogLevel::Error, "") == 0);
        CHECK(run.context.Tick(Step) == Status::Running && collector.calls == 1);
        CHECK(run.Stops());
    }
}

// 새 문맥은 도는 에셋마다 다시 모은다. 부른 에셋의 것이 없으면 그 호출이 실패하고 실행은 그대로다.
TEST(StateTreeLinkedAsset_TickExternalData) {
    AssetTree tree;
    REQUIRE(tree.ready);
    REQUIRE(NeedExternalData(tree));
    tree.Use(tree.asset);
    REQUIRE(NeedExternalData(tree));
    ValueCollector collector(tree.scene);
    AssetRun run(AssetTemplates(tree), tree, tree.scene.env.allocator);
    run.context.SetExternalDataCollector(&collector);
    REQUIRE(run.Starts());
    CHECK(collector.calls == 2);
    {
        state_tree_test::TreeLogs logs(LogLevel::Error);
        LogInstallScope installed(logs.logs);
        StateTreeExecutionContext bare(run.data, &tree.names.dictionary);
        CHECK(bare.Tick(Step) == Status::Failed);
        CHECK(bare.RunStatus() == Status::Running);
    }

    StateTreeExecutionContext context(run.data, &tree.names.dictionary);
    context.SetExternalDataCollector(&collector);
    CHECK(context.Tick(Step) == Status::Running && collector.calls == 4);
    CHECK(run.Stops());
}

// 부른 에셋만 태그 사전이 필요해도 없으면 고르지 않는다. 도는 동안 사전 없는 문맥의 Tick은
// 실패한다.
TEST(StateTreeLinkedAsset_SelectNeedsTags) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.Use(tree.asset);
    REQUIRE(!OnEvent(tree, tree.x, tree.y, EventDesc(tree.mode)).IsNull());
    const AssetTemplates templates(tree);
    REQUIRE(templates.ready && !templates.host->NeedsTagDictionary());
    AssetRun run(templates, tree, tree.scene.env.allocator);
    REQUIRE(run.ready);
    StateTreeExecutionContext bare(run.data);
    CHECK(bare.Start() == Status::Running && run.ActiveIs("Root.B"));
    CHECK(logs.CountContaining(LogLevel::Error, "") == 1);
    REQUIRE(run.Starts() && run.ActiveIs("Root.Call.Fight.X"));
    CHECK(bare.Tick(Step) == Status::Failed && bare.RunStatus() == Status::Running);
    CHECK(logs.CountContaining(LogLevel::Error, "") == 2);
    CHECK(run.Stops());
}

// 더 높은 우선순위가 밀어낸 선택이 연 에셋은 바로 닫는다. 대상이 상태여도 None이어도 같다.
TEST(StateTreeLinkedAsset_SelectDisplaced) {
    for (const bool none : {false, true}) {
        AssetTree tree;
        REQUIRE(tree.ready);
        tree.Get<StateTreeState>(tree.call)->enabled = false;
        const ObjectHandle second = tree.CallAsset(tree.root, "Second", tree.asset);
        REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, second).IsNull());
        const ObjectHandle above =
            none ? tree.Link(tree.root, Trigger::OnTick, Type::None, ObjectHandle{}, Priority::High)
                 : tree.Goto(tree.root, Trigger::OnTick, tree.c, Priority::High);
        REQUIRE(!above.IsNull());
        CHECK(TickGives(tree, none ? "Root.B" : "Root.C",
                        none ? "AE.TreeStart AG.Enter+ AG.Exit+ AE.TreeStop"
                             : "AE.TreeStart AG.Enter+ AG.Exit+ AE.TreeStop BT.Exit+ CCT.Enter+"));
    }
}

// 따라가던 전환이 에셋에 들어간 뒤 더 높은 우선순위의 전환이 다른 상태로 간다. 소스가 부른 에셋
// 안에 있어도 대상은 전환이 속한 에셋의 상태다. 버린 에셋은 고르기가 끝난 뒤 닫는다.
TEST(StateTreeLinkedAsset_SelectFollowDropped) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.Get<StateTreeState>(tree.call)->enabled = false;
    const ObjectHandle second = tree.CallAsset(tree.root, "Second", tree.asset);
    const ObjectHandle follow = tree.Child(tree.root, "Follow");
    REQUIRE(!second.IsNull() && !follow.IsNull());
    tree.Get<StateTreeState>(follow)->selectionBehavior = Behavior::TryFollowTransitions;
    REQUIRE(!tree.Goto(follow, Trigger::OnTick, second).IsNull());
    REQUIRE(!tree.Goto(follow, Trigger::OnTick, tree.c, Priority::High).IsNull());
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, follow).IsNull());
    CHECK(TickGives(tree, "Root.C",
                    "AE.TreeStart AG.Enter+ AG.Exit+ AE.TreeStop BT.Exit+ CCT.Enter+"));
}

// 부른 에셋의 condition은 고르는 동안 그 에셋의 evaluator 값을 읽는다. 옛 실행이 함께 있어도 새
// 실행의 값이다.
TEST(StateTreeLinkedAsset_SelectReadsEvaluator) {
    AssetTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle again = tree.Goto(tree.root, Trigger::OnTick, tree.call);
    REQUIRE(!again.IsNull());
    tree.Get<StateTreeTransition>(again)->reactivateTargetState = Rule::ForceChanged;
    tree.Use(tree.asset);
    tree.Get<ProbeEvaluator>(tree.ae)->instance.value = StartValue;
    const ObjectHandle condition = tree.EnterCondition(tree.fightState, "FC", true);
    REQUIRE(!condition.IsNull());
    REQUIRE(state_tree_parameter_test::Link(
        tree, IdOf<ProbeEvaluator>(tree, tree.ae), ProbeField(tree, "value"),
        IdOf<ProbeCondition>(tree, condition), ProbeField(tree, "value")));
    AssetRun run(tree);
    REQUIRE(run.started);
    CHECK(ValuesAre(tree.log, "FC", TestCall::TestCondition, StartValue));
    CHECK(run.Ticks("Root.Call.Fight.X"));
    // 옛 evaluator는 한 번 돌아 값이 달라졌다.
    CHECK(tree.log.Find("AE", TestCall::Tick).value != StartValue);
    CHECK(ValuesAre(tree.log, "FC", TestCall::TestCondition, StartValue, StartValue));
    CHECK(run.Stops());
}

} // namespace state_tree_linked_asset_selection_tests_file

} // namespace rocks::test
