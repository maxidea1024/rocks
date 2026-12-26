#include "AbilityGrantPreloadTestSupport.h"

#include <AbilitiesTestFixtures/TestTargetActor.generated.h>
#include <AbilitiesTestFixtures/TestTargetActor.h>
#include <Abilities/AbilityInputIssue.h>
#include <Abilities/AbilityInputTemplate.h>
#include <Abilities/AbilityInputUse.h>
#include <Abilities/ConfirmAnswer.h>
#include <Abilities/Tasks/WaitConfirmTask.h>
#include <Abilities/Tasks/WaitTargetsTask.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/Components/InputComponent.generated.h>
#include <Gameplay/Components/InputComponent.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Input/InputEvent.h>
#include <Input/InputState.h>
#include <Input/InputTypes.h>
#include <InputActions/ActionEvalContext.h>
#include <InputActions/ActionEvent.h>
#include <InputActions/ActionEventData.h>
#include <InputActions/InputActionBindings.h>
#include <InputActions/InputActionData.h>
#include <InputActions/InputBinding.h>
#include <InputActions/InputContextBundle.h>
#include <InputActions/InputTrigger.h>
#include <InputActions/PlayerActionInput.h>
#include <Object/SoftObjectRef.h>

// 능력 입력 표와, 그 표로 플레이어의 입력을 잇는 일이다(Docs/Design/Abilities 6.7절).
namespace rocks::test {

namespace ability_input_map_tests_file {

namespace {

using abilities_fixture::TestTargetActor;
using ability_test::AbilityLogs;
using ability_test::AddAbilities;
using ability_test::AssetVersion;
using ability_test::EffectScene;
using ability_test::GrantPreloadScene;
using ability_test::SetSpec;
using ability_test::StartingSpec;
using input::InputEvent;
using input::Key;

constexpr StringView PrimaryTag = "Input.Primary";
constexpr StringView DashTag = "Input.Dash";
// 매니페스트에 없는 에셋이다.
constexpr uint64 MissingPackage = 0x3f;
constexpr uint64 ContextIdHigh = 0x4142494e;
// BindingScene의 패키지 가운데 표의 순서다.
constexpr uint64 MapOrder = 3;
// 표의 항목 수다.
constexpr usize EntryCount = 2;

// 표에 무엇을 더 적는지다.
enum class MapLayout : uint8 {
    Plain,
    // 첫 액션이 확인이고 둘째 액션이 취소다.
    Answers,
    // 첫 액션이 DashTag도 누른다.
    Shared,
};

// 다시 만들어진 객체 하나다.
struct Regenerated {
    static ObjectHandle Find(void* user, ObjectHandle old) noexcept {
        const Regenerated& moved = *static_cast<const Regenerated*>(user);
        return old == moved.from ? moved.to : old;
    }

    ObjectHandle from;
    ObjectHandle to;
};

// 플레이어 하나의 입력이다. Space가 첫 액션, F가 둘째 액션이다.
struct PlayerRig {
    explicit PlayerRig(Allocator& target) noexcept
        : allocator(target), actions(target), bundle(target) {
        bundle.id = Guid{ContextIdHigh, 1};
    }

    // key를 action에 묶는다. holdSeconds가 0보다 크면 그만큼 눌러야 Triggered다.
    void Add(AssetId action, StringView key, float holdSeconds = 0.0f) noexcept {
        input::InputActionData data(allocator);
        data.id = action.value;
        input::InputBinding binding(allocator);
        binding.action = action.value;
        bool made = binding.key.TryAssign(key).IsOk();
        if (holdSeconds > 0.0f) {
            input::InputTrigger trigger;
            trigger.type = input::InputTriggerType::Hold;
            trigger.holdTime = holdSeconds;
            made = made && binding.triggers.TryPushBack(trigger).IsOk();
        }

        if (!made || !bundle.actions.TryPushBack(Move(data)) ||
            !bundle.data.bindings.TryPushBack(Move(binding))) {
            platform::Fatal("Test input could not be bound");
        }
    }

    void Start() noexcept {
        if (!actions.AddContext(Move(bundle), 0)) {
            platform::Fatal("Test input context could not be added");
        }

        // 문맥을 더한 뒤 처음 평가할 때 눌려 있던 키는 뗄 때까지 듣지 않는다. 시험이 누를 키가
        // 거기에 걸리지 않게 빈 프레임을 하나 보낸다.
        Frame(nullptr);
    }

    // 한 프레임의 입력을 bindings에 전달한다. null이면 위의 층이 막은 것이다.
    void Frame(input::InputActionBindings* bindings, Span<const InputEvent> events = {}) noexcept {
        state.BeginFrame(events);
        CHECK(actions.Evaluate(
            state, input::ActionEvalContext{.deltaSeconds = FrameSeconds, .paused = paused}));
        if (bindings != nullptr) {
            bindings->Dispatch(actions);
        }

        actions.FinishDispatch();
    }

    static constexpr double FrameSeconds = 0.1;

    Allocator& allocator;
    input::InputState state;
    input::PlayerActionInput actions;
    input::InputContextBundle bundle;
    // World와 함께 멈춘다. 액션은 멈춘 동안 평가되지 않는다.
    bool paused = false;
};

// 액션 둘(패키지 1, 2)을 PrimaryTag와 DashTag에 잇는 표(패키지 3)가 있는 Pawn이다.
struct BindingScene : GrantPreloadScene {
    explicit BindingScene(AssetId map = Id(3), float holdSeconds = 0.0f,
                          MapLayout layout = MapLayout::Plain, bool refreshable = false) noexcept
        : player(world.system) {
        cooked.refreshable = refreshable;
        const ObjectHandle primary = assets.Action();
        const ObjectHandle dash = assets.Action();
        const ObjectHandle inputs = assets.InputMap();
        assets.AddInput(inputs, primary, PrimaryTag);
        assets.AddInput(inputs, dash, DashTag);
        if (layout == MapLayout::Answers) {
            assets.SetAnswers(inputs, primary, dash);
        } else if (layout == MapLayout::Shared) {
            assets.AddInput(inputs, primary, DashTag);
        }

        Publish();
        player.Add(Id(1), "SpaceBar", holdSeconds);
        player.Add(Id(2), "F");
        player.Start();
        pawn = world.Spawn();
        component = AddAbilities(*world.world, pawn, {}, {}, {}, {}, map);
        layer = NewLayer();
        Record(component);
    }

    ObjectHandle NewLayer() noexcept {
        auto made = world.world->AddComponent<InputComponent>(pawn);
        if (!made) {
            platform::Fatal("Test input component could not be made");
        }

        return made.Value();
    }

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(component);
    }

    Result<void> Bind() noexcept {
        return Abilities().BindInput(world.Get<InputComponent>(layer));
    }

    // tag를 듣고 끝내 줄 때까지 도는 능력을 준다.
    AbilityHandle Listen(StringView tag) noexcept {
        const auto built = assets.BuildDefinition(assets.Definition());
        if (!built) {
            platform::Fatal("Test ability could not be built");
        }

        const auto given =
            Abilities().GiveAbility(built.Value(), 1.0f, {.inputTag = world.Tag(tag)});
        if (!given) {
            platform::Fatal("Test ability could not be given");
        }

        journal.Clear();
        return given.Value();
    }

    // 도는 능력 ability가 확인이나 취소를 기다린다. 답은 journal에 적지 않고 answers에 센다.
    void Await(const AbilityHandle& ability) noexcept {
        const auto task = WaitConfirmTask::Start(
            world.Get<ability_test::TestAbility>(Abilities().AbilityObject(ability)), {},
            [this](ConfirmAnswer answer) noexcept {
                ++(answer == ConfirmAnswer::Confirmed ? confirmed : cancelled);
            });
        if (!task) {
            platform::Fatal("Test confirmation could not be awaited");
        }
    }

    // 지난 확인 뒤 들은 답이 이만큼인지다. 본 것은 비운다.
    bool Answered(uint32 confirms, uint32 cancels) noexcept {
        const bool matched = confirmed == confirms && cancelled == cancels;
        confirmed = 0;
        cancelled = 0;
        return matched;
    }

    // 입력을 전달하고 World를 한 프레임 흘린다.
    void Step(std::initializer_list<InputEvent> events = {}, bool reachesLayer = true) noexcept {
        player.Frame(reachesLayer ? &world.Get<InputComponent>(layer).Bindings() : nullptr,
                     Span<const InputEvent>(events.begin(), events.size()));
        CHECK(world.Frame());
    }

    void SetPaused(bool paused) noexcept {
        world.world->SetPaused(paused);
        player.paused = paused;
    }

    // layer에 걸린 바인딩의 수다.
    usize BindingCount() noexcept {
        return world.Get<InputComponent>(layer).Bindings().BindingCount();
    }

    PlayerRig player;
    ObjectHandle pawn;
    ObjectHandle component;
    ObjectHandle layer;
    uint32 confirmed = 0;
    uint32 cancelled = 0;
};

// 두 액션의 태그를 맞바꾼 표다. BindingScene의 표를 이것으로 다시 저장한다.
struct SwappedMap : AssetVersion {
    SwappedMap() noexcept {
        const ObjectHandle primary = assets.Action();
        const ObjectHandle dash = assets.Action();
        const ObjectHandle inputs = assets.InputMap();
        assets.AddInput(inputs, primary, DashTag);
        assets.AddInput(inputs, dash, PrimaryTag);
    }
};

} // namespace

// --- 표 ---

TEST(AbilityInputMap_BuildsEntriesInOrder) {
    EffectScene scene;
    const ObjectHandle map = scene.InputMap();
    const ObjectHandle primary = scene.Action();
    const ObjectHandle dash = scene.Action();
    // 한 액션이 태그 둘을, 두 액션이 한 태그를 누를 수 있다.
    scene.AddInput(map, primary, PrimaryTag);
    scene.AddInput(map, primary, DashTag);
    scene.AddInput(map, dash, DashTag);
    CHECK(scene.InputIssues(map).IsEmpty());
    const auto built = scene.BuildInputMap(map);
    REQUIRE(built);
    const Span<const AbilityInputTemplate> entries = built.Value()->Inputs();
    REQUIRE(entries.Size() == 3);
    const Guid first = scene.Get<input::InputAction>(primary).EffectiveId();
    const Guid second = scene.Get<input::InputAction>(dash).EffectiveId();
    CHECK(first != Guid{} && first != second);
    CHECK(entries[0].action == first && entries[1].action == first && entries[2].action == second);
    CHECK(entries[0].tag == scene.dictionary.Find(PrimaryTag) &&
          entries[1].tag == scene.dictionary.Find(DashTag) && entries[2].tag == entries[1].tag);

    // 빈 표도 쓸 수 있다.
    const auto empty = scene.BuildInputMap(scene.InputMap());
    CHECK(empty && empty.Value()->Inputs().IsEmpty());
    CHECK(scene.BuildInputMap(primary).Error() == ErrorCode::TypeMismatch);
}

// 확인과 취소가 항목보다 먼저다. 항목과 같은 액션이어도 된다.
TEST(AbilityInputMap_BuildsAnswersFirst) {
    EffectScene scene;
    const ObjectHandle map = scene.InputMap();
    const ObjectHandle primary = scene.Action();
    const ObjectHandle dash = scene.Action();
    scene.AddInput(map, primary, PrimaryTag);
    scene.SetAnswers(map, primary, dash);
    CHECK(scene.InputIssues(map).IsEmpty());
    const auto built = scene.BuildInputMap(map);
    REQUIRE(built);
    const Span<const AbilityInputTemplate> entries = built.Value()->Inputs();
    REQUIRE(entries.Size() == 3);
    CHECK(entries[0].use == AbilityInputUse::Confirm && entries[1].use == AbilityInputUse::Cancel &&
          entries[2].use == AbilityInputUse::Ability);
    CHECK(entries[0].action == entries[2].action && entries[0].action != entries[1].action);
    // 하나만 정해도 된다.
    scene.SetAnswers(map, {}, dash);
    const auto cancelOnly = scene.BuildInputMap(map);
    REQUIRE(cancelOnly && cancelOnly.Value()->Inputs().Size() == 2);
    CHECK(cancelOnly.Value()->Inputs()[0].use == AbilityInputUse::Cancel);
}

TEST(AbilityInputMap_ReportsBrokenAnswers) {
    using Kind = AbilityInputIssue::Kind;
    EffectScene scene;
    const ObjectHandle map = scene.InputMap();
    const ObjectHandle action = scene.Action();
    const ObjectHandle lost = scene.Action();
    scene.SetAnswers(map, action, action);
    const auto same = scene.InputIssues(map);
    REQUIRE(same.Size() == 1);
    CHECK((same[0] == AbilityInputIssue{Kind::CancelIsConfirm, 0, AbilityInputUse::Cancel}));
    scene.SetAnswers(map, lost, action);
    scene.AddInput(map, action, {});
    scene.Discard(lost);
    const auto broken = scene.InputIssues(map);
    REQUIRE(broken.Size() == 2);
    CHECK((broken[0] == AbilityInputIssue{Kind::UnreadableAction, 0, AbilityInputUse::Confirm}));
    CHECK((broken[1] == AbilityInputIssue{Kind::MissingTag, 0, AbilityInputUse::Ability}));
    AbilityLogs logs;
    scene.SetAnswers(map, action, action);
    CHECK(scene.BuildInputMap(map).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Took(2, 0, "the entry has no tag (entry 0)"));
}

TEST(AbilityInputMap_ReportsEveryProblem) {
    using Kind = AbilityInputIssue::Kind;
    EffectScene scene;
    const ObjectHandle map = scene.InputMap();
    const ObjectHandle action = scene.Action();
    const ObjectHandle lost = scene.Action();
    scene.AddInput(map, action, PrimaryTag);
    scene.AddInput(map, {}, {});
    scene.AddInput(map, lost, PrimaryTag);
    scene.AddInput(map, action, {});
    scene.AddInput(map, action, PrimaryTag);
    AbilityInputMap& data = scene.Get<AbilityInputMap>(map);
    data.entries[3].inputTag = tags::Tag{Guid{3, 4}};
    scene.Discard(lost);
    const Array<AbilityInputIssue> issues = scene.InputIssues(map);
    const AbilityInputIssue expected[] = {{Kind::UnreadableAction, 1},
                                          {Kind::MissingTag, 1},
                                          {Kind::UnreadableAction, 2},
                                          {Kind::UnknownTag, 3},
                                          {Kind::RepeatedEntry, 4}};
    REQUIRE(issues.Size() == 5);
    for (usize index = 0; index < issues.Size(); ++index) {
        CHECK(issues[index] == expected[index]);
    }

    CHECK(scene.BuildInputMap(map).Error() == ErrorCode::InvalidArgument);
}

// --- 잇기 ---

TEST(AbilityInputBinding_PressesFromActions) {
    BindingScene scene;
    AbilityLogs logs;
    const AbilityHandle first = scene.Listen(PrimaryTag);
    const AbilityHandle second = scene.Listen(DashTag);
    REQUIRE(scene.Bind());
    // 표를 읽는 동안에는 잇지 않는다.
    scene.Step({InputEvent::KeyDown(Key::F)});
    CHECK(scene.journal.Took(""));
    scene.Settle();
    // 잇기 전부터 누르고 있던 것은 다시 눌러야 듣는다.
    scene.Step();
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyUp(Key::F)});
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    // 누르고 있는 동안 한 번만 누른다.
    scene.Step();
    scene.Step();
    CHECK(scene.journal.Took("") && scene.Abilities().IsAbilityActive(first));
    scene.Step({InputEvent::KeyDown(Key::F)});
    CHECK(scene.journal.Took("can2 Activated2 activate2"));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    CHECK(scene.journal.Took("release1") && scene.Abilities().IsAbilityActive(second));

    // 풀면 눌린 것을 떼고 더 듣지 않는다. 다시 풀어도 된다.
    CHECK(scene.BindingCount() == EntryCount);
    REQUIRE(scene.Abilities().UnbindInput());
    CHECK(scene.journal.Took("release2") && scene.BindingCount() == 0);
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("") && scene.Abilities().UnbindInput() && logs.Took(0));
}

// 확인을 기다리는 조준이 있으면 그 누름은 능력에 가지 않는다. 능력을 시작시킨 누름이 그 능력의
// 조준을 확인하지 않는다. 오래 눌러야 하는 액션도 그렇다.
TEST(AbilityInputBinding_AnswersInsteadOfPressing) {
    for (const float hold : {0.0f, 0.15f}) {
        AbilityLogs logs;
        BindingScene scene(GrantPreloadScene::Id(3), hold, MapLayout::Answers);
        const AbilityHandle ability = scene.Listen(PrimaryTag);
        (void)scene.Listen(DashTag);
        REQUIRE(scene.Bind());
        scene.Settle();
        CHECK(scene.BindingCount() == EntryCount);
        auto hook = decltype(scene.probe.hook)::TryCreate(
            scene.world.system,
            [&](ability_test::TestAbilityCall call, ability_test::TestAbility&) noexcept {
                if (call == ability_test::TestAbilityCall::Activate) {
                    scene.Await(ability);
                }
            });
        REQUIRE(hook);
        scene.probe.hook = Move(hook.Value());
        const auto press = [&](const InputEvent& down, const InputEvent& up) noexcept {
            scene.Step({down});
            scene.Step();
            scene.Step();
            scene.Step({up});
            scene.Step();
        };
        const InputEvent down = InputEvent::KeyDown(Key::Space);
        const InputEvent up = InputEvent::KeyUp(Key::Space);
        press(down, up);
        CHECK(scene.journal.Took("can1 Activated1 activate1 release1") && scene.Answered(0, 0));
        scene.probe.hook.Reset();
        press(down, up);
        CHECK(scene.journal.Took("") && scene.Answered(1, 0));
        // 듣는 조준이 없으면 능력의 입력이다.
        press(down, up);
        CHECK(scene.journal.Took("press1 release1") && scene.Answered(0, 0));
        scene.Await(ability);
        scene.Step({InputEvent::KeyDown(Key::F)});
        CHECK(scene.journal.Took("") && scene.Answered(0, 1));
        // 답한 뒤에도 누르고 있던 것은 다시 눌러야 한다.
        scene.Step();
        CHECK(scene.journal.Took(""));
        scene.Step({InputEvent::KeyUp(Key::F)});
        scene.Step({InputEvent::KeyDown(Key::F)});
        CHECK(scene.journal.Took("can2 Activated2 activate2") && logs.Took(0));
    }
}

// 위의 층이 막은 동안 끝난 확인은 다음 누름에서 다시 듣는다.
TEST(AbilityInputBinding_AnswersEachPress) {
    BindingScene scene(GrantPreloadScene::Id(3), 0.0f, MapLayout::Answers);
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    REQUIRE(scene.Abilities().TryActivate(ability));
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.journal.Clear();
    scene.Await(ability);
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.Answered(1, 0));
    scene.Await(ability);
    scene.Step();
    scene.Step({}, false);
    scene.Step();
    CHECK(scene.Answered(0, 0));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.Answered(1, 0) && scene.journal.Took(""));
}

// 답을 듣는 함수가 이음을 풀어도 된다. 그 누름은 능력에 가지 않는다.
TEST(AbilityInputBinding_UnbindsInsideAnAnswer) {
    BindingScene scene(GrantPreloadScene::Id(3), 0.0f, MapLayout::Answers);
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    REQUIRE(scene.Abilities().TryActivate(ability));
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.journal.Clear();
    const auto task = WaitConfirmTask::Start(
        scene.world.Get<ability_test::TestAbility>(scene.Abilities().AbilityObject(ability)), {},
        [&](ConfirmAnswer) noexcept { CHECK(scene.Abilities().UnbindInput()); });
    REQUIRE(task);
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("") && scene.BindingCount() == 0);
}

// 조준이 거절한 확인도 들은 것이다. 확인을 듣지 않는 조준만 있으면 능력의 입력이다.
TEST(AbilityInputBinding_RefusedAnswersAreHeard) {
    BindingScene scene(GrantPreloadScene::Id(3), 0.0f, MapLayout::Answers);
    REQUIRE(scene.Abilities().SetActors({}, scene.pawn));
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    REQUIRE(scene.Abilities().TryActivate(ability));
    REQUIRE(scene.Bind());
    scene.Settle();
    for (const TargetConfirm confirm : {TargetConfirm::Ask, TargetConfirm::Never}) {
        scene.journal.Clear();
        const auto task = WaitTargetsTask::Start(
            scene.world.Get<ability_test::TestAbility>(scene.Abilities().AbilityObject(ability)),
            {.type = ClassRef<AbilityTargetActor>::Of<TestTargetActor>(), .confirm = confirm},
            [&](ObjectHandle actor) noexcept {
                return scene.world.world->With<TestTargetActor>(
                    actor, [](TestTargetActor& value) noexcept { value.confirms = false; });
            },
            [](TargetAnswer, const AbilityTargetData&) noexcept { CHECK(false); });
        REQUIRE(task);
        scene.Step({InputEvent::KeyDown(Key::Space)});
        CHECK(scene.journal.Took(confirm == TargetConfirm::Ask ? "" : "press1"));
        scene.Step({InputEvent::KeyUp(Key::Space)});
        CHECK(scene.journal.Took(confirm == TargetConfirm::Ask ? "" : "release1"));
        task.Value()->ExternalCancel();
    }
}

// 한 액션의 첫 항목을 누르는 가운데 이음을 풀면 나머지는 누르지 않는다.
TEST(AbilityInputBinding_UnbindsBetweenEntries) {
    BindingScene scene(GrantPreloadScene::Id(3), 0.0f, MapLayout::Shared);
    (void)scene.Listen(PrimaryTag);
    (void)scene.Listen(DashTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    auto hook = decltype(scene.probe.hook)::TryCreate(
        scene.world.system,
        [&](ability_test::TestAbilityCall call, ability_test::TestAbility&) noexcept {
            if (call == ability_test::TestAbilityCall::Activate) {
                CHECK(scene.Abilities().UnbindInput());
            }
        });
    REQUIRE(hook);
    scene.probe.hook = Move(hook.Value());
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("can1 Activated1 activate1 release1") && scene.BindingCount() == 0);
    scene.probe.hook.Reset();
}

// 한 액션이 태그 둘을 누르면 표의 순서로 누르고 뗀다.
TEST(AbilityInputBinding_PressesInTheOrderOfTheMap) {
    BindingScene scene(GrantPreloadScene::Id(3), 0.0f, MapLayout::Shared);
    (void)scene.Listen(PrimaryTag);
    (void)scene.Listen(DashTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    CHECK(scene.BindingCount() == EntryCount);
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("can1 Activated1 activate1 can2 Activated2 activate2"));
    // 다른 액션이 같은 태그를 누르고 있으면 뗀 것이 아니다.
    scene.Step({InputEvent::KeyDown(Key::F)});
    scene.Step({InputEvent::KeyUp(Key::Space)});
    CHECK(scene.journal.Took("release1"));
    scene.Step({InputEvent::KeyUp(Key::F)});
    CHECK(scene.journal.Took("release2"));
}

// 화면의 버튼이 함께 누르고 있으면 풀어도 눌린 채다.
TEST(AbilityInputBinding_OnlyReleasesItsOwnPresses) {
    BindingScene scene;
    const AbilityHandle ability = scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    REQUIRE(scene.Abilities().PressInput(scene.world.Tag(PrimaryTag)));
    scene.journal.Clear();
    REQUIRE(scene.Abilities().UnbindInput());
    CHECK(scene.journal.Took(""));
    REQUIRE(scene.Abilities().ReleaseInput(scene.world.Tag(PrimaryTag)));
    CHECK(scene.journal.Took("release1") && scene.Abilities().IsAbilityActive(ability));
}

// 메뉴가 입력을 막으면 뗀 것이다. 메뉴를 닫아도 다시 눌러야 듣는다.
TEST(AbilityInputBinding_SilenceReleases) {
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    scene.Step({}, false);
    CHECK(scene.journal.Took("release1"));
    scene.Step();
    scene.Step({}, false);
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("press1"));

    // 입력 컴포넌트가 사라져도 마찬가지다.
    REQUIRE(scene.world.world->DestroyComponent(scene.layer) && scene.world.world->Settle());
    CHECK(scene.journal.Took(""));
    scene.player.Frame(nullptr);
    REQUIRE(scene.world.Frame());
    CHECK(scene.journal.Took("release1") && scene.Abilities().UnbindInput());
}

// 누른 채 멈췄다 풀면 액션이 다시 시작한다. 그래도 다시 눌러야 듣는다.
TEST(AbilityInputBinding_PauseNeedsANewPress) {
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    scene.SetPaused(true);
    scene.Step();
    CHECK(scene.journal.Took("release1"));
    scene.Step();
    scene.SetPaused(false);
    scene.Step();
    scene.Step();
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("press1"));

    // 멈춘 동안 새로 누른 것도 그렇다.
    scene.Step({InputEvent::KeyUp(Key::Space)});
    scene.SetPaused(true);
    scene.Step({InputEvent::KeyDown(Key::Space)});
    scene.SetPaused(false);
    scene.Step();
    CHECK(scene.journal.Took("release1"));
}

// 메뉴가 입력을 막으며 멈춘다. 끝났다는 이벤트가 오지 않아도 멈춘 동안 뗀다.
TEST(AbilityInputBinding_BlockedPauseReleases) {
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    scene.journal.Clear();
    scene.SetPaused(true);
    scene.Step({}, false);
    CHECK(scene.journal.Took("release1"));
    scene.Step({InputEvent::KeyUp(Key::Space)}, false);
    scene.Step({InputEvent::KeyDown(Key::Space)}, false);
    scene.SetPaused(false);
    scene.Step();
    scene.Step();
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("press1"));
}

// 한 프레임에 두 번 전달되는 사이에 뗀 것을 놓쳐도 새로 누른 것은 새 누름이다.
TEST(AbilityInputBinding_MissedEndIsRepaired) {
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    scene.journal.Clear();
    const InputEvent end = InputEvent::KeyUp(Key::Space);
    scene.player.Frame(nullptr, Span<const InputEvent>(&end, 1));
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("release1 press1"));
}

// Pawn이 다시 만들어지면 새 입력 컴포넌트에 다시 건다. 거기 있던 남의 바인딩은 건드리지 않는다.
TEST(AbilityInputBinding_FollowsARegeneratedLayer) {
    AbilityLogs logs;
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    scene.journal.Clear();
    Regenerated moved{scene.layer, scene.NewLayer()};
    scene.layer = moved.to;
    uint32 others = 0;
    for (usize index = 0; index < EntryCount; ++index) {
        auto other = input::InputActionBindings::Callback::TryCreate(
            scene.world.system, [&others](const input::ActionEventData&) noexcept { ++others; });
        REQUIRE(other);
        REQUIRE(scene.world.Get<InputComponent>(scene.layer)
                    .Bindings()
                    .BindAction(GrantPreloadScene::Id(1).value, input::ActionEvent::Completed,
                                Move(other.Value())));
    }

    const auto changed = scene.world.world->RemapRegeneratedHandles(&Regenerated::Find, &moved);
    REQUIRE(changed && changed.Value() != 0);
    CHECK(scene.BindingCount() == EntryCount * 2);
    REQUIRE(scene.world.world->DestroyComponent(moved.from) && scene.world.world->Settle());
    // 이벤트가 이어지므로 눌린 채다.
    scene.Step();
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    CHECK(scene.journal.Took("release1") && others == EntryCount);
    REQUIRE(scene.Abilities().UnbindInput());
    CHECK(scene.BindingCount() == EntryCount && logs.Took(0));
}

// 푸는 가운데 게임 코드가 또 이어도 바인딩이 겹치지 않는다.
TEST(AbilityInputBinding_RebindsInsideARelease) {
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    scene.journal.Clear();
    uint32 rebinds = 0;
    auto hook = decltype(scene.probe.hook)::TryCreate(
        scene.world.system,
        [&](ability_test::TestAbilityCall call, ability_test::TestAbility&) noexcept {
            if (call == ability_test::TestAbilityCall::InputReleased) {
                ++rebinds;
                CHECK(scene.Bind());
            }
        });
    REQUIRE(hook);
    scene.probe.hook = Move(hook.Value());
    REQUIRE(scene.Bind());
    CHECK(rebinds == 1 && scene.BindingCount() == EntryCount && scene.journal.Took("release1"));
    scene.probe.hook.Reset();
    scene.Step({InputEvent::KeyUp(Key::Space)});
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("press1"));
}

// 다시 저장한 표로 다시 잇는다. 눌려 있던 것은 떼고, 다시 눌러야 듣는다(3.7절).
TEST(AbilityInputBinding_FollowsASavedMap) {
    SwappedMap next;
    BindingScene scene(GrantPreloadScene::Id(MapOrder), 0.0f, MapLayout::Plain, true);
    AbilityLogs logs;
    (void)scene.Listen(PrimaryTag);
    (void)scene.Listen(DashTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("can1 Activated1 activate1"));

    // 읽는 동안에도 누르고 있으므로 입력도 함께 흘린다.
    next.Save(scene, MapOrder);
    scene.Step();
    scene.Settle();
    scene.Step();
    CHECK(scene.journal.Took("release1") && scene.BindingCount() == EntryCount);
    scene.Step();
    scene.Step({InputEvent::KeyUp(Key::Space)});
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("can2 Activated2 activate2"));
    scene.Step({InputEvent::KeyDown(Key::F)});
    CHECK(scene.journal.Took("press1"));
    REQUIRE(scene.Abilities().UnbindInput());
    CHECK(scene.journal.Took("release2 release1") && scene.BindingCount() == 0 && logs.Took(0));

    // 풀어 둔 것은 저장해도 다시 잇지 않는다.
    next.Refresh(scene, MapOrder);
    scene.Step();
    CHECK(scene.BindingCount() == 0);
}

// 새 표로 옮기며 떼는 가운데 게임이 풀면 푼 채로 남는다.
TEST(AbilityInputBinding_UnbindsWhileFollowingASavedMap) {
    SwappedMap next;
    BindingScene scene(GrantPreloadScene::Id(MapOrder), 0.0f, MapLayout::Plain, true);
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    auto hook = decltype(scene.probe.hook)::TryCreate(
        scene.world.system,
        [&](ability_test::TestAbilityCall call, ability_test::TestAbility&) noexcept {
            if (call == ability_test::TestAbilityCall::InputReleased) {
                CHECK(scene.Abilities().UnbindInput());
            }
        });
    REQUIRE(hook);
    scene.probe.hook = Move(hook.Value());
    next.Save(scene, MapOrder);
    scene.Step();
    scene.Settle();
    scene.Step();
    CHECK(scene.BindingCount() == 0);
}

// 새 표로 잇지 못하면 옛 표로 남는다.
TEST(AbilityInputBinding_KeepsTheOldMapWhenOutOfMemory) {
    constexpr usize MaxAttempts = 100;
    SwappedMap next;
    usize attempt = 1;
    for (; attempt < MaxAttempts; ++attempt) {
        BindingScene scene(GrantPreloadScene::Id(MapOrder), 0.0f, MapLayout::Plain, true);
        AbilityLogs logs;
        const AbilityHandle first = scene.Listen(PrimaryTag);
        const AbilityHandle second = scene.Listen(DashTag);
        REQUIRE(scene.Bind());
        scene.Settle();
        next.Refresh(scene, MapOrder);
        scene.world.memory.FailOnAttempt(attempt);
        const bool ticked = scene.world.Frame();
        scene.world.memory.DisableFailure();
        REQUIRE(ticked && scene.BindingCount() == EntryCount);
        (void)logs.logs.Pump();
        const bool followed = logs.sink.errors == 0;
        CHECK(logs.Took(followed ? 0 : 1, 0, followed ? "" : "OutOfMemory"));
        scene.Step({InputEvent::KeyDown(Key::Space)});
        CHECK(scene.Abilities().IsAbilityActive(followed ? second : first));
        if (followed) {
            break;
        }
    }

    CHECK(attempt > 3 && attempt < MaxAttempts);
}

// 잇다가 메모리가 모자라면 하나도 걸지 않고 알린다.
TEST(AbilityInputBinding_FailedBindLeavesNothing) {
    BindingScene scene;
    AbilityLogs logs;
    SoftObjectRef<AbilityInputMap> map(scene.world.system);
    REQUIRE(map.TryAssign(GrantPreloadScene::Id(3), {}));
    // 표를 읽어 둔다.
    const auto lease = scene.Subsystem().Preload(map);
    REQUIRE(lease);
    scene.Settle();
    uint32 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; !finished; ++attempt) {
        scene.world.memory.FailOnAttempt(attempt);
        const auto bound = scene.Bind();
        finished = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        if (finished) {
            CHECK(bound && scene.BindingCount() == EntryCount && logs.Took(0));
            break;
        }

        ++failures;
        CHECK(scene.BindingCount() == 0);
        CHECK(bound ? logs.Took(1, 0, "can't bind")
                    : bound.Error() == ErrorCode::OutOfMemory && logs.Took(0));
    }

    CHECK(failures > 3);
}

// 오래 눌러야 하는 액션이다. 시작한 뒤 Triggered가 와야 누른 것이다.
TEST(AbilityInputBinding_WaitsForTriggered) {
    BindingScene scene(GrantPreloadScene::Id(3), 0.35f);
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    scene.Step();
    CHECK(scene.journal.Took(""));
    // 다 누르기 전에 떼면 아무 일도 없다.
    scene.Step({InputEvent::KeyUp(Key::Space)});
    scene.Step();
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyDown(Key::Space)});
    for (uint32 frame = 0; frame < 4; ++frame) {
        scene.Step();
    }

    CHECK(scene.journal.Took("can1 Activated1 activate1"));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    CHECK(scene.journal.Took("release1"));
}

// 다시 이으면 앞의 것을 풀고 떼며, 새 컴포넌트의 것만 듣는다.
TEST(AbilityInputBinding_RebindsToAnotherLayer) {
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    scene.journal.Clear();
    const ObjectHandle before = scene.layer;
    scene.layer = scene.NewLayer();
    // 이미 읽은 표라 바로 잇는다.
    REQUIRE(scene.Bind());
    CHECK(scene.journal.Took("release1") && scene.BindingCount() == EntryCount);
    CHECK(scene.world.Get<InputComponent>(before).Bindings().BindingCount() == 0);
    scene.Step();
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    const InputEvent press = InputEvent::KeyDown(Key::Space);
    scene.player.Frame(&scene.world.Get<InputComponent>(before).Bindings(),
                       Span<const InputEvent>(&press, 1));
    CHECK(scene.journal.Took(""));
    scene.Step({InputEvent::KeyUp(Key::Space)});
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("press1"));
}

// 스크립트는 Pawn만 준다. 플레이어가 조종해야 입력을 받는 컴포넌트가 생긴다.
TEST(AbilityInputBinding_BindsThePlayerOfAPawn) {
    BindingScene scene;
    World& world = *scene.world.world;
    const auto spawned = world.SpawnActor<Pawn>();
    const auto controller = world.SpawnActor<PlayerController>();
    REQUIRE(spawned && controller);
    const WeakObjectRef<Actor> body(spawned.Value());
    AbilityLogs logs;
    CHECK(!scene.Abilities().ScriptBindPlayerInput(body));
    CHECK(logs.Took(0, 1, "AbilitySystemComponent.BindPlayerInput"));
    CHECK(!scene.Abilities().ScriptBindPlayerInput(WeakObjectRef<Actor>(scene.pawn)));
    CHECK(!scene.Abilities().ScriptBindPlayerInput({}) && logs.Took(0, 2));

    REQUIRE(world.With<PlayerController>(controller.Value(), [&](PlayerController& value) noexcept {
        return value.Possess(spawned.Value());
    }));
    CHECK(scene.Abilities().ScriptBindPlayerInput(body));
    scene.Settle();
    const ObjectHandle input = scene.world.Get<Pawn>(spawned.Value()).PlayerInputComponent();
    REQUIRE(!input.IsNull());
    CHECK(scene.world.Get<InputComponent>(input).Bindings().BindingCount() == EntryCount);
    CHECK(scene.Abilities().ScriptUnbindInput() && logs.Took(0));
    CHECK(scene.world.Get<InputComponent>(input).Bindings().BindingCount() == 0);
    // Pawn은 컨트롤러보다 오래 산다.
    REQUIRE(world.With<PlayerController>(
        controller.Value(), [](PlayerController& value) noexcept { value.UnPossess(); }));
}

// 콜백 안에서 스스로를 풀어도 된다.
TEST(AbilityInputBinding_UnbindsInsideAPress) {
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    auto hook = decltype(scene.probe.hook)::TryCreate(
        scene.world.system,
        [&](ability_test::TestAbilityCall call, ability_test::TestAbility&) noexcept {
            if (call == ability_test::TestAbilityCall::Activate) {
                CHECK(scene.Abilities().UnbindInput());
            }
        });
    REQUIRE(hook);
    scene.probe.hook = Move(hook.Value());
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("can1 Activated1 activate1 release1") && scene.BindingCount() == 0);
    scene.Step();
    CHECK(scene.journal.Took(""));
    scene.probe.hook.Reset();
}

TEST(AbilityInputBinding_RefusesAndReports) {
    AbilityLogs logs;
    {
        BindingScene scene(AssetId{});
        CHECK(scene.Bind().Error() == ErrorCode::NotFound);
    }

    {
        BindingScene scene(GrantPreloadScene::Id(MissingPackage));
        CHECK(scene.Bind().Error() == ErrorCode::NotFound);
    }

    // 표가 아닌 에셋은 읽고 나서 안다. 저장소와 잇는 쪽이 한 줄씩 남긴다.
    {
        BindingScene scene(GrantPreloadScene::Id(1));
        REQUIRE(scene.Bind() && logs.Took(0));
        scene.Settle();
        CHECK(logs.Took(2, 0, "can't read Ability Input Map"));
        scene.Step({InputEvent::KeyDown(Key::Space)});
        CHECK(scene.Abilities().UnbindInput());
    }

    // 다른 World의 입력 컴포넌트다.
    BindingScene scene;
    ability_test::AbilityScene other;
    const auto foreign = other.world->AddComponent<InputComponent>(other.Spawn());
    REQUIRE(foreign);
    CHECK(scene.Abilities().BindInput(other.Get<InputComponent>(foreign.Value())).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Took(0));
}

// 읽는 동안 풀거나 입력 컴포넌트가 사라져도 된다.
TEST(AbilityInputBinding_MayStopWhileReading) {
    AbilityLogs logs;
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.BeginReading();
    REQUIRE(scene.Abilities().UnbindInput() && scene.Bind());
    REQUIRE(scene.world.world->DestroyComponent(scene.layer) && scene.world.world->Settle());
    scene.cooked.io.hold = false;
    scene.cooked.io.Complete();
    scene.Settle();
    scene.layer = scene.NewLayer();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    CHECK(scene.journal.Took("") && logs.Took(0));
}

TEST(AbilityInputBinding_WorldMayEndWhileReading) {
    AbilityLogs logs;
    BindingScene scene;
    REQUIRE(scene.Bind());
    scene.BeginReading();
    scene.recording.Reset();
    scene.EndWorld();
    // 늦게 온 답은 버린다.
    scene.cooked.io.hold = false;
    scene.cooked.io.Complete();
    scene.Settle();
    CHECK(logs.Took(0));
}

// 컴포넌트가 World를 떠나면 바인딩도 함께 뗀다.
TEST(AbilityInputBinding_LeavesWithTheComponent) {
    BindingScene scene;
    (void)scene.Listen(PrimaryTag);
    REQUIRE(scene.Bind());
    scene.Settle();
    scene.Step({InputEvent::KeyDown(Key::Space)});
    scene.recording.Reset();
    REQUIRE(scene.world.world->DestroyComponent(scene.component) && scene.world.world->Settle());
    CHECK(scene.BindingCount() == 0);
    scene.journal.Clear();
    scene.Step();
    scene.Step({InputEvent::KeyUp(Key::Space)});
    CHECK(scene.journal.Took(""));
}

} // namespace ability_input_map_tests_file
} // namespace rocks::test
