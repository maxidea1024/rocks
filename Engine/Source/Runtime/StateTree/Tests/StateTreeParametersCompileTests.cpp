#include "StateTreeCompileMessages.h"
#include "StateTreeParameterTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/StateTreeCompactState.h>
#include <StateTree/StateTreePropertyCopy.h>
#include <StateTree/StateTreeTemplate.h>

// 매개변수 컴파일 시험이다(Docs/Design/StateTree 8.3·8.4·8.8절, SR2c2): id 규칙, 접근 규칙 표의
// 줄마다 양성·음성, 대상 오류, 출력 binding, template 값과 결정적 결과.
namespace rocks::test {

namespace state_tree_parameters_compile_tests_file {

namespace {

using namespace state_tree_parameter_test;
using namespace state_tree_test;
using state_tree_binding_test::BatchCopies;
using state_tree_binding_test::NodeOf;
using state_tree_binding_test::SameHandle;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeEvaluator;
using state_tree_fixture::ProbeTask;
using Source = StateTreeDataSourceType;

constexpr int32 GlobalValue = 5;
constexpr int32 StateValue = 2;
constexpr Guid UnknownId{0x5352326333000000ull, 1};

// 접근 규칙 시험의 트리다. 모든 상태와 트리가 매개변수를 갖는다:
//   전역 매개변수, evaluator E, 전역 task GT
//   Root(task RT) ─ A(enter condition AC, task AT, 전환 condition TC) ─ A1(task A1T)
//                 └ B(task BT)
struct ParameterTree {
    ParameterTree() noexcept : exec(1) {
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle a = exec.Child(root, "A");
        const ObjectHandle a1 = exec.Child(a, "A1");
        const ObjectHandle b = exec.Child(root, "B");
        stateA = a;
        globals = AddGlobals(exec, GlobalValue);
        rootParameters = AddParameters(exec, root, StateValue);
        aParameters = AddParameters(exec, a, StateValue);
        a1Parameters = AddParameters(exec, a1, StateValue);
        bParameters = AddParameters(exec, b, StateValue);
        evaluator = IdOf<ProbeEvaluator>(exec, exec.Evaluator("E"));
        globalTask = IdOf<ProbeTask>(exec, exec.Task(ObjectHandle{}, "GT"));
        rootTask = IdOf<ProbeTask>(exec, exec.Task(root, "RT"));
        enterCondition = IdOf<ProbeCondition>(exec, exec.EnterCondition(a, "AC", true));
        aTask = IdOf<ProbeTask>(exec, exec.Task(a, "AT"));
        a1Task = IdOf<ProbeTask>(exec, exec.Task(a1, "A1T"));
        bTask = IdOf<ProbeTask>(exec, exec.Task(b, "BT"));
        const ObjectHandle transition = exec.Goto(a, StateTreeTransitionTrigger::OnTick, b);
        transitionCondition =
            IdOf<ProbeCondition>(exec, exec.TransitionCondition(transition, "TC", true));
    }

    bool Ready() const noexcept {
        for (const Guid& id :
             {globals, rootParameters, aParameters, a1Parameters, bParameters, evaluator,
              globalTask, rootTask, enterCondition, aTask, a1Task, bTask, transitionCondition}) {
            if (id == Guid{}) {
                return false;
            }
        }

        return true;
    }

    bool IsParameters(Guid id) const noexcept {
        return id == globals || id == rootParameters || id == aParameters || id == a1Parameters ||
               id == bParameters;
    }

    // source의 value 멤버 → target의 value 멤버 binding 하나만 두고 빌드한다.
    bool Builds(Guid source, Guid target) noexcept {
        exec.Get<StateTree>(exec.tree)->bindings.Clear();
        return Link(exec, source, IsParameters(source) ? BagValue() : ProbeField(exec, "value"),
                    target, IsParameters(target) ? BagValue() : ProbeField(exec, "value")) &&
               exec.scene.Build(exec.tree).IsOk();
    }

    ExecScene exec;
    ObjectHandle stateA;
    Guid globals;
    Guid rootParameters;
    Guid aParameters;
    Guid a1Parameters;
    Guid bParameters;
    Guid evaluator;
    Guid globalTask;
    Guid rootTask;
    Guid enterCondition;
    Guid aTask;
    Guid a1Task;
    Guid bTask;
    Guid transitionCondition;
};

Span<const StateTreePropertyCopy> ParameterCopies(const StateTreeTemplate& templ,
                                                  StringView state) noexcept {
    return BatchCopies(templ,
                       templ.States()[StateNamed(templ, state).index].parameterBindingsBatch);
}

} // namespace

// id: 빈 묶음은 id가 없어도 된다. 묶음이 있으면 id가 있어야 하고, 매개변수끼리도 노드·상태와도
// 겹치지 않는다. 묶음이 비어도 id가 있으면 겹침을 본다.
TEST(StateTreeParameters_CompileIds) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    {
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        REQUIRE(!exec.Task(exec.Root("Root"), "T").IsNull());
        const SharedPtr<const StateTreeTemplate> templ = exec.Build();
        REQUIRE(templ.Get() != nullptr);
        CHECK(templ->DefaultParameters().IsEmpty());
    }

    {
        ParameterTree tree;
        REQUIRE(tree.Ready());
        StateTree* asset = tree.exec.Get<StateTree>(tree.exec.tree);
        StateTreeState* state = tree.exec.Get<StateTreeState>(tree.stateA);
        REQUIRE(tree.exec.scene.Build(tree.exec.tree));

        asset->parametersId = Guid{};
        state->parametersId = Guid{};
        CHECK(!tree.exec.scene.Build(tree.exec.tree));
        CHECK(logs.Count(LogLevel::Error, EmptyIdTemplate) == 2);
        CHECK(logs.CountContaining(LogLevel::Error, "parameters (global) has an empty id") == 1);

        // 전역 id = 상태 매개변수 id.
        asset->parametersId = tree.globals;
        state->parametersId = tree.globals;
        CHECK(!tree.exec.scene.Build(tree.exec.tree));
        CHECK(logs.Count(LogLevel::Error, IdTwiceTemplate) == 1);

        // 노드 id, 상태 id와 겹침.
        state->parametersId = tree.aTask;
        CHECK(!tree.exec.scene.Build(tree.exec.tree));
        CHECK(logs.Count(LogLevel::Error, IdTwiceTemplate) == 2);
        state->parametersId = state->id;
        CHECK(!tree.exec.scene.Build(tree.exec.tree));
        CHECK(logs.Count(LogLevel::Error, IdTwiceTemplate) == 3);
        state->parameters = PropertyBag{};
        CHECK(!tree.exec.scene.Build(tree.exec.tree));
        CHECK(logs.Count(LogLevel::Error, IdTwiceTemplate) == 4);

        state->parametersId = Guid{};
        CHECK(tree.exec.scene.Build(tree.exec.tree));
    }
}

// 8.4절 접근 규칙의 줄마다 받는 것과 거부하는 것이다.
TEST(StateTreeParameters_CompileVisibility) {
    ParameterTree tree;
    REQUIRE(tree.Ready());
    struct Case {
        Guid source;
        Guid target;
        bool visible;
    };

    const Case cases[] = {// 전역 매개변수 → 모든 노드와 상태 매개변수.
                          {tree.globals, tree.evaluator, true},
                          {tree.globals, tree.globalTask, true},
                          {tree.globals, tree.enterCondition, true},
                          {tree.globals, tree.a1Task, true},
                          {tree.globals, tree.transitionCondition, true},
                          {tree.globals, tree.rootParameters, true},
                          {tree.globals, tree.a1Parameters, true},
                          // 상태 매개변수 → 그 상태와 자손의 노드.
                          {tree.aParameters, tree.enterCondition, true},
                          {tree.aParameters, tree.aTask, true},
                          {tree.aParameters, tree.transitionCondition, true},
                          {tree.aParameters, tree.a1Task, true},
                          {tree.aParameters, tree.rootTask, false},
                          {tree.aParameters, tree.bTask, false},
                          {tree.aParameters, tree.evaluator, false},
                          {tree.aParameters, tree.globalTask, false},
                          // 상태 매개변수가 대상: 전역 노드, 조상의 매개변수와 task.
                          {tree.evaluator, tree.aParameters, true},
                          {tree.globalTask, tree.aParameters, true},
                          {tree.rootParameters, tree.aParameters, true},
                          {tree.rootParameters, tree.a1Parameters, true},
                          {tree.rootTask, tree.aParameters, true},
                          {tree.aTask, tree.a1Parameters, true},
                          // 자기 자신, 자기 상태의 task, 형제·자손의 것, condition.
                          {tree.aParameters, tree.aParameters, false},
                          {tree.aTask, tree.aParameters, false},
                          {tree.bParameters, tree.aParameters, false},
                          {tree.bTask, tree.aParameters, false},
                          {tree.a1Parameters, tree.aParameters, false},
                          {tree.a1Task, tree.aParameters, false},
                          {tree.enterCondition, tree.a1Parameters, false}};
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& item = cases[index];
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        const bool built = tree.Builds(item.source, item.target);
        const uint32 rejected = logs.Count(LogLevel::Error, SourceNotUpdatedTemplate);
        if (built != item.visible || rejected != (item.visible ? 0u : 1u)) {
            char message[64];
            FixedStringBuilder text{Span<char>(message, sizeof(message) - 1)};
            text.AppendFormat("visibility case {}", index);
            message[text.View().ByteCount()] = 0;
            RecordFailure(message, __FILE__, __LINE__);
        }

        // 대상이 매개변수면 주인을 상태로 부른다.
        if (item.target == tree.aParameters && !item.visible) {
            CHECK(logs.CountContaining(LogLevel::Error, "state (A) parameters: property Value") ==
                  1);
            CHECK(logs.CountContaining(LogLevel::Error, "not updated before the parameters") == 1);
        }
    }
}

// 대상 오류: 전역 매개변수, 빈 묶음, 모르는 id, 없는 멤버, 묶음 통째, 두 번 묶기, 맞지 않는 형식.
// 빈 묶음은 소스도 될 수 없다.
TEST(StateTreeParameters_CompileErrors) {
    ParameterTree tree;
    REQUIRE(tree.Ready());
    ExecScene& exec = tree.exec;
    StateTree* asset = exec.Get<StateTree>(exec.tree);
    StateTreeState* state = exec.Get<StateTreeState>(tree.stateA);
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(!tree.Builds(tree.evaluator, tree.globals));
    CHECK(logs.Count(LogLevel::Error, BindingTargetGlobalTemplate) == 1);
    CHECK(!tree.Builds(tree.globals, UnknownId));
    CHECK(logs.Count(LogLevel::Error, BindingTargetNotFoundTemplate) == 1);

    asset->bindings.Clear();
    REQUIRE(Link(exec, tree.globals, BagValue(), tree.aParameters,
                 state_tree_binding_test::Segment(BagField(7))));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, PathFailedTemplate) == 1);

    asset->bindings.Clear();
    REQUIRE(state_tree_binding_test::Bind(exec.scene, exec.tree, tree.globals, {}, tree.aParameters,
                                          {}));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, BoundDirectlyTemplate) == 1);

    asset->bindings.Clear();
    REQUIRE(FeedParameters(exec, tree.globals, tree.aParameters));
    REQUIRE(FeedParameters(exec, tree.rootParameters, tree.aParameters));
    CHECK(!exec.scene.Build(exec.tree));
    CHECK(logs.Count(LogLevel::Error, BoundTwiceTemplate) == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "state (A) parameters: property Value") == 1);

    // int32 → Name은 옮길 수 없다.
    const BagMember named[] = {{"Value", PropertyBagPropertyType::Name}};
    PropertyBag names;
    REQUIRE(MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, named, names));
    state->parameters = Move(names);
    CHECK(!tree.Builds(tree.globals, tree.aParameters));
    CHECK(logs.Count(LogLevel::Error, IncompatibleTemplate) == 1);

    state->parameters = PropertyBag{};
    CHECK(!tree.Builds(tree.globals, tree.aParameters));
    CHECK(logs.Count(LogLevel::Error, BindingTargetNoDataTemplate) == 1);
    CHECK(!tree.Builds(tree.aParameters, tree.aTask));
    CHECK(logs.Count(LogLevel::Error, SourceNoDataTemplate) == 1);
}

// template: 기본값 사본, 마커, 매개변수 묶음(노드 묶음 뒤 상태 번호 순)과 자리 종류, 노드 출력 →
// 매개변수. 같은 에셋을 두 번 빌드하면 복사 순서와 자리가 같다.
TEST(StateTreeParameters_CompileTemplate) {
    ParameterTree tree;
    REQUIRE(tree.Ready());
    ExecScene& exec = tree.exec;
    exec.Get<StateTreeState>(tree.stateA)->copyParameterBindingsOnTick = true;
    // 상태 순서와 거꾸로 더한다.
    REQUIRE(FeedParameters(exec, tree.aParameters, tree.a1Parameters));
    REQUIRE(FeedParameters(exec, tree.globals, tree.aParameters));
    REQUIRE(FeedNode(exec, tree.aParameters, tree.aTask));
    REQUIRE(Link(exec, tree.aParameters, BagValue(), tree.aTask, ProbeField(exec, "result")));
    const SharedPtr<const StateTreeTemplate> first = exec.Build();
    const SharedPtr<const StateTreeTemplate> second = exec.Build();
    REQUIRE(first.Get() != nullptr && second.Get() != nullptr);
    const StateTreeTemplate& templ = *first;
    CHECK(ValueOf(templ.DefaultParameters()) == GlobalValue);
    CHECK(templ.DefaultParameters().Layout() ==
          exec.Get<StateTree>(exec.tree)->parameters.Layout());
    const StateTreeCompactState& a = templ.States()[StateNamed(templ, "A").index];
    const StateTreeCompactState& a1 = templ.States()[StateNamed(templ, "A1").index];
    const StateTreeCompactState& b = templ.States()[StateNamed(templ, "B").index];
    CHECK(a.copyParameterBindingsOnTick && !a1.copyParameterBindingsOnTick);
    CHECK(!b.parameterBindingsBatch.IsValid());

    const Span<const StateTreePropertyCopy> intoA = ParameterCopies(templ, "A");
    const Span<const StateTreePropertyCopy> intoA1 = ParameterCopies(templ, "A1");
    REQUIRE(intoA.Size() == 1 && intoA1.Size() == 1);
    CHECK(intoA[0].sourceHandle.source == Source::GlobalParameterData);
    CHECK(intoA[0].kind == StateTreeCopyKind::Plain && !intoA[0].output);
    CHECK(intoA[0].source.slotAccess != nullptr && intoA[0].target.slotAccess != nullptr);
    CHECK(intoA1[0].sourceHandle.source == Source::StateParameterData);
    CHECK(SameHandle(intoA1[0].sourceHandle, a.parameterDataHandle));

    const StateTreeRuntimeNode& task = NodeOf(templ, tree.aTask);
    const Span<const StateTreePropertyCopy> outputs =
        BatchCopies(templ, task.OutputBindingsBatch());
    REQUIRE(task.BindingsBatch().IsValid() && outputs.Size() == 1);
    CHECK(outputs[0].output && SameHandle(outputs[0].sourceHandle, a.parameterDataHandle));
    CHECK(task.BindingsBatch().value < a.parameterBindingsBatch.value);
    CHECK(a.parameterBindingsBatch.value < a1.parameterBindingsBatch.value);

    REQUIRE(second->Copies().Size() == templ.Copies().Size());
    REQUIRE(second->CopyBatches().Size() == templ.CopyBatches().Size());
    for (usize index = 0; index < templ.Copies().Size(); ++index) {
        const StateTreePropertyCopy& left = templ.Copies()[index];
        const StateTreePropertyCopy& right = second->Copies()[index];
        CHECK(SameHandle(left.sourceHandle, right.sourceHandle));
        CHECK(left.sourceType == right.sourceType && left.kind == right.kind);
        CHECK(left.source.stepsBegin == right.source.stepsBegin);
        CHECK(left.target.stepsBegin == right.target.stepsBegin);
    }
}

} // namespace state_tree_parameters_compile_tests_file

} // namespace rocks::test
