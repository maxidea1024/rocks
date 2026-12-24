#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>

// 편집 모드 목록과 전환 시험이다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.9절): 등록 순서와
// 거부, 전환 순서, 실패, 등록 놓기, 모드 함수 안의 전환, 알림.

using namespace rocks;

namespace editor_modes_tests_file {

using editor::EditorMode;
using editor::EditorModeBlock;
using editor::EditorModeCall;
using editor::EditorModeDesc;
using editor::EditorModeListener;
using editor::EditorModeManager;
using editor::EditorModeToken;
using editor::EditorViewportGizmoMode;
using editor::SelectionModeId;

namespace {

constexpr TextLiteral ModeName = Loc("EditorModesTests.Name", "Test");
constexpr uint64 TestCommandDomain = 0x544553544D4F4445ull;

// 모드 객체가 남기는 기록이다(모드보다 오래 산다). 사건은 한 글자씩 쌓는다.
struct ModeLog {
    explicit ModeLog(Allocator& allocator) noexcept : events(allocator) {
    }

    void Add(char event) noexcept {
        (void)events.TryPushBack(event);
    }

    bool Is(StringView expected) const noexcept {
        return StringView(events.Data(), events.Size()) == expected;
    }

    Array<char> events;
    int32 made = 0;
    int32 destroyed = 0;
    ErrorCode makeError = ErrorCode::None;
    ErrorCode enterError = ErrorCode::None;
    // Enter 안에서 부를 관리자와 그 결과다.
    EditorModeManager* activateInEnter = nullptr;
    ErrorCode activateError = ErrorCode::None;
};

// Enter는 'E', Exit는 'X'를 남긴다.
class RecordingMode final : public EditorMode {
public:
    explicit RecordingMode(ModeLog& log) noexcept : log_(log) {
        ++log_.made;
    }

    ~RecordingMode() noexcept override {
        ++log_.destroyed;
    }

    Result<void> Enter(const editor::PanelServices&) noexcept override {
        log_.Add('E');
        if (log_.activateInEnter != nullptr) {
            const auto activated = log_.activateInEnter->Activate(SelectionModeId);
            log_.activateError = activated ? ErrorCode::None : activated.Error();
        }

        return log_.enterError == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(log_.enterError);
    }

    void Exit() noexcept override {
        log_.Add('X');
    }

private:
    ModeLog& log_;
};

// 빈 셸 재료를 준다(시험 모드는 쓰지 않는다).
void ProvideServices(EditorModeManager& modes) noexcept {
    static const editor::PanelServices services;
    modes.SetServices(Delegate<const editor::PanelServices*()>::CreateLambda(
        []() noexcept { return &services; }));
}

Result<EditorModeToken> RegisterMode(EditorModeManager& modes, ModeLog& log, StringView id,
                                     uint64 command, int32 order) noexcept {
    ModeLog* target = &log;
    return modes.Register(
        {.id = id,
         .displayName = Text(ModeName),
         .command = Guid{TestCommandDomain, command},
         .order = order,
         .make = Delegate<Result<UniquePtr<EditorMode>>(Allocator&)>::CreateLambda(
             [target](Allocator& allocator) noexcept -> Result<UniquePtr<EditorMode>> {
                 if (target->makeError != ErrorCode::None) {
                     return Result<UniquePtr<EditorMode>>::Failure(target->makeError);
                 }

                 auto made = UniquePtr<RecordingMode>::TryMake(allocator, *target);
                 if (!made) {
                     return Result<UniquePtr<EditorMode>>::Failure(made.Error());
                 }

                 return Result<UniquePtr<EditorMode>>::Success(Move(made.Value()));
             })});
}

// 알림을 세는 관찰자다. removeSelf면 활성 모드 알림 안에서 자기를 뗀다.
struct CountingListener final : public EditorModeListener {
    explicit CountingListener(Allocator& allocator) noexcept : previous(allocator) {
    }

    void OnModesChanged(EditorModeManager& modes) noexcept override {
        ++lists;
        listedModes = modes.Count();
        destroyedAtList = log != nullptr ? log->destroyed : 0;
    }

    void OnActiveModeLeaving(EditorModeManager& modes, EditorMode* mode) noexcept override {
        ++leaving;
        leftActive = modes.Active() == mode;
        leftSelection = mode == nullptr;
    }

    void OnActiveModeChanged(EditorModeManager& modes, StringView from) noexcept override {
        ++changes;
        (void)previous.TryAssign(from);
        const auto activated = modes.Activate(SelectionModeId);
        nestedError = activated ? ErrorCode::None : activated.Error();
        if (removeSelf) {
            modes.RemoveListener(*this);
        }
    }

    void OnModeActivationFailed(EditorModeManager&, StringView, ErrorCode error) noexcept override {
        ++failures;
        failure = error;
    }

    void OnUpdateRequested(EditorModeManager&) noexcept override {
        ++updates;
    }

    void OnGizmoModeTaken(EditorModeManager&,
                          const Optional<EditorViewportGizmoMode>& mode) noexcept override {
        ++gizmoModes;
        gizmoMode = mode;
    }

    int32 gizmoModes = 0;
    Optional<EditorViewportGizmoMode> gizmoMode;
    // 있으면 목록 알림 때까지 부서진 모드 수를 적는다.
    const ModeLog* log = nullptr;
    int32 destroyedAtList = 0;
    usize listedModes = 0;
    int32 updates = 0;
    int32 lists = 0;
    int32 leaving = 0;
    int32 changes = 0;
    int32 failures = 0;
    bool leftActive = false;
    // 마지막으로 떠난 것이 Selection이다.
    bool leftSelection = false;
    bool removeSelf = false;
    ErrorCode nestedError = ErrorCode::None;
    ErrorCode failure = ErrorCode::None;
    String previous;
};

} // namespace

TEST(EditorModes_ListOrder) {
    SystemAllocator allocator;
    ModeLog log(allocator);
    EditorModeManager modes(allocator);
    REQUIRE(modes.Count() == 1);
    CHECK(modes.At(0).id == SelectionModeId);
    CHECK(modes.At(0).active);
    CHECK(modes.At(0).displayName != nullptr);
    CHECK(!modes.At(0).icon.IsNull());

    auto late = RegisterMode(modes, log, "Late", 1, 300);
    auto first = RegisterMode(modes, log, "First", 2, 100);
    auto second = RegisterMode(modes, log, "Second", 3, 100);
    // 음수 순서도 Selection보다 앞에 오지 않는다.
    auto negative = RegisterMode(modes, log, "Negative", 4, -5);
    REQUIRE(late && first && second && negative);
    REQUIRE(modes.Count() == 5);
    CHECK(modes.At(0).id == SelectionModeId);
    CHECK(modes.At(1).id == "Negative");
    CHECK(modes.At(2).id == "First");
    CHECK(modes.At(3).id == "Second");
    CHECK(modes.At(4).id == "Late");
    CHECK(modes.At(5).id.IsEmpty());
    // 켜기 전에는 객체를 만들지 않는다.
    CHECK(log.made == 0);

    first.Value().Reset();
    CHECK(!first.Value().IsActive());
    REQUIRE(modes.Count() == 4);
    CHECK(modes.At(2).id == "Second");
}

TEST(EditorModes_RegisterRejects) {
    SystemAllocator allocator;
    ModeLog log(allocator);
    EditorModeManager modes(allocator);
    auto token = RegisterMode(modes, log, "Terrain", 1, 0);
    REQUIRE(token);

    CHECK(RegisterMode(modes, log, "", 2, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(modes.Register(EditorModeDesc{}).Error() == ErrorCode::InvalidArgument);
    // 만드는 함수가 없다.
    CHECK(modes
              .Register({.id = "NoFactory",
                         .displayName = Text(ModeName),
                         .command = Guid{TestCommandDomain, 3}})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(RegisterMode(modes, log, "Terrain", 4, 0).Error() == ErrorCode::AlreadyExists);
    CHECK(RegisterMode(modes, log, "Other", 1, 0).Error() == ErrorCode::AlreadyExists);
    CHECK(RegisterMode(modes, log, SelectionModeId, 5, 0).Error() == ErrorCode::AlreadyExists);
    CHECK(modes.Count() == 2);
}

TEST(EditorModes_SwitchOrderAndReuse) {
    SystemAllocator allocator;
    ModeLog a(allocator);
    ModeLog b(allocator);
    CountingListener listener(allocator);
    EditorModeManager modes(allocator);
    ProvideServices(modes);
    auto first = RegisterMode(modes, a, "A", 1, 0);
    auto second = RegisterMode(modes, b, "B", 2, 1);
    REQUIRE(first && second);
    REQUIRE(modes.AddListener(listener));
    CHECK(modes.AddListener(listener).Error() == ErrorCode::AlreadyExists);

    REQUIRE(modes.Activate("A"));
    CHECK(modes.ActiveId() == "A");
    CHECK(modes.Active() != nullptr);
    CHECK(modes.At(1).active);
    CHECK(!modes.At(0).active);
    CHECK(a.Is("E"));
    CHECK(listener.changes == 1);
    // Selection을 떠날 때도 알린다.
    CHECK(listener.leaving == 1);
    CHECK(listener.leftSelection);
    CHECK(listener.previous.View() == SelectionModeId);
    // 알림 안에서는 모드를 바꾸지 못한다.
    CHECK(listener.nestedError == ErrorCode::Busy);

    // 이미 켜진 모드는 그대로다.
    REQUIRE(modes.Activate("A"));
    CHECK(a.Is("E"));
    CHECK(listener.changes == 1);

    REQUIRE(modes.Activate("B"));
    CHECK(a.Is("EX"));
    CHECK(b.Is("E"));
    CHECK(listener.leaving == 2);
    // 끝내기 전 알림은 아직 켜진 모드로 온다.
    CHECK(listener.leftActive);
    CHECK(!listener.leftSelection);
    CHECK(listener.previous.View() == "A");

    // 다시 켜면 같은 객체를 쓴다.
    REQUIRE(modes.Activate("A"));
    CHECK(a.Is("EXE"));
    CHECK(a.made == 1);

    REQUIRE(modes.Activate(SelectionModeId));
    CHECK(modes.Active() == nullptr);
    CHECK(modes.ActiveId() == SelectionModeId);
    CHECK(a.Is("EXEX"));
    CHECK(a.destroyed == 0);
    CHECK(modes.Activate("Missing").Error() == ErrorCode::NotFound);
    modes.RemoveListener(listener);
}

TEST(EditorModes_FailedStart) {
    SystemAllocator allocator;
    ModeLog a(allocator);
    ModeLog b(allocator);
    CountingListener listener(allocator);
    EditorModeManager modes(allocator);
    ProvideServices(modes);
    auto first = RegisterMode(modes, a, "A", 1, 0);
    auto second = RegisterMode(modes, b, "B", 2, 1);
    REQUIRE(first && second);
    REQUIRE(modes.Activate("A"));
    REQUIRE(modes.AddListener(listener));

    // 객체를 만들지 못하면 앞 모드가 남는다.
    b.makeError = ErrorCode::OutOfMemory;
    CHECK(modes.Activate("B").Error() == ErrorCode::OutOfMemory);
    CHECK(modes.ActiveId() == "A");
    CHECK(a.Is("E"));
    CHECK(listener.changes == 0);
    CHECK(listener.failures == 1);

    // Enter가 실패하면 Selection이고 Exit는 불리지 않는다.
    b.makeError = ErrorCode::None;
    b.enterError = ErrorCode::NotReady;
    CHECK(modes.Activate("B").Error() == ErrorCode::NotReady);
    CHECK(modes.ActiveId() == SelectionModeId);
    CHECK(a.Is("EX"));
    CHECK(b.Is("E"));
    CHECK(listener.changes == 1);
    CHECK(listener.failures == 2);
    CHECK(listener.failure == ErrorCode::NotReady);

    // 까닭이 사라지면 다시 켤 수 있다.
    b.enterError = ErrorCode::None;
    CHECK(modes.Activate("B"));
    CHECK(b.made == 1);
    modes.RemoveListener(listener);
}

TEST(EditorModes_ReleaseActive) {
    SystemAllocator allocator;
    ModeLog log(allocator);
    CountingListener listener(allocator);
    EditorModeManager modes(allocator);
    ProvideServices(modes);
    listener.log = &log;
    REQUIRE(modes.AddListener(listener));
    {
        auto token = RegisterMode(modes, log, "A", 1, 0);
        REQUIRE(token);
        CHECK(listener.lists == 1);
        CHECK(listener.listedModes == 2);
        REQUIRE(modes.Activate("A"));
        EditorModeToken moved = Move(token.Value());
        CHECK(!token.Value().IsActive());
        CHECK(moved.IsActive());
        CHECK(modes.ActiveId() == "A");
    }

    CHECK(log.Is("EX"));
    CHECK(log.destroyed == 1);
    CHECK(modes.ActiveId() == SelectionModeId);
    CHECK(modes.Count() == 1);
    CHECK(listener.lists == 2);
    // 목록에서 빠진 뒤 알리고, 객체는 그 뒤에 부순다.
    CHECK(listener.listedModes == 1);
    CHECK(listener.destroyedAtList == 0);
    CHECK(listener.changes == 2);
    modes.RemoveListener(listener);
}

TEST(EditorModes_ActivateInsideCall) {
    SystemAllocator allocator;
    ModeLog a(allocator);
    ModeLog b(allocator);
    EditorModeManager modes(allocator);
    ProvideServices(modes);
    auto first = RegisterMode(modes, a, "A", 1, 0);
    auto second = RegisterMode(modes, b, "B", 2, 1);
    REQUIRE(first && second);
    REQUIRE(modes.Activate("A"));
    {
        EditorModeCall outer(modes);
        CHECK(outer.Mode() == modes.Active());
        {
            EditorModeCall inner(modes);
            CHECK(modes.Activate("Missing").Error() == ErrorCode::NotFound);
            REQUIRE(modes.Activate("B"));
        }

        // 가장 바깥 범위가 끝날 때까지 그대로다.
        CHECK(modes.ActiveId() == "A");
        CHECK(a.Is("E"));
    }

    CHECK(modes.ActiveId() == "B");
    CHECK(a.Is("EX"));

    // 마지막 요청만 한다.
    {
        EditorModeCall call(modes);
        REQUIRE(modes.Activate("A"));
        REQUIRE(modes.Activate(SelectionModeId));
    }

    CHECK(modes.ActiveId() == SelectionModeId);
    CHECK(a.Is("EX"));
    {
        EditorModeCall call(modes);
        CHECK(call.Mode() == nullptr);
    }

    // Enter 안의 전환은 거부한다.
    a.activateInEnter = &modes;
    REQUIRE(modes.Activate("A"));
    CHECK(a.activateError == ErrorCode::Busy);
    CHECK(modes.ActiveId() == "A");
}

TEST(EditorModes_WorldEnd) {
    SystemAllocator allocator;
    ModeLog log(allocator);
    EditorModeManager modes(allocator);
    ProvideServices(modes);
    auto token = RegisterMode(modes, log, "A", 1, 0);
    REQUIRE(token);
    modes.LeaveForWorldEnd();
    CHECK(log.Is(""));
    REQUIRE(modes.Activate("A"));
    modes.LeaveForWorldEnd();
    CHECK(log.Is("EX"));
    CHECK(modes.ActiveId() == SelectionModeId);
}

TEST(EditorModes_ListenerRemovalInsideNotice) {
    SystemAllocator allocator;
    ModeLog log(allocator);
    CountingListener first(allocator);
    CountingListener second(allocator);
    first.removeSelf = true;
    EditorModeManager modes(allocator);
    ProvideServices(modes);
    auto token = RegisterMode(modes, log, "A", 1, 0);
    REQUIRE(token);
    REQUIRE(modes.AddListener(first) && modes.AddListener(second));
    REQUIRE(modes.Activate("A"));
    // 뗀 관찰자 다음 관찰자도 받는다.
    CHECK(first.changes == 1);
    CHECK(second.changes == 1);
    REQUIRE(modes.Activate(SelectionModeId));
    CHECK(first.changes == 1);
    CHECK(second.changes == 2);
    modes.RemoveListener(second);
}

TEST(EditorModes_BlockAndUpdate) {
    SystemAllocator allocator;
    ModeLog log(allocator);
    CountingListener listener(allocator);
    EditorModeManager modes(allocator);
    auto token = RegisterMode(modes, log, "A", 1, 0);
    REQUIRE(token);
    REQUIRE(modes.AddListener(listener));
    // 셸 재료가 없으면 켤 수 없다. Selection은 된다.
    CHECK(modes.CanEdit());
    CHECK(modes.Activate("A").Error() == ErrorCode::NotReady);
    CHECK(listener.failures == 1);
    CHECK(log.made == 0);
    CHECK(modes.Activate(SelectionModeId));

    ProvideServices(modes);
    EditorModeBlock block = EditorModeBlock::NoLevel;
    EditorModeBlock* value = &block;
    modes.SetBlockQuery(
        Delegate<EditorModeBlock()>::CreateLambda([value]() noexcept { return *value; }));
    CHECK(modes.Activate("A").Error() == ErrorCode::NotReady);
    // Tryout 중에는 켤 수 있지만 편집할 수 없다.
    block = EditorModeBlock::Tryout;
    REQUIRE(modes.Activate("A"));
    CHECK(!modes.CanEdit());
    CHECK(modes.Block() == EditorModeBlock::Tryout);
    block = EditorModeBlock::None;
    CHECK(modes.CanEdit());
    CHECK(listener.updates == 0);
    modes.RequestUpdate();
    CHECK(listener.updates == 1);
    CHECK(listener.gizmoModes == 0);
    modes.TakeGizmoMode(EditorViewportGizmoMode::Scale);
    CHECK(listener.gizmoModes == 1);
    CHECK(listener.gizmoMode == Optional<EditorViewportGizmoMode>(EditorViewportGizmoMode::Scale));
    modes.ReturnGizmoMode();
    CHECK(listener.gizmoModes == 2);
    CHECK(!listener.gizmoMode);
    modes.RemoveListener(listener);
}

TEST(EditorModes_DefaultHooks) {
    SystemAllocator allocator;
    ModeLog log(allocator);
    RecordingMode mode(log);
    editor::EditorViewportView view(allocator, nullptr, editor::EditorViewportType::Perspective);
    CHECK(!mode.OnKey(view, {}));
    CHECK(!mode.OnPress(view, {}));
    CHECK(!mode.OnClick(view, {}));
    CHECK(!mode.OnMarquee(view, {}));
    CHECK(!mode.NeedsTick());
    CHECK(mode.UsesTransformGizmo());
    CHECK(mode.GizmoTarget() == nullptr);
    CHECK(!mode.Cursor(view, {}));
    CHECK(mode.AllowsSelection({}));
    CHECK(mode.EditCommandState(editor::EditorModeEdit::Delete) ==
          editor::EditorModeEditState::Skip);
    CHECK(!mode.Commands());
    CHECK(!mode.HasPanel());
}

} // namespace editor_modes_tests_file
