#include "StateTreeCompileMessages.h"
#include "StateTreeLinkedAssetTestSupport.h"
#include "StateTreeNodeTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Conditions/StateTreeObjectEqualsCondition.generated.h>
#include <StateTree/Conditions/StateTreeObjectEqualsCondition.h>
#include <StateTree/Conditions/StateTreeObjectIsChildOfClassCondition.generated.h>
#include <StateTree/Conditions/StateTreeObjectIsChildOfClassCondition.h>
#include <StateTree/Conditions/StateTreeObjectIsValidCondition.generated.h>
#include <StateTree/Conditions/StateTreeObjectIsValidCondition.h>
#include <StateTree/Execution/StateTreeObjectState.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTreeTestFixtures/TestDerivedContextObject.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextObject.h>

// 객체 condition의 시험이다(Docs/Design/StateTree 11.11절, SR5b).
namespace rocks::test {

namespace state_tree_node_object_tests_file {

namespace {

using namespace state_tree_node_test;
using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestDerivedContextObject;
using IsValidNode = StateTreeObjectIsValidCondition;
using EqualsNode = StateTreeObjectEqualsCondition;
using IsChildNode = StateTreeObjectIsChildOfClassCondition;
using IsChildData = StateTreeObjectIsChildOfClassConditionInstanceData;

constexpr const char* NoAccessError =
    "State Tree ({Asset}) needs object access to test objects ({Code})";
constexpr const char* DeniedError = "State Tree object access failed ({Code})";
constexpr const char* UnknownClassError =
    "State Tree ({Asset}) node ({Node}) class ({Id}) is not a registered class";
constexpr const char* UpdatingError =
    "SetObjectAccess can't be called while the tree is updating ({Tree})";
constexpr Guid UnknownClass{0x535235626F000000ull, 1};

// 조건으로 물을 객체들이다.
struct Objects {
    explicit Objects(ExecScene& exec) noexcept
        : access(exec.scene.registry, exec.scene.access),
          reclaimed(Make<TestContextObject>(exec, "Reclaimed")) {
        ObjectRegistry& registry = exec.scene.registry;
        const bool collected = registry.Discard(exec.scene.access, reclaimed).IsOk() &&
                               registry.Collect(exec.scene.access).IsOk();
        // 회수된 자리를 새 객체가 다시 쓸 수 있다.
        first = Make<TestContextObject>(exec, "First");
        second = Make<TestContextObject>(exec, "Second");
        derived = Make<TestDerivedContextObject>(exec, "Derived");
        destroyed = Make<TestContextObject>(exec, "Destroyed");
        const auto old = registry.InspectLifecycle(exec.scene.access, reclaimed);
        ready = collected && !old && old.Error() == ErrorCode::StaleHandle && !first.IsNull() &&
                !second.IsNull() && !derived.IsNull() && !destroyed.IsNull() &&
                registry.Discard(exec.scene.access, destroyed).IsOk();
    }

    template <class T>
    static ObjectHandle Make(ExecScene& exec, StringView name) noexcept {
        return asset_test::Make<T>(exec.scene.registry, GeneratedType<T>::Id(), exec.tree, name);
    }

    StateTreeObjectAccess access;
    ObjectHandle first;
    ObjectHandle second;
    ObjectHandle derived;
    // 버렸지만 아직 회수하지 않은 객체다.
    ObjectHandle destroyed;
    // 회수한 객체의 handle이다.
    ObjectHandle reclaimed;
    bool ready = false;
};

// 어떤 객체도 유효하지 않다고 답한다(World가 파괴를 기다리는 Actor를 빼는 자리).
class RejectAll final : public StateTreeObjectAccess {
public:
    using StateTreeObjectAccess::StateTreeObjectAccess;

    StateTreeObjectState Inspect(ObjectHandle) const noexcept override {
        return StateTreeObjectState::Missing;
    }
};

template <class T>
struct ObjectTree : ConditionTree<T> {
    explicit ObjectTree(bool invert = false) noexcept
        : ConditionTree<T>([&](T& node) noexcept { node.invert = invert; }), values(*this) {
        this->objects = &values.access;
        this->ready = this->ready && values.ready;
    }

    T& Condition() noexcept {
        return *this->template Get<T>(this->node);
    }

    Objects values;
};

using Pick = ObjectHandle Objects::*;

ObjectHandle Of(const Objects& objects, Pick pick) noexcept {
    return pick != nullptr ? objects.*pick : ObjectHandle{};
}

bool ValidIs(Pick object, bool expected) noexcept {
    for (const bool invert : {false, true}) {
        ObjectTree<IsValidNode> tree(invert);
        tree.Condition().instance.object = WeakObjectRef<Object>(Of(tree.values, object));
        if (!tree.Feed() || tree.Ask() != AnswerOf(expected != invert)) {
            return false;
        }
    }

    return true;
}

bool EqualIs(Pick left, Pick right, bool expected) noexcept {
    for (const bool invert : {false, true}) {
        ObjectTree<EqualsNode> tree(invert);
        tree.Condition().instance.left = WeakObjectRef<Object>(Of(tree.values, left));
        tree.Condition().instance.right = WeakObjectRef<Object>(Of(tree.values, right));
        if (!tree.Feed() || tree.Ask() != AnswerOf(expected != invert)) {
            return false;
        }
    }

    return true;
}

bool ChildIs(Pick object, const Guid& classType, bool expected) noexcept {
    for (const bool invert : {false, true}) {
        ObjectTree<IsChildNode> tree(invert);
        tree.Condition().instance.object = WeakObjectRef<Object>(Of(tree.values, object));
        tree.Condition().instance.classType = classType;
        if (!tree.Feed() || tree.Ask() != AnswerOf(expected != invert)) {
            return false;
        }
    }

    return true;
}

// 다른 문맥의 접근을 준 tree의 답이 expected이고 거부를 errors번 알리는지다.
template <class T, class Fn>
bool DeniedIs(Answer expected, uint32 errors, Fn&& configure) noexcept {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ObjectTree<T> tree;
    if (!tree.ready) {
        return false;
    }

    configure(tree);
    ObjectAccessContext other = tree.scene.access;
    ++other.context.low;
    const StateTreeObjectAccess denied(tree.scene.registry, other);
    tree.objects = &denied;
    return tree.Feed() && tree.Ask() == expected &&
           logs.Count(LogLevel::Error, DeniedError) == errors;
}

template <class T>
void CheckNeedsAccess() noexcept {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ObjectTree<T> tree;
    tree.objects = nullptr;
    REQUIRE(tree.Feed());
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->NeedsObjectAccess() && !templ->NeedsTagDictionary());
    CHECK(tree.Ask() == Answer::Error);
    CHECK(logs.Count(LogLevel::Error, NoAccessError) == 1);
}

} // namespace

TEST(StateTreeNodeCondition_ObjectIsValid) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    CHECK(ValidIs(&Objects::first, true));
    CHECK(ValidIs(&Objects::derived, true));
    CHECK(ValidIs(&Objects::destroyed, false));
    CHECK(ValidIs(&Objects::reclaimed, false));
    CHECK(ValidIs(nullptr, false));
    // 사라진 객체는 오류가 아니다.
    CHECK(logs.Count(LogLevel::Error, DeniedError) == 0);
}

// 같은 객체이거나 둘 다 없으면 같다. 사라진 객체는 없는 것이다.
TEST(StateTreeNodeCondition_ObjectEquals) {
    CHECK(EqualIs(&Objects::first, &Objects::first, true));
    CHECK(EqualIs(&Objects::first, &Objects::second, false));
    CHECK(EqualIs(&Objects::first, nullptr, false));
    CHECK(EqualIs(nullptr, &Objects::first, false));
    CHECK(EqualIs(&Objects::first, &Objects::destroyed, false));
    CHECK(EqualIs(nullptr, nullptr, true));
    CHECK(EqualIs(&Objects::destroyed, nullptr, true));
    CHECK(EqualIs(&Objects::destroyed, &Objects::destroyed, true));
    CHECK(EqualIs(&Objects::destroyed, &Objects::reclaimed, true));
}

TEST(StateTreeNodeCondition_ObjectIsChildOfClass) {
    const Guid base = GeneratedType<TestContextObject>::Id();
    const Guid derived = GeneratedType<TestDerivedContextObject>::Id();
    CHECK(ChildIs(&Objects::first, base, true));
    CHECK(ChildIs(&Objects::derived, base, true));
    CHECK(ChildIs(&Objects::derived, derived, true));
    CHECK(ChildIs(&Objects::first, derived, false));
    CHECK(ChildIs(&Objects::first, GeneratedType<StateTree>::Id(), false));
    CHECK(ChildIs(&Objects::first, Guid{}, false));
    CHECK(ChildIs(&Objects::destroyed, base, false));
    CHECK(ChildIs(nullptr, base, false));
}

// 클래스 참조 매개변수를 classType에 잇는다.
TEST(StateTreeNodeCondition_ObjectClassFromReference) {
    const TypeId base = GeneratedType<TestContextObject>::Id();
    for (const TypeId wanted : {base, GeneratedType<TestDerivedContextObject>::Id()}) {
        ObjectTree<IsChildNode> tree;
        REQUIRE(tree.ready);
        Allocator& allocator = tree.scene.env.allocator;
        const BagMember members[] = {{"Value", PropertyBagPropertyType::Class, base},
                                     {"Object", PropertyBagPropertyType::Object, base}};
        PropertyBag bag;
        REQUIRE(MakeBag(tree.scene.registry.Types(), allocator, members, bag));
        FieldValue classValue(allocator);
        classValue.kind = ValueKind::ClassReference;
        classValue.guid = wanted;
        FieldValue objectValue(allocator);
        objectValue.kind = ValueKind::WeakObjectReference;
        objectValue.reference = tree.values.first;
        REQUIRE(bag.SetValue("Value", classValue) && bag.SetValue("Object", objectValue));
        const Guid node = tree.Condition().id;
        REQUIRE(FeedBag<IsChildData>(tree, node, "classType", Move(bag)) &&
                state_tree_parameter_test::Link(
                    tree, tree.template Get<StateTree>(tree.tree)->parametersId,
                    state_tree_binding_test::Segment(state_tree_parameter_test::BagField(1)), node,
                    FieldSegment<IsChildData>(tree, "object")));
        CHECK(tree.Ask() == AnswerOf(wanted == base));
    }
}

TEST(StateTreeNodeCondition_ObjectUnknownClass) {
    for (const Guid& type : {UnknownClass, GeneratedType<StateTreeAnyEnum>::Id()}) {
        state_tree_test::TreeLogs logs(LogLevel::Error);
        LogInstallScope installed(logs.logs);
        ObjectTree<IsChildNode> tree;
        REQUIRE(tree.ready);
        tree.Condition().instance.classType = type;
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Count(LogLevel::Error, UnknownClassError) == 1);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::CantCreateTemplate) == 1);
    }
}

TEST(StateTreeNodeCondition_ObjectNeedsAccess) {
    CheckNeedsAccess<IsValidNode>();
    CheckNeedsAccess<EqualsNode>();
    CheckNeedsAccess<IsChildNode>();
}

// 접근이 거부되면 알리고 거짓이다. 다른 두 객체가 같다고도 하지 않는다.
TEST(StateTreeNodeCondition_ObjectAccessDenied) {
    CHECK(DeniedIs<IsValidNode>(Answer::False, 1, [](ObjectTree<IsValidNode>& tree) noexcept {
        tree.Condition().instance.object = WeakObjectRef<Object>(tree.values.first);
    }));
    CHECK(DeniedIs<IsChildNode>(Answer::False, 1, [](ObjectTree<IsChildNode>& tree) noexcept {
        tree.Condition().instance.object = WeakObjectRef<Object>(tree.values.first);
        tree.Condition().instance.classType = GeneratedType<TestContextObject>::Id();
    }));
    CHECK(DeniedIs<EqualsNode>(Answer::False, 1, [](ObjectTree<EqualsNode>& tree) noexcept {
        tree.Condition().instance.left = WeakObjectRef<Object>(tree.values.first);
        tree.Condition().instance.right = WeakObjectRef<Object>(tree.values.second);
    }));
    // 빈 참조와도 견줄 수 없다. 같은 handle은 물을 것이 없다.
    CHECK(DeniedIs<EqualsNode>(Answer::False, 1, [](ObjectTree<EqualsNode>& tree) noexcept {
        tree.Condition().instance.right = WeakObjectRef<Object>(tree.values.first);
    }));
    CHECK(DeniedIs<EqualsNode>(Answer::True, 0, [](ObjectTree<EqualsNode>& tree) noexcept {
        tree.Condition().instance.left = WeakObjectRef<Object>(tree.values.first);
        tree.Condition().instance.right = WeakObjectRef<Object>(tree.values.first);
    }));
}

// 접근을 바꾼 쪽의 판정을 세 노드가 모두 따른다.
TEST(StateTreeNodeCondition_ObjectAccessOverride) {
    ObjectTree<IsValidNode> valid;
    ObjectTree<IsChildNode> child;
    ObjectTree<EqualsNode> equals;
    REQUIRE(valid.ready && child.ready && equals.ready);
    const RejectAll validAccess(valid.scene.registry, valid.scene.access);
    valid.objects = &validAccess;
    valid.Condition().instance.object = WeakObjectRef<Object>(valid.values.first);
    CHECK(valid.Feed() && valid.Ask() == Answer::False);
    const RejectAll childAccess(child.scene.registry, child.scene.access);
    child.objects = &childAccess;
    child.Condition().instance.object = WeakObjectRef<Object>(child.values.first);
    child.Condition().instance.classType = GeneratedType<TestContextObject>::Id();
    CHECK(child.Feed() && child.Ask() == Answer::False);
    const RejectAll equalsAccess(equals.scene.registry, equals.scene.access);
    equals.objects = &equalsAccess;
    equals.Condition().instance.left = WeakObjectRef<Object>(equals.values.first);
    equals.Condition().instance.right = WeakObjectRef<Object>(equals.values.second);
    CHECK(equals.Feed() && equals.Ask() == Answer::True);
}

// 부모 문맥에서 만든 문맥과 약한 문맥이 이어받는다. 갱신 중에는 바꾸지 못한다.
TEST(StateTreeNodeCondition_ObjectAccessInherited) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    ObjectTree<IsValidNode> tree;
    REQUIRE(tree.ready);
    tree.Condition().instance.object = WeakObjectRef<Object>(tree.values.first);
    REQUIRE(tree.Feed());
    const StateTreeObjectAccess* const access = &tree.values.access;
    StateTreeWeakExecutionContext weak;
    CallbackOf onEnter([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                           TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
            context.SetObjectAccess(nullptr);
            CHECK(context.ObjectAccess() == access);
        }
    });
    const ObjectHandle task = tree.Task(tree.a, "AT2");
    REQUIRE(!task.IsNull());
    tree.Get<ProbeTask>(task)->callback = &onEnter;
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    ExecRun run(templ, tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.context.SetObjectAccess(access);
    REQUIRE(run.context.Start() == StateTreeRunStatus::Running && run.ActiveIs("Root.A"));
    CHECK(logs.Count(LogLevel::Error, UpdatingError) == 1);
    CHECK(weak.Run([&](StateTreeExecutionContext& context) noexcept {
        CHECK(context.ObjectAccess() == access);
    }));

    ExecRun other(templ, tree.scene.env.allocator);
    REQUIRE(other.ready);
    StateTreeExecutionContext child(run.context, other.data);
    CHECK(child.ObjectAccess() == access);
    CHECK(child.Start() == StateTreeRunStatus::Running);
    // 없는 문맥으로는 이어서 돌리지도 못한다.
    StateTreeExecutionContext bare(run.data);
    CHECK(bare.Tick(0.0f) == StateTreeRunStatus::Failed);
    CHECK(logs.Count(LogLevel::Error, NoAccessError) == 1);
    // 나가기 콜백을 부르는 멈추기와 다시 시작하기, 약한 문맥의 Run도 그렇다.
    CHECK(bare.Stop() == StateTreeRunStatus::Failed);
    CHECK(bare.Start() == StateTreeRunStatus::Failed);
    CHECK(!bare.MakeWeakExecutionContext().Run([](StateTreeExecutionContext&) noexcept {}));
    CHECK(logs.Count(LogLevel::Error, NoAccessError) == 4);
    CHECK(run.context.RunStatus() == StateTreeRunStatus::Running && run.ActiveIs("Root.A"));
    CHECK(run.context.Stop() == StateTreeRunStatus::Stopped);
}

// 부른 에셋만 객체 접근이 필요해도 없으면 고르지 않는다. 도는 동안 접근 없는 문맥은 이어서 돌리지도
// 멈추지도 못한다.
TEST(StateTreeNodeCondition_ObjectLinkedNeedsAccess) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    state_tree_linked_asset_test::AssetTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle node = tree.scene.Node<IsValidNode>(tree.asset, "N");
    REQUIRE(!node.IsNull() && tree.scene.AddEnterCondition(tree.x, node));
    tree.Get<IsValidNode>(node)->invert = true;
    tree.Use(tree.asset);
    REQUIRE(FeedNodeInput(tree, *tree.Get<IsValidNode>(node)));
    tree.Use(tree.host);
    const state_tree_linked_asset_test::AssetTemplates templates(tree);
    REQUIRE(templates.ready && !templates.host->NeedsObjectAccess() &&
            templates.asset->NeedsObjectAccess());
    state_tree_linked_asset_test::AssetRun run(templates, tree, tree.scene.env.allocator);
    REQUIRE(run.ready);
    CHECK(run.Starts() && run.ActiveIs("Root.B"));
    CHECK(logs.Count(LogLevel::Error, NoAccessError) == 1);

    const StateTreeObjectAccess access(tree.scene.registry, tree.scene.access);
    StateTreeExecutionContext full(run.context, run.data);
    full.SetObjectAccess(&access);
    REQUIRE(full.Start() == StateTreeRunStatus::Running && run.ActiveIs("Root.Call.Fight.X"));
    CHECK(run.context.Tick(0.0f) == StateTreeRunStatus::Failed);
    CHECK(run.context.Stop() == StateTreeRunStatus::Failed);
    CHECK(logs.Count(LogLevel::Error, NoAccessError) == 3);
    CHECK(run.ActiveIs("Root.Call.Fight.X"));
    CHECK(full.Stop() == StateTreeRunStatus::Stopped);
}

} // namespace state_tree_node_object_tests_file

} // namespace rocks::test
