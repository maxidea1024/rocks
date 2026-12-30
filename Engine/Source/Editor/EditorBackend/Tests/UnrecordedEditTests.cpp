#include "PackageTrackerTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/Transactions/UnrecordedEditScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 기록 없는 편집 구간 시험이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.17절 PS1 — 지형
// TNR18): 여는 조건(Busy — 적용 중·준비 구간 포함), 구간 안 Begin·Undo·Redo·Reset·CheckIdle Busy,
// Transaction 밖 값 편집·구조 진입의 Warning 없음과 패키지 dirty, 닫을 때 Unrecorded 통지 하나, 빈
// 구간, redo 목록 유지, 통지 구독자 안 열기, HasPackageTracker.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace unrecorded_edit_tests_file {

using editor::AddComponentRecorded;
using editor::ObjectReplaceScope;
using editor::RegistryEditing;
using editor::TransactionEvent;
using editor::TransactionEventKind;
using editor::TransactionHistory;
using editor::TransactionListener;
using editor::TransactionScope;
using editor::UnrecordedEditScope;
using editor::package_tracker_test::TestPackageId;
using editor::package_tracker_test::TestPackageTracker;
using world_fixture::CommandProbeComponent;

namespace {

constexpr double UnrecordedFrameSeconds = 1.0 / 60.0;
constexpr uint64 UnrecordedPackageLow = 18;
constexpr int32 FirstCount = 3;
constexpr int32 SecondCount = 9;
// Transaction 밖 편집 Warning의 공통 부분이다(TransactionHistory.cpp·StructuralEdits.cpp).
constexpr StringView OutsideTransactionText = "outside a transaction";

template <class T>
ErrorCode UnrecordedErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 편집 World 하나와 편집 기반, count를 가진 probe다(소멸: 편집 기반 → World → 등록).
struct UnrecordedFixture {
    UnrecordedFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "UnrecordedEdit";
        desc.context = {0x554E5245ull, 1u};
        desc.timeStep = {UnrecordedFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access());
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~UnrecordedFixture() {
        editing.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !editing || !world->Initialize() || !editing->Start()) {
            return false;
        }

        auto spawned = world->SpawnActor<Actor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = world->AddComponent<CommandProbeComponent>(actor);
        if (!added) {
            return false;
        }

        probe = added.Value();
        auto lease = types.Acquire(TypeIdOf<CommandProbeComponent>());
        return lease && ParsePropertyPath(lease.Value(), StringView("count"), countPath);
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    // probe의 count를 value로 바꾼다(편집 기반을 거친다 — Transaction이 없으면 기록 밖 편집).
    bool SetCount(int32 value) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle objects[] = {probe};
        auto edited = EditField(world->Objects(), world->Access(), objects, countPath.View(), field,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    int32 Count() noexcept {
        auto read = world->With<CommandProbeComponent>(
            probe, [](CommandProbeComponent& value) noexcept { return value.count; });
        return read ? read.Value() : -1;
    }

    // actor와 probe를 package에 두고 추적기를 건다.
    bool Track(TestPackageTracker& tracker, AssetId package) noexcept {
        if (!tracker.Open(package) || !tracker.Assign(actor, package) ||
            !tracker.Assign(probe, package)) {
            return false;
        }

        History().SetPackageTracker(&tracker);
        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
    ObjectHandle actor{};
    ObjectHandle probe{};
    PropertyPathBuffer countPath;
};

// Unrecorded 통지를 센다(마지막 통지의 패키지가 watched인지도).
class UnrecordedEventProbe final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind != TransactionEventKind::Unrecorded) {
            return;
        }

        ++unrecorded;
        watchedListed = false;
        for (const AssetId& package : event.packages) {
            watchedListed = watchedListed || package == watched;
        }
    }

    uint32 unrecorded = 0;
    AssetId watched{};
    bool watchedListed = false;
};

// UndoApplied 구독자 안에서 구간을 열고 count를 쓴다(지형 병합 처리 자리).
class UndoMergeProbe final : public TransactionListener {
public:
    explicit UndoMergeProbe(UnrecordedFixture& owner) noexcept : fixture(owner) {
    }

    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind != TransactionEventKind::UndoApplied) {
            return;
        }

        auto scope = fixture.History().BeginUnrecorded();
        attempted = true;
        opened = UnrecordedErrorOf(scope);
        if (scope) {
            wrote = fixture.SetCount(SecondCount);
            scope.Value().Reset();
        }
    }

    UnrecordedFixture& fixture;
    bool attempted = false;
    ErrorCode opened = ErrorCode::None;
    bool wrote = false;
};

// undo 적용 중(편집 관찰자 OnUndoApplied 안) 구간을 열어 본다.
class ApplyingOpenProbe final : public EditObserver {
public:
    explicit ApplyingOpenProbe(TransactionHistory& owner) noexcept : history(owner) {
    }

    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    void OnUndoApplied(const EditBatch& batch) noexcept override {
        (void)batch;
        attempted = true;
        opened = UnrecordedErrorOf(history.BeginUnrecorded());
    }

    TransactionHistory& history;
    bool attempted = false;
    ErrorCode opened = ErrorCode::None;
};

// Transaction 밖 편집 Warning을 센다.
class OutsideWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == "EditorBackend" && event.level == LogLevel::Warning &&
            event.message.Contains(OutsideTransactionText)) {
            ++outside;
        }

        return Result<void>::Success();
    }

    uint32 outside = 0;
};

// Warning을 잡는 Manual LogSystem이다(시험 하나 동안 설치).
struct UnrecordedLogs {
    UnrecordedLogs() noexcept : logs(allocator, MakeConfig()) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        return logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    }

    SystemAllocator allocator;
    OutsideWarningSink sink;
    LogSystem logs;
};

} // namespace

// 40.17절 2: 열린 Transaction·객체 교체 구간·열린 편집·이미 열린 구간이면 Busy다. 옮긴 구간이
// 닫기를 맡는다.
TEST(UnrecordedEdit_OpenConditions) {
    UnrecordedFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Open");
        CHECK(UnrecordedErrorOf(history.BeginUnrecorded()) == ErrorCode::Busy);
    }

    {
        ObjectReplaceScope replace(history);
        REQUIRE(replace.IsOpen());
        CHECK(UnrecordedErrorOf(history.BeginUnrecorded()) == ErrorCode::Busy);
    }

    const ObjectHandle targets[] = {fixture.probe};
    const EditItem items[] = {{fixture.countPath.View(), EditChangeKind::Interactive}};
    auto drag = InteractiveEdit::Begin(fixture.world->Objects(), fixture.world->Access(),
                                       EditRequest{targets, items, EditOrigin::User});
    REQUIRE(drag);
    CHECK(UnrecordedErrorOf(history.BeginUnrecorded()) == ErrorCode::Busy);
    REQUIRE(drag.Value().Cancel());

    auto first = history.BeginUnrecorded();
    REQUIRE(first);
    CHECK(history.IsUnrecordedOpen() && first.Value().IsOpen());
    CHECK(UnrecordedErrorOf(history.BeginUnrecorded()) == ErrorCode::Busy);
    UnrecordedEditScope moved = Move(first.Value());
    CHECK(moved.IsOpen() && !first.Value().IsOpen() && history.IsUnrecordedOpen());
    moved.Reset();
    CHECK(!history.IsUnrecordedOpen() && !moved.IsOpen());
    moved.Reset();
    auto again = history.BeginUnrecorded();
    CHECK(again && history.IsUnrecordedOpen());
}

// 40.17절 2·4(개정 36): undo 적용 중(편집 관찰자 OnUndoApplied 안)과 준비 구간 안에서는 Busy다.
// 준비 구간을 닫으면 다시 열린다.
TEST(UnrecordedEdit_BusyWhileApplyingOrPreparing) {
    UnrecordedFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Count");
        REQUIRE(fixture.SetCount(FirstCount));
    }

    ApplyingOpenProbe probe(history);
    REQUIRE(fixture.editing->Observers().Add(probe));
    const bool undone = static_cast<bool>(history.Undo());
    fixture.editing->Observers().Remove(probe);
    REQUIRE(undone);
    CHECK(probe.attempted && probe.opened == ErrorCode::Busy);
    CHECK(!history.IsUnrecordedOpen());

    REQUIRE(history.BeginSpawnPrepare());
    CHECK(UnrecordedErrorOf(history.BeginUnrecorded()) == ErrorCode::Busy);
    REQUIRE(history.EndSpawnPrepare());
    auto scope = history.BeginUnrecorded();
    CHECK(scope && history.IsUnrecordedOpen());
}

// 40.17절 2: 구간 안의 Begin·Undo·Redo·Reset·CheckIdle은 Busy이고, 닫으면 다시 된다.
TEST(UnrecordedEdit_BlocksHistoryOperations) {
    UnrecordedFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Count");
        REQUIRE(fixture.SetCount(FirstCount));
    }

    REQUIRE(history.Undo());
    REQUIRE(history.CanUndo().allowed == false);
    auto scope = history.BeginUnrecorded();
    REQUIRE(scope);
    CHECK(UnrecordedErrorOf(history.Begin("Inside")) == ErrorCode::Busy);
    CHECK(UnrecordedErrorOf(history.Redo()) == ErrorCode::Busy);
    CHECK(UnrecordedErrorOf(history.Undo()) == ErrorCode::Busy);
    CHECK(UnrecordedErrorOf(history.Reset()) == ErrorCode::Busy);
    CHECK(UnrecordedErrorOf(history.CheckIdle()) == ErrorCode::Busy);
    CHECK(!history.CanRedo().allowed);
    scope.Value().Reset();
    CHECK(history.CheckIdle().IsOk() && history.CanRedo().allowed);
    REQUIRE(history.Redo());
    CHECK(fixture.Count() == FirstCount);
}

// 40.17절 2: 구간 안의 Transaction 밖 값 편집·구조 진입은 Warning 없이 패키지를 dirty로 두고, 닫을
// 때 Unrecorded 통지 하나(패키지 실림)를 낸다. 구간 밖 같은 편집은 Warning이다. redo 목록은
// 그대로다.
TEST(UnrecordedEdit_EditsWithoutWarningOneEvent) {
    UnrecordedLogs capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);
    UnrecordedFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    TestPackageTracker tracker;
    const AssetId package = TestPackageId(UnrecordedPackageLow);
    REQUIRE(fixture.Track(tracker, package));
    UnrecordedEventProbe events;
    events.watched = package;
    REQUIRE(history.AddListener(events));
    {
        TransactionScope scope(history, "Count");
        REQUIRE(fixture.SetCount(FirstCount));
    }

    REQUIRE(history.Undo());
    tracker.Save(package);
    REQUIRE(!tracker.Dirty(package));

    auto scope = history.BeginUnrecorded();
    REQUIRE(scope);
    REQUIRE(fixture.SetCount(SecondCount));
    auto first =
        AddComponentRecorded<CommandProbeComponent>(history, *fixture.world, fixture.actor);
    auto second =
        AddComponentRecorded<CommandProbeComponent>(history, *fixture.world, fixture.actor);
    REQUIRE(first && second);
    CHECK(tracker.Dirty(package));
    CHECK(events.unrecorded == 0);
    scope.Value().Reset();
    (void)capture.logs.Pump();
    CHECK(events.unrecorded == 1 && events.watchedListed);
    CHECK(capture.sink.outside == 0);
    CHECK(fixture.Count() == SecondCount);
    CHECK(history.UndoCount() == 0 && history.CanRedo().allowed);

    // 구간 밖의 같은 편집은 Warning이다(비교 기준).
    REQUIRE(fixture.SetCount(FirstCount));
    (void)capture.logs.Pump();
    CHECK(capture.sink.outside == 1);
    history.RemoveListener(events);
    history.SetPackageTracker(nullptr);
}

// 40.17절 2: 아무것도 하지 않은 구간은 통지가 없다.
TEST(UnrecordedEdit_EmptyScopeHasNoEvent) {
    UnrecordedFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    UnrecordedEventProbe events;
    REQUIRE(history.AddListener(events));
    {
        auto scope = history.BeginUnrecorded();
        REQUIRE(scope);
    }

    CHECK(events.unrecorded == 0 && !history.IsUnrecordedOpen());
    history.RemoveListener(events);
}

// 40.17절 2: UndoApplied 구독자 안에서 구간을 열어 기록 없이 쓸 수 있다(적용이 끝나고 Transaction이
// 닫힌 뒤 알린다). 그 쓰기는 undo 목록에 들지 않는다.
TEST(UnrecordedEdit_OpensInsideUndoListener) {
    UnrecordedFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    UnrecordedEventProbe events;
    UndoMergeProbe merge(fixture);
    REQUIRE(history.AddListener(events));
    REQUIRE(history.AddListener(merge));
    {
        TransactionScope scope(history, "Count");
        REQUIRE(fixture.SetCount(FirstCount));
    }

    REQUIRE(history.Undo());
    CHECK(merge.attempted && merge.opened == ErrorCode::None && merge.wrote);
    CHECK(fixture.Count() == SecondCount);
    CHECK(events.unrecorded == 1);
    CHECK(history.UndoCount() == 0 && history.CanRedo().allowed);
    history.RemoveListener(merge);
    history.RemoveListener(events);
}

// 40.17절 3: 추적기가 걸렸는지다.
TEST(UnrecordedEdit_HasPackageTracker) {
    UnrecordedFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    CHECK(!history.HasPackageTracker());
    TestPackageTracker tracker;
    history.SetPackageTracker(&tracker);
    CHECK(history.HasPackageTracker());
    history.SetPackageTracker(nullptr);
    CHECK(!history.HasPackageTracker());
}

} // namespace unrecorded_edit_tests_file

#endif
