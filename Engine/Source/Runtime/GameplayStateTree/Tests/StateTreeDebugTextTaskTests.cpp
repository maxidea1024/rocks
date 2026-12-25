#include "StateTreeTaskTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <GameplayStateTree/Tasks/StateTreeDebugTextTask.generated.h>
#include <GameplayStateTree/Tasks/StateTreeDebugTextTask.h>
#include <GameplayStateTree/Tasks/StateTreeDebugTextTaskInstanceData.generated.h>
#include <Platform/PlatformMath.h>
#include <World/Debug/DebugDraw.h>
#include <World/Debug/DebugTextSubsystem.h>

// 디버그 글자 task의 시험이다(Docs/Design/StateTree 12.12절). Release에서는 DrawDebugString이
// 아무것도 하지 않으므로 시험도 없다.
#if ROCKS_DEBUG_DRAWING

namespace rocks::test {

namespace state_tree_debug_text_task_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using TextData = StateTreeDebugTextTaskInstanceData;
using state_tree_parameter_test::ValueName;

constexpr char EnabledName[] = "Enabled";
const Vec3d Place(100.0, -200.0, 0.0);
const Vec3d Above(0.0, 0.0, 100.0);

constexpr const char* GoneWarning =
    "State Tree ({Asset}) node ({Node}) shows no text; its reference actor is gone";
constexpr const char* HiddenWarning =
    "State Tree ({Asset}) node ({Node}) shows no text; it needs a finite offset and a font scale "
    "above 0";

// 글자 task가 든 tree다. 전역 매개변수는 writer.next로 바꾼다.
struct TextTree : TaskTree<StateTreeDebugTextTask> {
    TextTree() noexcept : TaskTree(GeneratedType<StateTreeComponentSchema>::Id()) {
        auto* const probe = Get<ProbeTask>(Task(root, "Writer"));
        ready = ready && probe != nullptr;
        if (probe != nullptr) {
            probe->callback = &writer;
        }
    }

    bool SetText(StringView text) noexcept {
        return task->text.TryAssign(text).IsOk();
    }

    // referenceActor를 tree를 돌리는 Actor(문맥 data)에 잇는다.
    bool FollowOwner() noexcept {
        const StateTreeBindingSegment input = FieldSegment<TextData>(*this, "referenceActor");
        return state_tree_binding_test::Bind(scene, tree, Schema().ContextDataDescs()[0].id, {},
                                             task->id,
                                             Span<const StateTreeBindingSegment>(&input, 1));
    }

    // referenceActor를 전역 매개변수에 잇는다. 시작할 때 actor로 바꾼다.
    bool Follow(ObjectHandle actor) noexcept {
        PropertyBag empty;
        if (!MakeActorBag(*this, {}, empty) || !MakeActorBag(*this, actor, next)) {
            return false;
        }

        writer.next = &next;
        return FeedBag<TextData>(*this, task->id, "referenceActor", Move(empty));
    }

    bool MakeValues(StringView text, bool enabled, PropertyBag& out) noexcept {
        const BagMember members[] = {{"Value", PropertyBagPropertyType::String},
                                     {EnabledName, PropertyBagPropertyType::Bool}};
        return MakeBag(scene.registry.Types(), scene.env.allocator, members, out) &&
               out.SetString(ValueName, text) && out.SetBool(EnabledName, enabled);
    }

    // bindableText와 enabled를 전역 매개변수 둘에 잇는다.
    bool FeedValues(StringView text, bool enabled) noexcept {
        PropertyBag bag;
        return MakeValues(text, enabled, bag) &&
               FeedBag<TextData>(*this, task->id, "bindableText", Move(bag)) &&
               state_tree_parameter_test::Link(
                   *this, Get<StateTree>(tree)->parametersId,
                   state_tree_binding_test::Segment(state_tree_parameter_test::BagField(1)),
                   task->id, FieldSegment<TextData>(*this, "enabled"));
    }

    // 다음 Tick에 전역 매개변수를 바꾼다.
    bool ChangeValues(StringView text, bool enabled) noexcept {
        next = PropertyBag();
        writer.next = &next;
        return MakeValues(text, enabled, next);
    }

    ParameterWriter writer;
    PropertyBag next;
};

// Place에 있는 Actor가 tree를 돌리는 장면이다. tree가 이것보다 오래 산다.
struct TextScene {
    bool Open() noexcept {
        game.game.worldSubsystems = Span<const WorldSubsystemType>(&texts, 1);
        if (!game.Start()) {
            return false;
        }

        owner = game.SpawnAt(Place);
        return !owner.IsNull();
    }

    // tree를 붙이고 시작한다.
    bool Run(TextTree& tree) noexcept {
        if (owner.IsNull() && !Open()) {
            return false;
        }

        brain = AttachTree<StateTreeComponent>(game.Current(), owner, tree.Build());
        Frames(1);
        return !brain.IsNull() && StateIs(game.Current(), brain, "Act");
    }

    void Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            CHECK(game.engine->RunFrame());
        }
    }

    void Stop() noexcept {
        CHECK(game.Current().With<StateTreeComponent>(
            brain, [](StateTreeComponent& component) noexcept { component.StopLogic("test"); }));
    }

    // Act에 다시 들어간다.
    bool Reenter() noexcept {
        const bool sent = SendReenter(game.Current(), game.allocator, brain);
        Frames(1);
        return sent && StateIs(game.Current(), brain, "Act");
    }

    Span<const DebugTextEntry> Texts() noexcept {
        return game.Current().GetSubsystem<DebugTextSubsystem>()->Texts();
    }

    // 떠 있는 글자가 text 하나인지다.
    bool Shows(StringView text) noexcept {
        const Span<const DebugTextEntry> texts = Texts();
        return texts.Size() == 1 && texts[0].text.View() == text;
    }

    const WorldSubsystemType texts = DebugTextSubsystem::Type();
    GameWorld game;
    ObjectHandle owner;
    ObjectHandle brain;
};

} // namespace

// 상태에 있는 동안 글자 둘이 남고, 나가면 그 Actor의 글자만 지운다.
TEST(StateTreeDebugTextTask_ShowsWhileTheStateIsActive) {
    TextTree tree;
    REQUIRE(tree.ready && tree.SetText("Attack") && tree.FollowOwner());
    REQUIRE(tree.task->instance.bindableText.TryAssign("Slash"));
    tree.task->offset = Above;
    tree.task->textColor = Color::Red();
    tree.task->fontScale = 2.0f;
    TextScene scene;
    REQUIRE(scene.Open());
    // 다른 묶음의 글자다.
    DrawDebugString(scene.game.Current(), Place, "Other");
    REQUIRE(scene.Run(tree));
    scene.Frames(3);
    const Span<const DebugTextEntry> texts = scene.Texts();
    REQUIRE(texts.Size() == 3);
    CHECK(texts[0].text.View() == "Other" && texts[1].text.View() == "Attack");
    CHECK(texts[2].text.View() == "Slash");
    for (usize index = 1; index < texts.Size(); ++index) {
        const DebugTextEntry& entry = texts[index];
        CHECK(entry.location == Place + Above && entry.baseActor == scene.owner);
        CHECK(entry.color == Color::Red() && entry.fontScale == 2.0f && entry.drawShadow);
        CHECK(entry.duration == DebugTextPersistent);
    }

    // 같은 Actor에 다른 곳에서 띄운 글자도 나갈 때 지워진다(UE).
    DebugTextOptions options;
    options.baseActor = scene.owner;
    DrawDebugString(scene.game.Current(), Above, "Health", options);
    scene.Stop();
    CHECK(scene.Shows("Other"));
}

// 기준 Actor가 없으면 offset이 월드 자리다. 빈 글은 띄우지 않는다.
TEST(StateTreeDebugTextTask_NeedsNoActor) {
    for (const bool bindable : {false, true}) {
        TextTree tree;
        REQUIRE(tree.ready);
        REQUIRE(bindable ? tree.task->instance.bindableText.TryAssign("Only").IsOk()
                         : tree.SetText("Only"));
        tree.task->offset = Above;
        TextScene scene;
        REQUIRE(scene.Run(tree) && scene.Shows("Only"));
        CHECK(scene.Texts()[0].location == Above && scene.Texts()[0].baseActor.IsNull());
        CHECK(scene.Texts()[0].color == Color::White());
        scene.Stop();
        CHECK(scene.Texts().IsEmpty());
    }

    // DrawDebugString에 빈 글을 주면 그 묶음이 지워진다. 빈 칸은 부르지 않아야 한다.
    TextTree empty;
    REQUIRE(empty.ready);
    TextScene scene;
    REQUIRE(scene.Open());
    DrawDebugString(scene.game.Current(), Place, "Other");
    REQUIRE(scene.Run(empty));
    CHECK(scene.Shows("Other"));
}

// 들어갈 때의 값을 나갈 때까지 쓴다.
TEST(StateTreeDebugTextTask_KeepsTheValuesItEnteredWith) {
    TextTree tree;
    REQUIRE(tree.ready && tree.FeedValues("First", true) && tree.ReenterOnEvent());
    TextScene scene;
    REQUIRE(scene.Run(tree) && scene.Shows("First"));

    REQUIRE(tree.ChangeValues("Second", false));
    scene.Frames(2);
    CHECK(tree.writer.next == nullptr && scene.Shows("First"));
    // 꺼진 채 다시 들어간다. 앞의 글자는 켜져 있던 값으로 지운다.
    REQUIRE(scene.Reenter());
    CHECK(scene.Texts().IsEmpty());

    REQUIRE(tree.ChangeValues("Third", true));
    scene.Frames(2);
    CHECK(tree.writer.next == nullptr && scene.Texts().IsEmpty());
    REQUIRE(scene.Reenter());
    CHECK(scene.Shows("Third"));

    // 떠 있는 동안 꺼져도 나갈 때 지운다.
    REQUIRE(tree.ChangeValues("Third", false));
    scene.Frames(2);
    CHECK(scene.Shows("Third"));
    scene.Stop();
    CHECK(scene.Texts().IsEmpty());
}

// 꺼진 task는 같은 묶음에 다른 곳에서 띄운 글자를 건드리지 않는다.
TEST(StateTreeDebugTextTask_DisabledLeavesOtherTextAlone) {
    TextTree tree;
    REQUIRE(tree.ready && tree.SetText("Attack") && tree.FollowOwner());
    tree.task->instance.enabled = false;
    TextScene scene;
    REQUIRE(scene.Open());
    DebugTextOptions options;
    options.baseActor = scene.owner;
    DrawDebugString(scene.game.Current(), Above, "Health", options);
    REQUIRE(scene.Run(tree) && scene.Shows("Health"));
    scene.Stop();
    CHECK(scene.Shows("Health"));
}

// 없어진 Actor의 글자를 월드 원점 둘레에 띄우지 않는다.
TEST(StateTreeDebugTextTask_ReferenceActorIsGone) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    TextTree tree;
    REQUIRE(tree.ready && tree.SetText("Attack"));
    TextScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle target = scene.game.SpawnAt(Vec3d());
    REQUIRE(!target.IsNull() && tree.Follow(target));
    REQUIRE(scene.game.Current().DestroyActor(target) && scene.Run(tree));
    CHECK(scene.Texts().IsEmpty() && logs.Count(LogLevel::Warning, GoneWarning) == 1);
    scene.Stop();
}

// 띄운 뒤 Actor가 사라지면 글자도 빠지고, 그 뒤에 나가도 다른 글자는 남는다.
TEST(StateTreeDebugTextTask_ReferenceActorLeaves) {
    TextTree tree;
    REQUIRE(tree.ready && tree.SetText("Attack"));
    TextScene scene;
    REQUIRE(scene.Open());
    DrawDebugString(scene.game.Current(), Place, "Other");
    const ObjectHandle target = scene.game.SpawnAt(Vec3d());
    REQUIRE(!target.IsNull() && tree.Follow(target) && scene.Run(tree));
    CHECK(scene.Texts().Size() == 2);
    REQUIRE(scene.game.Current().DestroyActor(target));
    scene.Frames(2);
    CHECK(scene.Shows("Other") && StateIs(scene.game.Current(), scene.brain, "Act"));
    scene.Stop();
    CHECK(scene.Shows("Other"));
}

// 상태의 완료에 들지 않는다. 모든 task를 기다리는 상태도 다른 task가 끝나면 끝난다.
TEST(StateTreeDebugTextTask_DoesNotHoldTheState) {
    TextTree tree;
    REQUIRE(tree.ready && tree.SetText("Attack") && !tree.task->consideredForCompletion);
    tree.Get<StateTreeState>(tree.act)->tasksCompletion = StateTreeTaskCompletionType::All;
    auto* const work = tree.Get<ProbeTask>(tree.Task(tree.act, "Work"));
    REQUIRE(work != nullptr);
    work->tickResult = StateTreeRunStatus::Succeeded;
    work->ticksBeforeResult = 3;
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(!static_cast<const StateTreeRuntimeTask&>(
               state_tree_binding_test::NodeOf(*templ, tree.task->id))
               .ShouldCallTick());

    TextScene scene;
    REQUIRE(scene.Run(tree) && scene.Shows("Attack"));
    scene.Frames(5);
    CHECK(StateIs(scene.game.Current(), scene.brain, "Done") && scene.Texts().IsEmpty());
}

// 보일 수 없는 값은 컴파일이 알리고, tree는 그대로 돈다.
TEST(StateTreeDebugTextTask_WarnsAboutHiddenText) {
    const float infinite = platform::PlatformMath::Infinity<float>();
    struct Case {
        float scale = 1.0f;
        double height = 0.0;
        uint32 warnings = 0;
    };

    for (const Case& entry : {Case{1.0f, 0.0, 0}, Case{0.0f, 0.0, 1}, Case{-1.0f, 0.0, 1},
                              Case{infinite, 0.0, 1}, Case{1.0f, infinite, 1}}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        TextTree tree;
        REQUIRE(tree.ready && tree.SetText("Attack"));
        tree.task->fontScale = entry.scale;
        tree.task->offset = Vec3d(0.0, 0.0, entry.height);
        TextScene scene;
        REQUIRE(scene.Run(tree));
        CHECK(logs.Count(LogLevel::Warning, HiddenWarning) == entry.warnings);
        CHECK(scene.Texts().Size() == 1 - entry.warnings);
        scene.Stop();
    }
}

} // namespace state_tree_debug_text_task_tests_file

} // namespace rocks::test

#endif
