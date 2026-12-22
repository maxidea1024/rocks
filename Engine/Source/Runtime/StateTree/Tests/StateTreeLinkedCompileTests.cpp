#include "StateTreeCompileMessages.h"
#include "StateTreeLinkedTestSupport.h"

#include <Base/InitializerList.h>

// Subtree·Linked 상태 컴파일 시험이다(Docs/Design/StateTree 10.9절, SR4c1): 번호와 frame, 연결
// 풀기와 오류, 자식 있는 연결 상태, 볼 수 있는 소스, Subtree로 가는 전환, 깊이와 frame 상한, 스키마
// 제한.
namespace rocks::test {

namespace state_tree_linked_compile_tests_file {

namespace {

using state_tree_exec_test::ExecScene;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

constexpr uint16 NoState = StateTreeStateHandle::Invalid().index;

// 상태의 이름·부모·자식 범위·깊이가 맞는지다.
bool Placed(const StateTreeTemplate& templ, uint16 index, StringView name, uint16 parent,
            uint16 childrenEnd, uint32 depth) noexcept {
    const StateTreeCompactState& state = templ.States()[index];
    return templ.StateName(StateTreeStateHandle{index}) == name && state.parent.index == parent &&
           state.childrenBegin == index + 1 && state.childrenEnd == childrenEnd &&
           state.depth == depth;
}

ErrorCode BuildError(ExecScene& exec) noexcept {
    auto built = exec.scene.Build(exec.tree);
    return built ? ErrorCode::None : built.Error();
}

} // namespace

// Subtree는 보통 상태 뒤에 stack 순서로 번호를 받고 저마다 frame을 연다. 놓인 자리(일반 상태 아래,
// Subtree 아래, 맨 위)는 상관없다.
TEST(StateTreeLinkedCompile_Order) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    REQUIRE(!exec.Child(root, "A").IsNull());
    const ObjectHandle s1 = exec.Subtree(root, "S1");
    const ObjectHandle b = exec.Child(root, "B");
    REQUIRE(!exec.Linked(root, "L", s1).IsNull());
    REQUIRE(!exec.Child(s1, "S1A").IsNull());
    REQUIRE(!exec.Subtree(s1, "S2").IsNull());
    REQUIRE(!exec.Subtree(b, "S3").IsNull());
    REQUIRE(!exec.Subtree(ObjectHandle{}, "T").IsNull());
    const SharedPtr<const StateTreeTemplate> built = exec.Build();
    REQUIRE(built.Get() != nullptr);
    const StateTreeTemplate& templ = *built;
    REQUIRE(templ.States().Size() == 9);
    CHECK(Placed(templ, 0, "Root", NoState, 4, 0));
    CHECK(Placed(templ, 1, "A", 0, 2, 1));
    CHECK(Placed(templ, 2, "B", 0, 3, 1));
    CHECK(Placed(templ, 3, "L", 0, 4, 1));
    CHECK(Placed(templ, 4, "S3", NoState, 5, 0));
    CHECK(Placed(templ, 5, "S1", NoState, 7, 0));
    CHECK(Placed(templ, 6, "S1A", 5, 7, 1));
    CHECK(Placed(templ, 7, "S2", NoState, 8, 0));
    CHECK(Placed(templ, 8, "T", NoState, 9, 0));
    CHECK(templ.States()[3].type == StateTreeStateType::Linked);
    CHECK(templ.States()[3].linkedState.index == 5);
    CHECK(!templ.States()[5].linkedState.IsValid());
    REQUIRE(templ.Frames().Size() == 5);
    const uint16 roots[] = {0, 4, 5, 7, 8};
    for (usize frame = 0; frame < templ.Frames().Size(); ++frame) {
        CHECK(templ.Frames()[frame].rootState.index == roots[frame]);
    }

    CHECK(templ.MaxActiveFrames() == 5);
    CHECK(logs.CountContaining(LogLevel::Warning, "") == 0);
}

// 맨 위가 Subtree뿐이어도 된다. 부르는 상태가 없으면 활성 frame은 하나다.
TEST(StateTreeLinkedCompile_OnlySubtree) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle subtree = exec.Subtree(ObjectHandle{}, "S");
    REQUIRE(!exec.Child(subtree, "X").IsNull());
    const SharedPtr<const StateTreeTemplate> built = exec.Build();
    REQUIRE(built.Get() != nullptr);
    CHECK(Placed(*built, 0, "S", NoState, 2, 0));
    CHECK(Placed(*built, 1, "X", 0, 2, 1));
    CHECK(built->MaxActiveFrames() == 1);
}

// 연결 상태의 자식은 Warning 뒤 빠지고 그 아래의 Subtree는 남는다. 선택 방식은 TryEnterState로
// 고정이라 에셋 값과 스키마 제한을 보지 않는다.
TEST(StateTreeLinkedCompile_Children) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle subtree = exec.Subtree(ObjectHandle{}, "S");
    const ObjectHandle linked = exec.Linked(root, "L", subtree);
    const ObjectHandle ignored = exec.Child(linked, "Ignored");
    const ObjectHandle inner = exec.Subtree(ignored, "Inner");
    REQUIRE(!inner.IsNull());
    constexpr uint8 UnknownBehavior = 0xFF;
    exec.Get<StateTreeState>(linked)->selectionBehavior =
        static_cast<StateTreeStateSelectionBehavior>(UnknownBehavior);
    state_tree_fixture::TestSchema* schema = exec.scene.Schema(exec.tree);
    schema->rejectSelection = true;
    schema->rejectedSelection = StateTreeStateSelectionBehavior::TryEnterState;
    const SharedPtr<const StateTreeTemplate> built = exec.Build();
    REQUIRE(built.Get() != nullptr);
    REQUIRE(built->States().Size() == 4);
    CHECK(Placed(*built, 1, "L", 0, 2, 1));
    CHECK(built->States()[1].selectionBehavior == StateTreeStateSelectionBehavior::TryEnterState);
    CHECK(Placed(*built, 2, "Inner", NoState, 3, 0));
    CHECK(Placed(*built, 3, "S", NoState, 4, 0));
    CHECK(built->States()[1].linkedState.index == 3);
    CHECK(!built->FindState(exec.Get<StateTreeState>(ignored)->id).IsValid());
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::LinkedChildrenTemplate) == 1);
}

// 연결 대상은 이 트리의 Subtree여야 하고 자기가 든 Subtree는 아니어야 한다.
TEST(StateTreeLinkedCompile_LinkErrors) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle plain = exec.Child(root, "Plain");
    const ObjectHandle outer = exec.Subtree(ObjectHandle{}, "Outer");
    const ObjectHandle middle = exec.Child(outer, "Middle");
    const ObjectHandle inner = exec.Subtree(middle, "Inner");
    const ObjectHandle fromRoot = exec.Linked(root, "FromRoot", outer);
    const ObjectHandle fromMiddle = exec.Linked(middle, "FromMiddle", inner);
    const ObjectHandle fromInner = exec.Linked(inner, "FromInner", inner);
    REQUIRE(!fromRoot.IsNull() && !fromMiddle.IsNull() && !fromInner.IsNull());
    // 자기가 바로 든 Subtree다.
    CHECK(BuildError(exec) == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::LinkLoopTemplate) == 1);
    // 편집 조상 Subtree다.
    const Guid outerId = exec.Get<StateTreeState>(outer)->id;
    exec.Get<StateTreeState>(fromInner)->linkedSubtree = outerId;
    CHECK(BuildError(exec) == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::LinkLoopTemplate) == 2);

    // 빈 id, 없는 id, 일반 상태다. 셋을 한 번에 알린다.
    exec.Get<StateTreeState>(fromInner)->linkedSubtree = Guid{};
    exec.Get<StateTreeState>(fromMiddle)->linkedSubtree = exec.scene.NextId();
    exec.Get<StateTreeState>(fromRoot)->linkedSubtree = exec.Get<StateTreeState>(plain)->id;
    CHECK(BuildError(exec) == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::LinkUnresolvedTemplate) == 2);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::LinkNotSubtreeTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::LinkLoopTemplate) == 2);

    // Subtree를 부르는 자리에 Subtree를 둘 수는 있다(FromMiddle → Inner).
    exec.Get<StateTreeState>(fromRoot)->linkedSubtree = outerId;
    exec.Get<StateTreeState>(fromMiddle)->linkedSubtree = exec.Get<StateTreeState>(inner)->id;
    exec.Get<StateTreeState>(fromInner)->type = StateTreeStateType::State;
    CHECK(BuildError(exec) == ErrorCode::None);

    // 자기 자신과 일반 편집 조상도 순환으로 알린다(Subtree인지보다 먼저 본다 — UE).
    exec.Get<StateTreeState>(fromRoot)->linkedSubtree = exec.Get<StateTreeState>(fromRoot)->id;
    exec.Get<StateTreeState>(fromMiddle)->linkedSubtree = exec.Get<StateTreeState>(middle)->id;
    CHECK(BuildError(exec) == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::LinkLoopTemplate) == 4);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::LinkNotSubtreeTemplate) == 1);
}

// 쓰지 않는 자식(연결 상태 아래) 안의 Subtree도 편집 조상을 부르면 순환이다.
TEST(StateTreeLinkedCompile_LoopBelowIgnored) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle outer = exec.Subtree(ObjectHandle{}, "Outer");
    const ObjectHandle other = exec.Subtree(ObjectHandle{}, "Other");
    const ObjectHandle linked = exec.Linked(outer, "L", other);
    const ObjectHandle ignored = exec.Child(exec.Child(linked, "Ignored"), "Deeper");
    const ObjectHandle inner = exec.Subtree(ignored, "Inner");
    const ObjectHandle back = exec.Linked(inner, "Back", outer);
    REQUIRE(!root.IsNull() && !back.IsNull());
    CHECK(BuildError(exec) == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::LinkLoopTemplate) == 1);
    exec.Get<StateTreeState>(back)->linkedSubtree = exec.Get<StateTreeState>(other)->id;
    CHECK(BuildError(exec) == ErrorCode::None);
}

// Subtree로 바로 가는 전환은 Warning만 낸다. NextState도 Subtree 형제를 건너뛰지 않는다(UE).
TEST(StateTreeLinkedCompile_Transitions) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle subtree = exec.Subtree(root, "S");
    const ObjectHandle inside = exec.Child(subtree, "X");
    REQUIRE(!exec.Child(root, "B").IsNull());
    REQUIRE(!exec.Goto(a, Trigger::OnTick, subtree).IsNull());
    REQUIRE(!exec.Link(a, Trigger::OnTick, Type::NextState).IsNull());
    // Subtree 안의 상태로 가는 전환은 알리지 않는다.
    REQUIRE(!exec.Goto(a, Trigger::OnTick, inside).IsNull());
    const SharedPtr<const StateTreeTemplate> built = exec.Build();
    REQUIRE(built.Get() != nullptr);
    REQUIRE(built->Transitions().Size() == 3);
    CHECK(built->StateName(built->Transitions()[0].state) == "S");
    CHECK(built->StateName(built->Transitions()[1].state) == "S");
    CHECK(built->StateName(built->Transitions()[2].state) == "X");
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::SubtreeTargetTemplate) == 2);
}

// Subtree 안의 노드는 그 Subtree까지만 본다. 편집 부모의 task도, 부르는 상태의 task도 보지 않는다.
TEST(StateTreeLinkedCompile_Visibility) {
    using namespace state_tree_linked_test;
    enum class From {
        OwnSubtree,
        EditorParent,
        Caller
    };

    for (const From from : {From::OwnSubtree, From::EditorParent, From::Caller}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle subtree = exec.Subtree(root, "S");
        const ObjectHandle rootTask = exec.Task(root, "RT");
        const ObjectHandle callerTask = exec.Task(exec.Linked(root, "L", subtree), "LT");
        const ObjectHandle subtreeTask = exec.Task(subtree, "ST");
        const ObjectHandle target = exec.Task(exec.Child(subtree, "X"), "XT");
        const ObjectHandle source = from == From::OwnSubtree     ? subtreeTask
                                    : from == From::EditorParent ? rootTask
                                                                 : callerTask;
        const StateTreeBindingSegment value[] = {ProbeField(exec, "value")};
        REQUIRE(!source.IsNull() && !target.IsNull() &&
                BindPath(exec, IdOf<ProbeTask>(exec, source), Segments(value),
                         IdOf<ProbeTask>(exec, target), Segments(value)));
        const bool visible = from == From::OwnSubtree;
        CHECK(BuildError(exec) == (visible ? ErrorCode::None : ErrorCode::InvalidArgument));
        CHECK(logs.Count(LogLevel::Error, state_tree_test::SourceNotUpdatedTemplate) ==
              (visible ? 0u : 1u));
    }
}

// 깊이는 frame 뿌리에서 센다. 활성 frame 상한은 StateTreeMaxActiveFrames에서 멈춘다.
TEST(StateTreeLinkedCompile_Limits) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    ObjectHandle deepest = root;
    for (uint32 depth = 1; depth < StateTreeMaxActiveStates; ++depth) {
        deepest = exec.Child(deepest, "D");
    }

    const ObjectHandle subtree = exec.Subtree(deepest, "S");
    ObjectHandle inner = subtree;
    for (uint32 depth = 1; depth < StateTreeMaxActiveStates; ++depth) {
        inner = exec.Child(inner, "E");
    }

    REQUIRE(!inner.IsNull());
    REQUIRE(!exec.Linked(root, "L", subtree).IsNull());
    {
        const SharedPtr<const StateTreeTemplate> built = exec.Build();
        REQUIRE(built.Get() != nullptr);
        CHECK(built->States()[built->States().Size() - 1].depth == StateTreeMaxActiveStates - 1);
        CHECK(built->MaxActiveFrames() == 2);
    }

    for (uint32 count = 0; count < StateTreeMaxActiveFrames; ++count) {
        REQUIRE(!exec.Subtree(ObjectHandle{}, "More").IsNull());
    }

    const SharedPtr<const StateTreeTemplate> many = exec.Build();
    REQUIRE(many.Get() != nullptr);
    CHECK(many->MaxActiveFrames() == StateTreeMaxActiveFrames);
}

// 스키마가 두 상태 종류를 막을 수 있다.
TEST(StateTreeLinkedCompile_SchemaRestrictsType) {
    for (const StateTreeStateType type :
         {StateTreeStateType::Linked, StateTreeStateType::Subtree}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        ExecScene exec(1);
        REQUIRE(exec.scene.registered);
        const ObjectHandle root = exec.Root("Root");
        REQUIRE(!exec.Linked(root, "L", exec.Subtree(ObjectHandle{}, "S")).IsNull());
        state_tree_fixture::TestSchema* schema = exec.scene.Schema(exec.tree);
        schema->rejectStateType = true;
        schema->rejectedStateType = type;
        CHECK(BuildError(exec) == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::StateTypeRestrictedTemplate) == 1);
    }
}

} // namespace state_tree_linked_compile_tests_file

} // namespace rocks::test
