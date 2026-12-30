#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Input/InputEvent.h>
#include <Input/InputState.h>
#include <InputActions/InputActionSettings.generated.h>
#include <InputActions/InputActionsModule.h>
#include <InputActions/InputUserSettings.h>
#include <InputActions/InputValue.generated.h>
#include <InputActions/PlayerActionInput.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <Object/ValueCopy.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <string.h>

// UI 동작 표시줄 지원 시험이다(Docs/Design/InputActions IA11 — 2.5절 metadata, 4.2절 8
// BindingRevision, 4.3절 3·5 id 주입·ActionSettings, UiToolkit 51.7절 UG3b 요청).
using namespace rocks;
using namespace rocks::input;
namespace player_action_input_ui_tests_file {

namespace {

constexpr uint64 IdHigh = 0x50414955;
constexpr uint64 Jump = 1;
constexpr uint64 Fire = 2;
constexpr uint64 Walk = 3;
constexpr uint64 Dash = 4;
constexpr uint64 Missing = 99;
constexpr double Step = 0.1;
constexpr uint64 MaxRebuildAttempts = 512;

Guid Id(uint64 low) noexcept {
    return Guid{IdHigh, low};
}

InputKey K(Key key) noexcept {
    return InputKey::FromKey(key);
}

// 시험용 bundle 만들기다.
struct Builder {
    explicit Builder(Allocator& allocator, uint64 context) noexcept
        : allocator(allocator), bundle(allocator) {
        bundle.id = Id(context);
    }

    InputActionData& Action(uint64 id, InputValueType type = InputValueType::Boolean) noexcept {
        InputActionData action(allocator);
        action.id = Id(id);
        action.settings.valueType = type;
        ok = ok && bundle.actions.TryPushBack(rocks::Move(action)).IsOk();
        return bundle.actions[bundle.actions.Size() - 1];
    }

    // 리바인딩 가능한 액션이다(매핑 이름 name).
    InputActionData& Mappable(uint64 id, const char* name) noexcept {
        InputActionData& action = Action(id);
        PlayerMappingSettings mapping(allocator);
        ok = ok && mapping.name.TryAssign(name).IsOk();
        action.settings.mappingSettings.Emplace(rocks::Move(mapping));
        return action;
    }

    // metadata로 value(InputValue struct)를 담은 매핑의 액션이다.
    InputActionData& WithMetadata(uint64 id, TypeRegistry& types,
                                  const InputValue& value) noexcept {
        InputActionData& action = Mappable(id, "Jump");
        InstancedStruct<>& metadata = action.settings.mappingSettings->metadata;
        ok = ok && metadata.Emplace<InputValue>(types, allocator).IsOk();
        if (InputValue* stored = metadata.Get<InputValue>()) {
            *stored = value;
        } else {
            ok = false;
        }

        return action;
    }

    InputBinding& Bind(uint64 action, const char* key) noexcept {
        InputBinding binding(allocator);
        binding.action = Id(action);
        ok = ok && binding.key.TryAssign(key).IsOk();
        ok = ok && bundle.data.bindings.TryPushBack(rocks::Move(binding)).IsOk();
        return bundle.data.bindings[bundle.data.bindings.Size() - 1];
    }

    Allocator& allocator;
    InputContextBundle bundle;
    bool ok = true;
};

// 한 평가를 돌린다(입력 이벤트를 먼저 넣는다).
struct Player {
    explicit Player(Allocator& allocator) noexcept : input(allocator) {
    }

    template <usize Count>
    bool Frame(const InputEvent (&events)[Count]) noexcept {
        state.BeginFrame(Span<const InputEvent>(events, Count));
        return input.Evaluate(state, context).IsOk();
    }

    bool Frame() noexcept {
        state.BeginFrame({});
        return input.Evaluate(state, context).IsOk();
    }

    bool Apply() noexcept {
        return input.ApplyPendingChanges(state, 0, nullptr).IsOk();
    }

    ActionEvent Events(uint64 action) const noexcept {
        return input.ActionState(Id(action)).events;
    }

    InputState state;
    PlayerActionInput input;
    ActionEvalContext context{Step, 1.0, false, 0.0f, false, 0};
};

// 설정 충돌 경고 수를 센다.
class ConflictCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        conflicts += Contains(event.message, "(InputActionSettingsConflict)") ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 conflicts = 0;

private:
    // message는 0으로 끝나지 않으므로 길이로 찾는다.
    static bool Contains(StringView text, const char* needle) noexcept {
        const usize bytes = strlen(needle);
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                return true;
            }
        }

        return false;
    }
};

// metadata에 담긴 InputValue다(없으면 null).
const InputValue* MetadataOf(const InputActionSettings* settings) noexcept {
    if (settings == nullptr || !settings->mappingSettings.HasValue()) {
        return nullptr;
    }

    return settings->mappingSettings->metadata.Get<InputValue>();
}

constexpr ActionEvent StartedTriggered = ActionEvent::Started | ActionEvent::Triggered;

} // namespace

// 2.5절 metadata: 기본은 비었다. 사본은 깊은 복사다(원본을 바꿔도 사본 그대로). 같은 id 액션의
// metadata만 다르면 설정 충돌 경고가 없고, 높은 우선순위 사본의 metadata가 표에 있다.
TEST(PlayerActionInputUi_MetadataCopiedAndIgnoredByConflicts) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterInputActionsTypes(registration));
    {
        PlayerMappingSettings empty(allocator);
        CHECK(empty.metadata.IsEmpty());

        const InputValue high(InputValueType::Axis2D, Vec3d(1.0, 2.0, 0.0));
        const InputValue low(InputValueType::Axis1D, Vec3d(0.5, 0.0, 0.0));
        Builder source(allocator, 10);
        InputActionData& original = source.WithMetadata(Jump, types, high);
        REQUIRE(source.ok);
        InputActionSettings copy(allocator);
        REQUIRE(detail::TryCopyValue(copy, original.settings, allocator));
        REQUIRE(MetadataOf(&copy) != nullptr);
        CHECK(*MetadataOf(&copy) == high);
        CHECK(MetadataOf(&copy) != MetadataOf(&original.settings));
        *original.settings.mappingSettings->metadata.Get<InputValue>() = low;
        CHECK(*MetadataOf(&copy) == high);

        ConflictCounter counter;
        SystemAllocator logAllocator;
        LogSystemConfig logConfig;
        logConfig.mode = LogMode::Manual;
        logConfig.globalMinimum = LogLevel::Debug;
        LogSystem logs(logAllocator, logConfig);
        REQUIRE(logs.Start() && logs.AddSink(counter));
        LogInstallScope installed(logs);
        Player player(allocator);
        Builder first(allocator, 11);
        first.WithMetadata(Jump, types, high);
        first.Bind(Jump, "SpaceBar");
        Builder second(allocator, 12);
        second.WithMetadata(Jump, types, low);
        second.Bind(Jump, "E");
        REQUIRE(first.ok && second.ok);
        REQUIRE(player.input.AddContext(rocks::Move(second.bundle), 0));
        REQUIRE(player.input.AddContext(rocks::Move(first.bundle), 1));
        REQUIRE(player.Apply());
        (void)logs.Pump();
        CHECK(counter.conflicts == 0);
        const InputValue* stored = MetadataOf(player.input.ActionSettings(Id(Jump)));
        REQUIRE(stored != nullptr);
        CHECK(*stored == high);

        // 양성 대조: 평가 설정(valueType)이 다른 사본은 경고가 한 번이다(metadata는 그대로).
        Builder third(allocator, 13);
        third.Action(Jump, InputValueType::Axis1D);
        third.Bind(Jump, "Q");
        REQUIRE(third.ok);
        REQUIRE(player.input.AddContext(rocks::Move(third.bundle), -1));
        REQUIRE(player.Apply());
        (void)logs.Pump();
        CHECK(counter.conflicts == 1);
        stored = MetadataOf(player.input.ActionSettings(Id(Jump)));
        REQUIRE(stored != nullptr);
        CHECK(*stored == high);
    }

    REQUIRE(registration.Unregister());
}

// 4.3절 5 ActionSettings: 바인딩이 가리키는 액션·사라진 액션·주입 전용 액션의 설정 사본을 주고,
// 표에 없는 id와 0 id는 null이다. 사라진·주입 전용 액션은 정리에서 지워지면 null이다.
TEST(PlayerActionInputUi_ActionSettingsLookup) {
    SystemAllocator allocator;
    Player player(allocator);
    Builder builder(allocator, 20);
    builder.Action(Jump);
    builder.Action(Fire, InputValueType::Axis1D);
    builder.Bind(Jump, "SpaceBar");
    builder.Bind(Fire, "E");
    REQUIRE(builder.ok);
    REQUIRE(player.input.AddContext(rocks::Move(builder.bundle), 0));
    CHECK(player.input.ActionSettings(Id(Jump)) == nullptr);
    REQUIRE(player.Frame());
    const InputActionSettings* fire = player.input.ActionSettings(Id(Fire));
    REQUIRE(fire != nullptr);
    CHECK(fire->valueType == InputValueType::Axis1D);
    REQUIRE(player.input.ActionSettings(Id(Jump)) != nullptr);
    CHECK(player.input.ActionSettings(Id(Missing)) == nullptr);
    CHECK(player.input.ActionSettings(Guid{}) == nullptr);

    // 사라진 액션: 진행 중에 컨텍스트를 빼면 마무리할 때까지 남는다.
    REQUIRE(player.Frame({InputEvent::KeyDown(Key::Space)}));
    CHECK(player.Events(Jump) == StartedTriggered);
    ContextOptions now;
    now.forceImmediately = true;
    REQUIRE(player.input.RemoveContext(Id(20), now));
    CHECK(player.input.ActionSettings(Id(Jump)) != nullptr);
    CHECK(player.input.ActionSettings(Id(Fire)) == nullptr);
    REQUIRE(player.Frame());
    CHECK(player.Events(Jump) == ActionEvent::Completed);
    player.input.FinishDispatch();
    CHECK(player.input.ActionSettings(Id(Jump)) == nullptr);

    // 주입 전용 액션: 주입하면 표에 들어가고 놓인 뒤 정리에서 지워진다.
    InputActionData dash(allocator);
    dash.id = Id(Dash);
    dash.settings.valueType = InputValueType::Axis2D;
    REQUIRE(
        player.input.InjectValue(dash, InputValue(InputValueType::Axis2D, Vec3d(1.0, 0.0, 0.0))));
    const InputActionSettings* injected = player.input.ActionSettings(Id(Dash));
    REQUIRE(injected != nullptr);
    CHECK(injected->valueType == InputValueType::Axis2D);
    REQUIRE(player.Frame());
    REQUIRE(player.Frame());
    player.input.FinishDispatch();
    CHECK(player.input.ActionSettings(Id(Dash)) == nullptr);
}

// 4.3절 3 id 주입: 표에 있는 액션(바인딩이 가리키는 액션·사라진 액션·주입 전용 액션)은 액션 판과
// 같은 이벤트·값을 낸다. 0 id는 InvalidArgument, 표에 없는 id는 NotFound, 할당 실패는
// OutOfMemory이고 셋 다 다음 평가에 아무것도 넣지 않는다.
TEST(PlayerActionInputUi_InjectById) {
    SystemAllocator allocator;
    Player byAction(allocator);
    Player byId(allocator);
    Player* players[] = {&byAction, &byId};
    for (Player* player : players) {
        Builder builder(allocator, 30);
        builder.Action(Walk, InputValueType::Axis1D);
        builder.Bind(Walk, "W");
        REQUIRE(builder.ok);
        REQUIRE(player->input.AddContext(rocks::Move(builder.bundle), 0));
        REQUIRE(player->Frame());
    }

    InputActionData walk(allocator);
    walk.id = Id(Walk);
    walk.settings.valueType = InputValueType::Axis1D;
    const InputValue half(InputValueType::Axis1D, Vec3d(0.5, 0.0, 0.0));
    REQUIRE(byAction.input.InjectValue(walk, half));
    REQUIRE(byId.input.InjectValue(Id(Walk), half));
    for (Player* player : players) {
        REQUIRE(player->Frame());
    }

    CHECK(byId.Events(Walk) == StartedTriggered);
    CHECK(byAction.Events(Walk) == byId.Events(Walk));
    CHECK(byAction.input.ActionState(Id(Walk)).value == byId.input.ActionState(Id(Walk)).value);
    CHECK(byId.input.ActionState(Id(Walk)).value == half);
    for (Player* player : players) {
        REQUIRE(player->Frame());
    }

    CHECK(byId.Events(Walk) == ActionEvent::Completed);
    CHECK(byAction.Events(Walk) == byId.Events(Walk));

    // 거부는 아무것도 넣지 않는다.
    CHECK(byId.input.InjectValue(Guid{}, half).Error() == ErrorCode::InvalidArgument);
    CHECK(byId.input.InjectValue(Id(Missing), half).Error() == ErrorCode::NotFound);
    REQUIRE(byId.Frame());
    CHECK(byId.Events(Walk) == ActionEvent::None);
    CHECK(!byId.input.ActionState(Id(Missing)).found);
    REQUIRE(byAction.Frame());

    // 사라진 액션(진행 중에 컨텍스트를 뺌)과 주입 전용 액션(액션 판으로 먼저 넣음)에도 id로 넣는다.
    for (Player* player : players) {
        REQUIRE(player->Frame({InputEvent::KeyDown(Key::W)}));
    }

    CHECK(byId.Events(Walk) == StartedTriggered);
    ContextOptions now;
    now.forceImmediately = true;
    for (Player* player : players) {
        REQUIRE(player->input.RemoveContext(Id(30), now));
    }

    REQUIRE(byId.input.ActionState(Id(Walk)).found);
    InputActionData dash(allocator);
    dash.id = Id(Dash);
    dash.settings.valueType = InputValueType::Axis1D;
    const InputValue full(InputValueType::Axis1D, Vec3d(1.0, 0.0, 0.0));
    for (Player* player : players) {
        REQUIRE(player->input.InjectValue(dash, full));
    }

    REQUIRE(byAction.input.InjectValue(walk, half));
    REQUIRE(byId.input.InjectValue(Id(Walk), half));
    REQUIRE(byAction.input.InjectValue(dash, half));
    REQUIRE(byId.input.InjectValue(Id(Dash), half));
    for (Player* player : players) {
        REQUIRE(player->Frame());
    }

    CHECK(byAction.Events(Walk) == byId.Events(Walk));
    CHECK(byAction.input.ActionState(Id(Walk)).value == byId.input.ActionState(Id(Walk)).value);
    CHECK(byId.Events(Dash) == StartedTriggered);
    CHECK(byAction.Events(Dash) == byId.Events(Dash));
    CHECK(byAction.input.ActionState(Id(Dash)).value == byId.input.ActionState(Id(Dash)).value);

    test::NFailAllocator failing(allocator);
    Player fresh(failing);
    Builder builder(allocator, 31);
    builder.Action(Walk, InputValueType::Axis1D);
    builder.Bind(Walk, "W");
    REQUIRE(builder.ok);
    REQUIRE(fresh.input.AddContext(rocks::Move(builder.bundle), 0));
    REQUIRE(fresh.Frame());
    failing.FailOnAttempt(1);
    CHECK(fresh.input.InjectValue(Id(Walk), half).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    REQUIRE(fresh.Frame());
    CHECK(fresh.Events(Walk) == ActionEvent::None);
}

// 4.2절 8 BindingRevision: 다시 만들기가 성공할 때마다 1 오른다 — 추가·갱신·프로필·사용자 설정
// 붙이기·알림 컨텍스트·리바인딩·제거·즉시 다시 만들기·평가 안 다시 만들기·전달 중 즉시 다시
// 만들기. 예약만, 할 것 없는 ApplyPendingChanges·평가, 실패한 다시 만들기는 그대로다.
TEST(PlayerActionInputUi_BindingRevision) {
    SystemAllocator allocator;
    Player player(allocator);
    PlayerActionInput& input = player.input;
    CHECK(input.BindingRevision() == 0);
    Builder first(allocator, 40);
    first.Action(Jump);
    first.Bind(Jump, "SpaceBar");
    REQUIRE(first.ok);
    REQUIRE(input.AddContext(rocks::Move(first.bundle), 0));
    CHECK(input.HasPendingRebuild() && input.BindingRevision() == 0);
    REQUIRE(player.Apply());
    CHECK(input.BindingRevision() == 1);
    REQUIRE(player.Apply());
    REQUIRE(player.Frame());
    CHECK(input.BindingRevision() == 1);

    Builder updated(allocator, 40);
    updated.Action(Jump);
    updated.Bind(Jump, "E");
    REQUIRE(updated.ok);
    REQUIRE(input.UpdateContext(rocks::Move(updated.bundle)));
    CHECK(input.BindingRevision() == 1);
    REQUIRE(player.Apply());
    CHECK(input.BindingRevision() == 2);

    REQUIRE(input.SetKeyProfile("Southpaw"));
    REQUIRE(player.Apply());
    CHECK(input.BindingRevision() == 3);

    InputUserSettings settings(allocator);
    input.SetUserSettings(&settings);
    REQUIRE(player.Apply());
    CHECK(input.BindingRevision() == 4);
    Builder mapped(allocator, 41);
    mapped.Mappable(Walk, "Walk");
    mapped.Bind(Walk, "W");
    REQUIRE(mapped.ok);
    ContextOptions notify;
    notify.notifyUserSettings = true;
    REQUIRE(input.AddContext(rocks::Move(mapped.bundle), 1, notify));
    REQUIRE(player.Apply());
    CHECK(input.BindingRevision() == 5);
    REQUIRE(settings.MapPlayerKey("Walk", 0, K(Key::Q)));
    REQUIRE(player.Apply());
    CHECK(input.BindingRevision() == 6);
    REQUIRE(input.RemoveContext(Id(41), notify));
    REQUIRE(player.Apply());
    CHECK(input.BindingRevision() == 7);

    Builder immediate(allocator, 42);
    immediate.Action(Fire);
    immediate.Bind(Fire, "F");
    REQUIRE(immediate.ok);
    ContextOptions now;
    now.forceImmediately = true;
    REQUIRE(input.AddContext(rocks::Move(immediate.bundle), 0, now));
    CHECK(!input.HasPendingRebuild() && input.BindingRevision() == 8);

    // 평가 안 다시 만들기(기본 흐름): 예약 뒤 다음 Evaluate가 다시 만든다.
    REQUIRE(input.RemoveContext(Id(42)));
    CHECK(input.HasPendingRebuild() && input.BindingRevision() == 8);
    REQUIRE(player.Frame());
    CHECK(!input.HasPendingRebuild() && input.BindingRevision() == 9);

    // 전달 중 즉시 다시 만들기(평가 뒤 FinishDispatch 전)도 오른다.
    Builder during(allocator, 44);
    during.Action(Fire);
    during.Bind(Fire, "F");
    REQUIRE(during.ok);
    REQUIRE(input.AddContext(rocks::Move(during.bundle), 0, now));
    CHECK(input.BindingRevision() == 10);
    input.FinishDispatch();
    REQUIRE(player.Frame());
    CHECK(input.BindingRevision() == 10);

    // 실패한 다시 만들기는 올리지 않는다(이전 목록이 남는다).
    test::NFailAllocator failing(allocator);
    Player fresh(failing);
    Builder failed(allocator, 43);
    failed.Action(Jump);
    failed.Bind(Jump, "SpaceBar");
    REQUIRE(failed.ok);
    REQUIRE(fresh.input.AddContext(rocks::Move(failed.bundle), 0));
    uint32 failures = 0;
    bool rebuilt = false;
    for (uint64 attempt = 1; attempt < MaxRebuildAttempts && !rebuilt; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto applied = fresh.input.ApplyPendingChanges(fresh.state, 0, nullptr);
        failing.DisableFailure();
        if (applied) {
            rebuilt = true;
        } else {
            ++failures;
            CHECK(fresh.input.BindingRevision() == 0);
        }
    }

    CHECK(rebuilt && failures > 0);
    CHECK(fresh.input.BindingRevision() == 1);
}

} // namespace player_action_input_ui_tests_file
