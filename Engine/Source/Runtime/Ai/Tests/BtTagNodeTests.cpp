#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Ai/BehaviorTree/BtDecorator.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCheckGameplayTagsOnActor.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCheckGameplayTagsOnActor.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorSetTagCooldown.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorSetTagCooldown.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTagCooldown.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTagCooldown.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMakeNoise.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMakeNoise.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetTagCooldown.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetTagCooldown.h>
#include <Ai/Blackboard/BlackboardTypes.generated.h>
#include <AiTestFixtures/AiTestFixtures.module.generated.h>
#include <AiTestFixtures/TestTagOwnerActor.generated.h>
#include <AiTestFixtures/TestTagOwnerActor.h>
#include <AiTestFixtures/TestTagOwnerComponent.generated.h>
#include <AiTestFixtures/TestTagOwnerComponent.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>
#include <World/ActorNoise.h>

#include <string.h>

// AI4c1 시험이다(Docs/Design/AiRuntime 8.23절): 태그 cooldown 표, TagCooldown·SetTagCooldown
// decorator와 task, CheckGameplayTagsOnActor, Actor 소음 보고와 MakeNoise task.
ROCKS_DEFINE_TAG(AiTagTestStatusTag, "AiTagTest.Status");
ROCKS_DEFINE_TAG(AiTagTestStunnedTag, "AiTagTest.Status.Stunned");
ROCKS_DEFINE_TAG(AiTagTestOtherTag, "AiTagTest.Other");

namespace rocks::test::ai_bt_run {

namespace ai_bt_tag_node_tests_file {

// 시험 cooldown 태그다(사전 없이 쓰는 안정 id — 설명 글자를 고정한다).
constexpr Guid CooldownTagId{0x0123456789abcdefull, 0xfedcba9876543210ull};
constexpr StringView CooldownTagText = "01234567-89ab-cdef-fedc-ba9876543210";
// 사전에 없는 태그다.
constexpr Guid UnknownTagId{0x1111222233334444ull, 0x5555666677778888ull};
// 시험 시간(초)이다.
constexpr float TagLockSeconds = 0.5f;
constexpr float TagShortSeconds = 0.2f;
constexpr float TagLongSeconds = 2.0f;
// 시간 비교 허용 오차(초)다.
constexpr double TagTimeTolerance = 1e-6;
// 시간을 재는 frame 상한이다.
constexpr int TagFrameLimit = 120;
// 설명 비교 실패 글자 크기다.
constexpr usize TagDescriptionBytes = 256;
// 시험 소음 값이다.
constexpr float NoiseLoudness = 0.5f;
constexpr float NoiseRange = 100.0f;
// Guid 표기 버퍼 크기다(36자 + 끝 자리).
constexpr usize GuidTextBytes = 64;

constexpr const char* TagCooldownWarnTemplate =
    "Behavior tree ({Asset}) node ({Node}) could not set the tag cooldown ({Error})";
constexpr const char* TagTaskWarnTemplate =
    "Behavior tree ({Asset}) task ({Node}) could not set the tag cooldown ({Error})";
constexpr const char* UnknownTagTemplate =
    "Behavior tree ({Asset}) decorator ({Node}) tag ({Tag}) is not in the tag dictionary";
constexpr const char* TooManyTagsTemplate =
    "Behavior tree ({Asset}) decorator ({Node}) checks {Count} tags; the limit is {Max}";
constexpr const char* NoInstigatorTemplate = "Noise from actor #{Slot} ignored: no instigator";
constexpr const char* TagAbortFixTemplate =
    "Behavior tree ({Asset}) decorator ({Node}) doesn't allow flow abort mode ({Mode}); using "
    "({Fixed})";

tags::Tag CooldownTag() noexcept {
    tags::Tag tag;
    tag.id = CooldownTagId;
    return tag;
}

// name 노드를 만들고 configure로 값을 정한다.
template <class T, class Configure>
ObjectHandle TagNode(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView name,
                     Configure&& configure) noexcept {
    const ObjectHandle node = scene.Node<T>(tree, name);
    if (T* data = scene.Get<T>(node); data != nullptr) {
        configure(*data);
    }

    return node;
}

ObjectHandle TagDecoratedTask(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView task,
                              ObjectHandle decorator) noexcept {
    const ObjectHandle node = MakeTask(scene, tree, task);
    return scene.AddDecorator<BtTaskNode>(node, decorator) ? node : ObjectHandle{};
}

// 실행 노드 name의 정적 설명이 expected인지 본다(다르면 실제 글자를 실패로 남긴다).
void ExpectTagDescription(const BehaviorTreeTemplateSet& set, StringView name, StringView expected,
                          int line) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    const BtRuntimeNode* node = FindRuntimeNode(*set.Template(0), name);
    if (node != nullptr && node->StaticDescription(text) && text.View() == expected) {
        return;
    }

    char message[TagDescriptionBytes]{};
    const StringView view = text.View();
    const usize bytes =
        view.ByteCount() < TagDescriptionBytes - 1 ? view.ByteCount() : TagDescriptionBytes - 1;
    memcpy(message, view.Data(), bytes);
    RecordFailure(node != nullptr ? message : "node not found", __FILE__, line);
}

BtFlowAbortMode TagAbortMode(const BehaviorTreeTemplateSet& set, StringView name) noexcept {
    const BtRuntimeNode* node = FindRuntimeNode(*set.Template(0), name);
    return node != nullptr && node->Kind() == BtRuntimeNodeKind::Decorator
               ? static_cast<const BtRuntimeDecorator*>(node)->FlowAbortMode()
               : BtFlowAbortMode::None;
}

uint32 TagExecutions(const ai_bt_test::TreeEnv& scene, StringView name) noexcept {
    return scene.events.CountOf(name, ai_fixture::TestEventKind::Execute);
}

template <class Predicate>
int TagFramesUntil(BtWorld& world, Predicate&& done) noexcept {
    for (int frame = 0; frame <= TagFrameLimit; ++frame) {
        if (done()) {
            return frame;
        }

        world.Frames(1);
    }

    return -1;
}

void ExpectTagRange(int value, int low, int high, int line) noexcept {
    if (value < low || value > high) {
        RecordFailure("value outside the expected range", __FILE__, line);
    }
}

double TagEndTime(BtWorld& world, ObjectHandle brain) noexcept {
    auto end = world.On(brain, [](BehaviorTreeComponent& value) noexcept {
        return value.TagCooldownEndTime(CooldownTag());
    });
    return end ? end.Value() : -1.0;
}

double GameNow(BtWorld& world) noexcept {
    return world.Current().Clock().GameTimeSeconds();
}

Result<void> RegisterTagFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::AiTestFixtures::RegisterModuleTypes(modules);
}

// 소음 처리기가 받은 값이다.
struct NoiseLog {
    ActorNoise last;
    uint32 count = 0;
};

void RecordNoise(void* context, const ActorNoise& noise) noexcept {
    NoiseLog& log = *static_cast<NoiseLog*>(context);
    log.last = noise;
    ++log.count;
}

// 8.19절: 태그 cooldown 표는 정확한 태그로 끝 시각을 두고(설정·더하기·덮어쓰기), 빈 태그는
// 무시하고, 비유한 시간은 거부하고, 트리를 멈추고 다시 시작해도 남는다.
TEST(BehaviorTreeComponent_TagCooldowns) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "A")));
    auto built = scene.Build(tree);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    const ObjectHandle brain = world.SpawnBrain();
    world.Frames(3);
    CHECK(TagEndTime(world, brain) == 0.0);
    auto add = [&](const tags::Tag& tag, float seconds, bool addToExisting) noexcept {
        auto added = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
            return value.AddCooldownTagDuration(tag, seconds, addToExisting);
        });
        return added ? ErrorCode::None : added.Error();
    };

    const double now = GameNow(world);
    CHECK(add(CooldownTag(), TagLongSeconds, false) == ErrorCode::None);
    CHECK(math::Abs(TagEndTime(world, brain) - (now + TagLongSeconds)) < TagTimeTolerance);
    CHECK(add(CooldownTag(), TagShortSeconds, true) == ErrorCode::None);
    CHECK(math::Abs(TagEndTime(world, brain) - (now + TagLongSeconds + TagShortSeconds)) <
          TagTimeTolerance);
    CHECK(add(CooldownTag(), TagShortSeconds, false) == ErrorCode::None);
    CHECK(math::Abs(TagEndTime(world, brain) - (now + TagShortSeconds)) < TagTimeTolerance);
    CHECK(add(tags::Tag{}, TagLongSeconds, false) == ErrorCode::None);
    CHECK(add(CooldownTag(), platform::PlatformMath::QuietNaN<float>(), false) ==
          ErrorCode::InvalidArgument);
    auto count = world.On(
        brain, [](BehaviorTreeComponent& value) noexcept { return value.TagCooldownCount(); });
    CHECK(count && count.Value() == 1);

    const double kept = TagEndTime(world, brain);
    REQUIRE(world.StartTree(brain, built.Value()));
    world.Frames(2);
    world.StopTree(brain);
    REQUIRE(world.StartTree(brain, built.Value()));
    world.Frames(2);
    CHECK(TagEndTime(world, brain) == kept);
}

// 8.19절: TagCooldown은 가지가 끝난 뒤 시간 동안 막고, 중단 모드가 있으면 풀릴 때 다시 평가하며,
// activatesCooldown이 거짓이면 막지 않는다. Self는 허용하지 않아 고친다.
TEST(BtDecoratorTagCooldown) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // 트리마다 Root(selector) [A(TagCooldown K), B]
    auto build = [&](uint64 id, float seconds, BtFlowAbortMode mode, bool activates) noexcept {
        const ObjectHandle tree = scene.Tree(id);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        CHECK(scene.SetRoot(tree, root));
        const ObjectHandle cooldown = TagNode<BtDecoratorTagCooldown>(
            scene, tree, "K", [&](BtDecoratorTagCooldown& data) noexcept {
                data.cooldownTag = CooldownTag();
                data.cooldownDuration.defaultValue = seconds;
                data.activatesCooldown.defaultValue = activates;
                data.flowAbortMode = mode;
            });
        CHECK(scene.AddChild(root, TagDecoratedTask(scene, tree, "A", cooldown)));
        CHECK(scene.AddChild(root, MakeTask(scene, tree, "B")));
        return scene.Build(tree);
    };
    auto locked = build(1, TagLockSeconds, BtFlowAbortMode::None, true);
    auto restarting = build(2, TagShortSeconds, BtFlowAbortMode::LowerPriority, true);
    auto passive = build(3, TagLockSeconds, BtFlowAbortMode::None, false);
    auto fixed = build(4, TagLockSeconds, BtFlowAbortMode::Self, true);
    REQUIRE(locked);
    REQUIRE(restarting);
    REQUIRE(passive);
    REQUIRE(fixed);
    SystemAllocator allocator;
    String expected(allocator);
    REQUIRE(expected.TryAppend("BtDecoratorTagCooldown "));
    REQUIRE(expected.TryAppend(CooldownTagText));
    REQUIRE(expected.TryAppend(": lock for 0.50 s after execution and return Failed"));
    ExpectTagDescription(*locked.Value(), "K", expected.View(), __LINE__);
    CHECK(TagAbortMode(*fixed.Value(), "K") == BtFlowAbortMode::None);
    CHECK(logs.Count(LogLevel::Warning, TagAbortFixTemplate) == 1);

    BtWorld world;
    REQUIRE(world.Start());
    // A는 곧 끝나고 0.5초 잠긴 동안 B가 돈다. 0.5초(30 frame)가 지나면 A가 다시 돈다.
    const ObjectHandle brain = world.SpawnBrain();
    REQUIRE(world.StartTree(brain, locked.Value()));
    const int frames =
        TagFramesUntil(world, [&]() noexcept { return TagExecutions(scene, "A") == 2; });
    ExpectTagRange(frames, 31, 34, __LINE__);
    CHECK(TagExecutions(scene, "B") > 0);
    world.StopTree(brain);

    // 다른 brain은 표가 따로다. activatesCooldown이 거짓이면 A가 계속 돈다.
    scene.events.Clear();
    const ObjectHandle free = world.SpawnBrain();
    REQUIRE(world.StartTree(free, passive.Value()));
    world.Frames(6);
    CHECK(TagExecutions(scene, "A") >= 2);
    CHECK(TagExecutions(scene, "B") == 0);
    world.StopTree(free);

    // B가 latent로 돌면 Tick이 풀림을 알아 B를 끊고 A를 다시 한다.
    scene.events.Clear();
    scene.control.For("B").result = BtNodeResult::InProgress;
    const ObjectHandle ticked = world.SpawnBrain();
    REQUIRE(world.StartTree(ticked, restarting.Value()));
    CHECK(world.RunUntil([&]() noexcept { return TagExecutions(scene, "A") == 2; }));
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "A! B! Bx A!", __LINE__);
}

// 8.19절: SetTagCooldown decorator는 가지가 끝날 때, task는 실행할 때 cooldown을 정한다. 같은
// brain의 다른 트리 TagCooldown이 같은 태그를 본다. 비유한 key 시간은 Warning 뒤 Failed다.
TEST(BtSetTagCooldown_DecoratorAndTask) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = scene.Board(1);
    REQUIRE(scene.AddKey(board, "Seconds", BlackboardKeyKind::Float));
    Name secondsKey = scene.N("Seconds");

    // 1: Root(sequence) [A(SetTagCooldown 2초)]
    const ObjectHandle decorated = scene.Tree(1);
    const ObjectHandle decoratedRoot = scene.Node<BtSequence>(decorated, "Root");
    REQUIRE(scene.SetRoot(decorated, decoratedRoot));
    const ObjectHandle setter = TagNode<BtDecoratorSetTagCooldown>(
        scene, decorated, "S", [](BtDecoratorSetTagCooldown& data) noexcept {
            data.cooldownTag = CooldownTag();
            data.cooldownDuration.defaultValue = TagLongSeconds;
        });
    REQUIRE(scene.AddChild(decoratedRoot, TagDecoratedTask(scene, decorated, "A", setter)));
    // 2: Root(sequence) [T(task 2초), A]
    const ObjectHandle tasked = scene.Tree(2);
    const ObjectHandle taskedRoot = scene.Node<BtSequence>(tasked, "Root");
    REQUIRE(scene.SetRoot(tasked, taskedRoot));
    REQUIRE(scene.AddChild(
        taskedRoot,
        TagNode<BtTaskSetTagCooldown>(scene, tasked, "T", [](BtTaskSetTagCooldown& data) noexcept {
            data.cooldownTag = CooldownTag();
            data.cooldownDuration.defaultValue = TagLongSeconds;
        })));
    REQUIRE(scene.AddChild(taskedRoot, MakeTask(scene, tasked, "A")));
    // 3: Root(selector) [X(TagCooldown), Y]
    const ObjectHandle blocked = scene.Tree(3);
    const ObjectHandle blockedRoot = scene.Node<BtSelector>(blocked, "Root");
    REQUIRE(scene.SetRoot(blocked, blockedRoot));
    const ObjectHandle gate = TagNode<BtDecoratorTagCooldown>(
        scene, blocked, "K",
        [](BtDecoratorTagCooldown& data) noexcept { data.cooldownTag = CooldownTag(); });
    REQUIRE(scene.AddChild(blockedRoot, TagDecoratedTask(scene, blocked, "X", gate)));
    REQUIRE(scene.AddChild(blockedRoot, MakeTask(scene, blocked, "Y")));
    // 4: Root(selector) [T(task, 시간 key), B] — key가 NaN이면 T가 Failed라 B로 간다.
    const ObjectHandle keyed = scene.Tree(4);
    const ObjectHandle keyedRoot = scene.Node<BtSelector>(keyed, "Root");
    REQUIRE(scene.SetRoot(keyed, keyedRoot));
    REQUIRE(scene.SetBoard(keyed, board));
    REQUIRE(scene.AddChild(
        keyedRoot,
        TagNode<BtTaskSetTagCooldown>(scene, keyed, "T", [&](BtTaskSetTagCooldown& data) noexcept {
            data.cooldownTag = CooldownTag();
            data.cooldownDuration.key = secondsKey;
        })));
    REQUIRE(scene.AddChild(keyedRoot, MakeTask(scene, keyed, "B")));

    auto first = scene.Build(decorated);
    auto second = scene.Build(tasked);
    auto third = scene.Build(blocked);
    auto fourth = scene.Build(keyed);
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(third);
    REQUIRE(fourth);
    SystemAllocator allocator;
    String decoratorText(allocator);
    REQUIRE(decoratorText.TryAppend(CooldownTagText));
    REQUIRE(decoratorText.TryAppend(": set to 2.00 s after execution"));
    ExpectTagDescription(*first.Value(), "S", decoratorText.View(), __LINE__);
    CHECK(TagAbortMode(*first.Value(), "S") == BtFlowAbortMode::None);
    String taskText(allocator);
    REQUIRE(taskText.TryAppend("BtTaskSetTagCooldown "));
    REQUIRE(taskText.TryAppend(CooldownTagText));
    REQUIRE(taskText.TryAppend(": 2.00 s"));
    ExpectTagDescription(*second.Value(), "T", taskText.View(), __LINE__);

    BtWorld world;
    REQUIRE(world.Start());
    // decorator: A가 끝나 가지를 떠날 때 정한다.
    const ObjectHandle decoratorBrain = world.SpawnBrain();
    REQUIRE(world.StartTree(decoratorBrain, first.Value()));
    CHECK(world.RunUntil([&]() noexcept { return TagEndTime(world, decoratorBrain) > 0.0; }));
    CHECK(TagEndTime(world, decoratorBrain) > GameNow(world));
    world.StopTree(decoratorBrain);

    // task: 실행하면 정하고 Succeeded라 A로 간다. 같은 brain의 다른 트리 X는 막혀 Y가 돈다.
    scene.events.Clear();
    const ObjectHandle taskBrain = world.SpawnBrain();
    REQUIRE(world.StartTree(taskBrain, second.Value()));
    CHECK(world.RunUntil([&]() noexcept { return TagExecutions(scene, "A") > 0; }));
    CHECK(TagEndTime(world, taskBrain) > GameNow(world));
    world.StopTree(taskBrain);
    scene.events.Clear();
    REQUIRE(world.StartTree(taskBrain, third.Value()));
    world.Frames(4);
    CHECK(TagExecutions(scene, "X") == 0);
    CHECK(TagExecutions(scene, "Y") > 0);
    world.StopTree(taskBrain);

    // 시간 key가 NaN이면 Warning 뒤 Failed.
    scene.events.Clear();
    const ObjectHandle keyBrain = world.SpawnBrain(true);
    auto owner = world.Current().With<BehaviorTreeComponent>(
        keyBrain, [](BehaviorTreeComponent& value) noexcept { return value.GetOwner(); });
    REQUIRE(owner);
    auto written = world.Current().With<BlackboardComponent>(
        world.Current().FindComponent<BlackboardComponent>(owner.Value()),
        [&](BlackboardComponent& value) noexcept {
            return value.InitializeBlackboard(fourth.Value()->Template(0)->Blackboard()) &&
                   value.SetValueAsFloat(BlackboardKey{0},
                                         platform::PlatformMath::QuietNaN<float>());
        });
    CHECK(written && written.Value());
    REQUIRE(world.StartTree(keyBrain, fourth.Value()));
    CHECK(world.RunUntil([&]() noexcept { return TagExecutions(scene, "B") > 0; }));
    CHECK(logs.Count(LogLevel::Warning, TagTaskWarnTemplate) >= 1);
    CHECK(logs.Count(LogLevel::Warning, TagCooldownWarnTemplate) == 0);
}

// 8.19절: CheckGameplayTagsOnActor는 key 객체나 거기 붙은 컴포넌트의 ITagOwner 태그를 Any·All로
// 본다(부모 태그 일치, 빈 목록, 반전). interface가 없는 객체·빈 key는 거짓, 사전에 없는 태그는
// Warning이다.
TEST(BtDecoratorCheckGameplayTagsOnActor) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    BtWorld world;
    world.config.registerModuleTypes = &RegisterTagFixtureTypes;
    REQUIRE(world.Start());
    const tags::TagDictionary* dictionary = world.Current().Tags();
    REQUIRE(dictionary != nullptr);
    const Guid status = dictionary->IdOf(AiTagTestStatusTag.Id());
    const Guid stunned = dictionary->IdOf(AiTagTestStunnedTag.Id());
    const Guid other = dictionary->IdOf(AiTagTestOtherTag.Id());
    REQUIRE(!(status == Guid{}) && !(stunned == Guid{}) && !(other == Guid{}));

    const ObjectHandle board = scene.Board(1);
    REQUIRE(scene.AddKey(board, "Target", BlackboardKeyKind::Object));
    Name targetKey = scene.N("Target");
    // 판정마다 트리 하나: Root(selector) [A(C), B]
    uint64 nextTree = 1;
    auto build = [&](tags::TagMatchType match, std::initializer_list<Guid> ids,
                     bool inverse) noexcept {
        const ObjectHandle tree = scene.Tree(nextTree++);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        CHECK(scene.SetRoot(tree, root));
        CHECK(scene.SetBoard(tree, board));
        const ObjectHandle check = TagNode<BtDecoratorCheckGameplayTagsOnActor>(
            scene, tree, "C", [&](BtDecoratorCheckGameplayTagsOnActor& data) noexcept {
                data.actorToCheck.selectedKeyName = targetKey;
                data.tagsToMatch = match;
                data.inverseCondition = inverse;
                for (const Guid& id : ids) {
                    tags::Tag tag;
                    tag.id = id;
                    CHECK(data.gameplayTags.tags.TryPushBack(tag));
                }
            });
        CHECK(scene.AddChild(root, TagDecoratedTask(scene, tree, "A", check)));
        CHECK(scene.AddChild(root, MakeTask(scene, tree, "B")));
        return scene.Build(tree);
    };

    SystemAllocator allocator;
    tags::TagIdSet owned(*dictionary, allocator);
    REQUIRE(owned.TryAdd(AiTagTestStunnedTag.Id()));
    auto tagged = world.Current().SpawnActor<ai_fixture::TestTagOwnerActor>();
    auto plain = world.Current().SpawnActor<Actor>();
    REQUIRE(tagged);
    REQUIRE(plain);
    REQUIRE(world.Current().With<ai_fixture::TestTagOwnerActor>(
        tagged.Value(),
        [&](ai_fixture::TestTagOwnerActor& value) noexcept { value.SetOwnedTags(&owned); }));

    // set의 C 조건을 target으로 잰다(시작하지 않은 brain의 blackboard).
    auto evaluate = [&](const SharedPtr<const BehaviorTreeTemplateSet>& set,
                        ObjectHandle target) noexcept {
        const ObjectHandle brain = world.SpawnBrain(true);
        auto actor =
            world.On(brain, [](BehaviorTreeComponent& value) noexcept { return value.GetOwner(); });
        if (!actor) {
            return false;
        }

        const ObjectHandle blackboard =
            world.Current().FindComponent<BlackboardComponent>(actor.Value());
        auto ready = world.Current().With<BlackboardComponent>(
            blackboard, [&](BlackboardComponent& value) noexcept {
                return value.InitializeBlackboard(set->Template(0)->Blackboard()) &&
                       value.SetValueAsObject(BlackboardKey{0}, target);
            });
        CHECK(ready && ready.Value());
        auto checked = world.On(brain, [&](BehaviorTreeComponent& value) noexcept {
            value.CacheBlackboardComponent(blackboard);
            const auto* decorator =
                static_cast<const BtRuntimeDecorator*>(FindRuntimeNode(*set->Template(0), "C"));
            return decorator->WrappedCanExecute(value, nullptr);
        });
        return checked && checked.Value();
    };

    auto anyStatus = build(tags::TagMatchType::Any, {status}, false);
    auto allStatusOther = build(tags::TagMatchType::All, {status, other}, false);
    auto anyOtherStunned = build(tags::TagMatchType::Any, {other, stunned}, false);
    auto allEmpty = build(tags::TagMatchType::All, {}, false);
    auto anyEmpty = build(tags::TagMatchType::Any, {}, false);
    auto notAnyOther = build(tags::TagMatchType::Any, {other}, true);
    auto anyUnknown = build(tags::TagMatchType::Any, {UnknownTagId, stunned}, false);
    auto allUnknown = build(tags::TagMatchType::All, {UnknownTagId, stunned}, false);
    REQUIRE(anyStatus && allStatusOther && anyOtherStunned && allEmpty && anyEmpty && notAnyOther &&
            anyUnknown && allUnknown);

    CHECK(evaluate(anyStatus.Value(), tagged.Value()));
    CHECK(!evaluate(allStatusOther.Value(), tagged.Value()));
    CHECK(evaluate(anyOtherStunned.Value(), tagged.Value()));
    CHECK(evaluate(allEmpty.Value(), tagged.Value()));
    CHECK(!evaluate(anyEmpty.Value(), tagged.Value()));
    CHECK(evaluate(notAnyOther.Value(), tagged.Value()));
    CHECK(!evaluate(anyStatus.Value(), plain.Value()));
    // 태그가 Actor에 붙은 컴포넌트에 있다.
    auto holder = world.Current().SpawnActor<Actor>();
    REQUIRE(holder);
    auto part = world.Current().AddComponent<ai_fixture::TestTagOwnerComponent>(holder.Value());
    REQUIRE(part);
    CHECK(!evaluate(anyStatus.Value(), holder.Value()));
    REQUIRE(world.Current().With<ai_fixture::TestTagOwnerComponent>(
        part.Value(),
        [&](ai_fixture::TestTagOwnerComponent& value) noexcept { value.SetOwnedTags(&owned); }));
    CHECK(evaluate(anyStatus.Value(), holder.Value()));
    CHECK(!evaluate(allStatusOther.Value(), holder.Value()));
    CHECK(!evaluate(anyStatus.Value(), ObjectHandle{}));
    CHECK(logs.Count(LogLevel::Warning, UnknownTagTemplate) == 0);
    CHECK(evaluate(anyUnknown.Value(), tagged.Value()));
    CHECK(!evaluate(allUnknown.Value(), tagged.Value()));
    CHECK(logs.Count(LogLevel::Warning, UnknownTagTemplate) == 2);
    // 같은 노드의 Warning은 한 번이다.
    CHECK(evaluate(anyUnknown.Value(), tagged.Value()));
    CHECK(logs.Count(LogLevel::Warning, UnknownTagTemplate) == 2);

    // 상한을 넘는 태그는 만들기 실패다(앞의 것만 쓰면 판정 뜻이 바뀐다).
    {
        const ObjectHandle tree = scene.Tree(nextTree++);
        const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
        REQUIRE(scene.SetRoot(tree, root));
        REQUIRE(scene.SetBoard(tree, board));
        const ObjectHandle check = TagNode<BtDecoratorCheckGameplayTagsOnActor>(
            scene, tree, "C", [&](BtDecoratorCheckGameplayTagsOnActor& data) noexcept {
                data.actorToCheck.selectedKeyName = targetKey;
                for (usize index = 0; index <= BtDecoratorCheckGameplayTagsOnActor::MaxCheckedTags;
                     ++index) {
                    tags::Tag tag;
                    tag.id = status;
                    CHECK(data.gameplayTags.tags.TryPushBack(tag));
                }
            });
        REQUIRE(scene.AddChild(root, TagDecoratedTask(scene, tree, "A", check)));
        auto tooMany = scene.Build(tree);
        REQUIRE(!tooMany);
        CHECK(tooMany.Error() == ErrorCode::CapacityExceeded);
        CHECK(logs.Count(LogLevel::Error, TooManyTagsTemplate) == 1);
    }
    CHECK(TagAbortMode(*anyStatus.Value(), "C") == BtFlowAbortMode::None);

    String expected(allocator);
    REQUIRE(expected.TryAppend("BtDecoratorCheckGameplayTagsOnActor: Does not have any tags in "
                               "set: "));
    char guidText[GuidTextBytes];
    FixedStringBuilder guid{Span<char>(guidText)};
    REQUIRE(guid.TryAppendFormat("{}", other));
    REQUIRE(expected.TryAppend(guid.View()));
    ExpectTagDescription(*notAnyOther.Value(), "C", expected.View(), __LINE__);
}

// 8.20절: Actor::MakeNoise는 World 처리기에 값을 넘긴다(기본 위치·instigator, 지정 값). 처리기가
// 없으면 아무 일도 없고, instigator가 없으면 Warning, 비유한 값은 거부하고 음수는 넘긴다(UE).
// MakeNoise task는
// controller Pawn을 instigator로 소음을 내고 Pawn이 없으면 Failed다.
TEST(ActorMakeNoise_Task) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    // Root(selector) [N(MakeNoise), B]
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(
        root, TagNode<BtTaskMakeNoise>(scene, tree, "N", [](BtTaskMakeNoise&) noexcept {})));
    REQUIRE(scene.AddChild(root, MakeTask(scene, tree, "B")));
    auto built = scene.Build(tree);
    REQUIRE(built);

    BtWorld world;
    REQUIRE(world.Start());
    World& current = world.Current();
    auto maker = current.SpawnActor<Actor>();
    auto instigator = current.SpawnActor<Actor>();
    REQUIRE(maker);
    REQUIRE(instigator);
    const Name step = world.Intern("Step");
    auto noise = [&](float loudness, ObjectHandle by, Optional<Vec3d> at, float range) noexcept {
        auto made = current.With<Actor>(maker.Value(), [&](Actor& value) noexcept {
            return value.MakeNoise(loudness, by, at, range, step);
        });
        return made ? ErrorCode::None : made.Error();
    };

    NoiseLog heard;
    CHECK(heard.last.tag.IsNone());
    CHECK(noise(NoiseLoudness, instigator.Value(), {}, NoiseRange) == ErrorCode::None);
    CHECK(heard.count == 0);
    current.SetNoiseHandler(&RecordNoise, &heard);
    const Vec3d at(10.0, 20.0, 30.0);
    CHECK(noise(NoiseLoudness, instigator.Value(), at, NoiseRange) == ErrorCode::None);
    CHECK(heard.count == 1);
    CHECK(heard.last.noiseMaker == maker.Value());
    CHECK(heard.last.instigator == instigator.Value());
    CHECK(heard.last.location == at);
    CHECK(heard.last.loudness == NoiseLoudness);
    CHECK(heard.last.maxRange == NoiseRange);
    CHECK(heard.last.tag == step);

    // instigator가 없으면 Warning 뒤 보내지 않고, Actor Instigator가 있으면 그것이다.
    CHECK(noise(1.0f, {}, {}, 0.0f) == ErrorCode::None);
    CHECK(heard.count == 1);
    CHECK(logs.Count(LogLevel::Warning, NoInstigatorTemplate) == 1);
    REQUIRE(current.With<Actor>(maker.Value(), [&](Actor& value) noexcept {
        return value.SetInstigator(instigator.Value());
    }));
    CHECK(noise(1.0f, {}, {}, 0.0f) == ErrorCode::None);
    CHECK(heard.count == 2);
    CHECK(heard.last.instigator == instigator.Value());
    auto location = current.With<Actor>(
        maker.Value(), [](Actor& value) noexcept { return value.ActorLocation(); });
    CHECK(location && heard.last.location == location.Value());
    CHECK(noise(platform::PlatformMath::QuietNaN<float>(), {}, {}, 0.0f) ==
          ErrorCode::InvalidArgument);
    CHECK(noise(1.0f, {}, {}, platform::PlatformMath::QuietNaN<float>()) ==
          ErrorCode::InvalidArgument);
    CHECK(heard.count == 2);
    CHECK(noise(-1.0f, {}, {}, 0.0f) == ErrorCode::None);
    CHECK(heard.count == 3 && heard.last.loudness == -1.0f);
    CHECK(noise(1.0f, {}, {}, -1.0f) == ErrorCode::None);
    CHECK(heard.count == 4 && heard.last.maxRange == -1.0f);

    // task: controller Pawn이 instigator·소리 낸 Actor다.
    auto controller = current.SpawnActor<AiController>();
    auto pawn = current.SpawnActor<Pawn>();
    REQUIRE(controller);
    REQUIRE(pawn);
    REQUIRE(current.With<Controller>(controller.Value(), [&](Controller& value) noexcept {
        return value.Possess(pawn.Value());
    }));
    const ObjectHandle brain = world.AddBrain(controller.Value());
    REQUIRE(world.StartTree(brain, built.Value()));
    CHECK(world.RunUntil([&]() noexcept { return heard.count == 5; }));
    CHECK(heard.last.noiseMaker == pawn.Value());
    CHECK(heard.last.instigator == pawn.Value());
    CHECK(heard.last.loudness == 1.0f);
    CHECK(TagExecutions(scene, "B") == 0);
    world.StopTree(brain);

    // controller가 없는 brain은 Failed라 B로 간다.
    const ObjectHandle lonely = world.SpawnBrain();
    REQUIRE(world.StartTree(lonely, built.Value()));
    CHECK(world.RunUntil([&]() noexcept { return TagExecutions(scene, "B") > 0; }));
    CHECK(heard.count == 5);
    current.SetNoiseHandler(nullptr, nullptr);
}

} // namespace ai_bt_tag_node_tests_file

} // namespace rocks::test::ai_bt_run
