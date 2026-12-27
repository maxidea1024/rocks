#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/ClassRef.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#include "PackageTrackerTestSupport.h"

// 레벨 스크립트 바꾸기의 되돌리기 시험이다(Docs/Design/LevelScript 11.10절 LS4b1): 만들기·바꾸기·
// 지우기의 undo·redo, 들어오는 참조, 취소, 거부, Transaction 없이 하기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_edit_tests_file {

using editor::RegistryEditing;
using editor::SetLevelScriptRecorded;
using editor::TransactionHistory;
using editor::TransactionScope;
using world_fixture::AbstractLevelScript;
using world_fixture::ColliderLevelScript;
using world_fixture::PlainLevelScript;
using world_fixture::ReferenceProbeComponent;
using world_fixture::TraceLevelScript;

namespace {

constexpr double ScriptEditFrameSeconds = 1.0 / 60.0;

struct ScriptEditBench {
    explicit ScriptEditBench(WorldKind kind = WorldKind::Editor) noexcept
        : types(allocator), modules(types, allocator) {
        ready = RegisterWorldTypes(modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelScriptEdit";
        desc.context = {0x4C534544ull, 1u};
        desc.timeStep = {ScriptEditFrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        world = Move(made.Value());
        auto edits = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                         world->Access());
        editing = Move(edits.Value());
        ready = ready && world->Initialize() && editing->Start();
        level = world->PersistentLevel();
    }

    ~ScriptEditBench() {
        editing.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    template <class T>
    Result<ObjectHandle> Set() noexcept {
        TransactionScope scope(History(), "Set Level Script");
        return SetLevelScriptRecorded(History(), *world, level, ClassRef<LevelScript>::Of<T>());
    }

    Result<ObjectHandle> Remove() noexcept {
        TransactionScope scope(History(), "Remove Level Script");
        return SetLevelScriptRecorded(History(), *world, level, {});
    }

    // Level의 필드와 World의 조회가 모두 script이고 등록까지 끝났으며 actors에 count개가 있는지다.
    bool Shows(ObjectHandle script, usize count) noexcept {
        if (!script.IsNull()) {
            auto state = world->GetActorState(script);
            if (!state || state.Value() != ActorState::Initialized) {
                return false;
            }
        }

        auto field = world->With<Level>(level, [&](Level& value) noexcept {
            return value.LevelScriptActor() == script && value.Actors().Size() == count;
        });
        return field && field.Value() && world->GetLevelScript(level) == script;
    }

    usize ActorCount() noexcept {
        return world
            ->With<Level>(level, [](Level& value) noexcept { return value.Actors().Size(); })
            .Value();
    }

    usize PositionOf(ObjectHandle actor) noexcept {
        return world
            ->With<Level>(level,
                          [&](Level& value) noexcept {
                              usize index = 0;
                              while (index < value.Actors().Size() &&
                                     value.Actors()[index] != actor) {
                                  ++index;
                              }

                              return index;
                          })
            .Value();
    }

    template <class T>
    bool Is(ObjectHandle actor) noexcept {
        return world->With<T>(actor, [](T&) noexcept {}).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
    ObjectHandle level{};
    bool ready = false;
};

} // namespace

TEST(LevelScriptEdit_CreateReplaceRemoveRoundTrip) {
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    TransactionHistory& history = bench.History();
    const usize empty = bench.ActorCount();
    auto first = bench.Set<TraceLevelScript>();
    REQUIRE(first);
    // 레벨 스크립트 뒤에 액터가 있어 자리를 볼 수 있다.
    auto after = bench.world->SpawnActor<Actor>();
    REQUIRE(after);
    const usize firstPosition = bench.PositionOf(first.Value());
    auto second = bench.Set<PlainLevelScript>();
    REQUIRE(second);
    CHECK(second.Value() != first.Value() && bench.Shows(second.Value(), empty + 2));
    auto removed = bench.Remove();
    REQUIRE(removed);
    CHECK(removed.Value().IsNull() && bench.Shows({}, empty + 1));
    REQUIRE(history.UndoCount() == 3);

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(bench.Shows(second.Value(), empty + 2) && bench.Is<PlainLevelScript>(second.Value()));
        REQUIRE(history.Undo());
        CHECK(bench.Shows(first.Value(), empty + 2) && bench.Is<TraceLevelScript>(first.Value()));
        CHECK(bench.PositionOf(first.Value()) == firstPosition);
        REQUIRE(history.Undo());
        CHECK(bench.Shows({}, empty + 1));
        REQUIRE(history.Redo());
        CHECK(bench.Shows(first.Value(), empty + 2));
        CHECK(bench.PositionOf(first.Value()) == firstPosition);
        REQUIRE(history.Redo());
        CHECK(bench.Shows(second.Value(), empty + 2));
        CHECK(bench.PositionOf(second.Value()) == empty + 1);
        REQUIRE(history.Redo());
        CHECK(bench.Shows({}, empty + 1));
    }
}

// 옛것을 가리키던 강한 참조는 끊기고 undo가 되살린다. 새것으로 옮기지 않는다. weak 참조는 되살린
// 같은 handle로 풀린다.
TEST(LevelScriptEdit_ReferencesComeBack) {
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    World& world = *bench.world;
    auto script = bench.Set<PlainLevelScript>();
    auto holder = world.SpawnActor<Actor>();
    REQUIRE(script && holder);
    auto probe = world.AddComponent<ReferenceProbeComponent>(holder.Value());
    REQUIRE(probe);
    REQUIRE(world.With<ReferenceProbeComponent>(
        probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
            CHECK(world.Objects().SetReference(world.Access(), probe.Value(), value.strong,
                                               script.Value()));
            value.weak = WeakObjectRef<Object>(script.Value());
        }));
    const auto points = [&](ObjectHandle strong, ObjectHandle weak) noexcept {
        auto read = world.With<ReferenceProbeComponent>(
            probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
                return value.strong.Handle() == strong && value.weak.Handle() == weak;
            });
        return read && read.Value();
    };
    REQUIRE(points(script.Value(), script.Value()));
    REQUIRE(bench.Set<TraceLevelScript>());
    CHECK(points({}, script.Value()));
    REQUIRE(bench.History().Undo());
    CHECK(points(script.Value(), script.Value()));
    CHECK(world.GetLevelScript(bench.level) == script.Value());
}

// 새것을 만들지 못하면 옛것을 지운 기록만 남고, 취소하면 돌아온다.
TEST(LevelScriptEdit_CancelRestoresAfterAFailedCreate) {
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    auto script = bench.Set<PlainLevelScript>();
    REQUIRE(script);
    const usize count = bench.ActorCount();
    {
        TransactionScope scope(bench.History(), "Set Level Script");
        auto set = SetLevelScriptRecorded(bench.History(), *bench.world, bench.level,
                                          ClassRef<LevelScript>::Of<ColliderLevelScript>());
        CHECK(!set && set.Error() == ErrorCode::InvalidArgument);
        CHECK(bench.world->GetLevelScript(bench.level).IsNull());
        REQUIRE(scope.Cancel());
    }

    // 만들다 실패한 것은 다음 정리 때 목록에서 빠진다.
    REQUIRE(bench.world->Settle());
    CHECK(bench.Shows(script.Value(), count) && bench.History().UndoCount() == 1);
}

// 한 Transaction 안에서 여러 번 바꿔도 한 번에 되돌아간다.
TEST(LevelScriptEdit_SeveralChangesInOneTransaction) {
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    TransactionHistory& history = bench.History();
    auto first = bench.Set<PlainLevelScript>();
    REQUIRE(first);
    const usize count = bench.ActorCount();
    const auto change = [&bench, &history](bool cancel) noexcept {
        TransactionScope scope(history, "Change Twice");
        const auto traced = ClassRef<LevelScript>::Of<TraceLevelScript>();
        const auto plain = ClassRef<LevelScript>::Of<PlainLevelScript>();
        CHECK(SetLevelScriptRecorded(history, *bench.world, bench.level, traced));
        CHECK(SetLevelScriptRecorded(history, *bench.world, bench.level, {}));
        auto last = SetLevelScriptRecorded(history, *bench.world, bench.level, plain);
        CHECK(last && (!cancel || scope.Cancel()));
        return last ? last.Value() : ObjectHandle{};
    };
    (void)change(true);
    CHECK(bench.Shows(first.Value(), count) && history.UndoCount() == 1);
    const ObjectHandle last = change(false);
    REQUIRE(history.UndoCount() == 2);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(bench.Shows(last, count));
        REQUIRE(history.Undo());
        CHECK(bench.Shows(first.Value(), count));
        REQUIRE(history.Redo());
    }

    CHECK(bench.Shows(last, count));
}

// 레벨 스크립트의 root에 붙은 다른 액터는 떨어졌다가 undo에서 다시 붙는다.
TEST(LevelScriptEdit_AttachedActorComesBack) {
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    World& world = *bench.world;
    auto script = bench.Set<PlainLevelScript>();
    auto other = world.SpawnActor<Actor>();
    REQUIRE(script && other);
    auto root = world.AddComponent<SceneComponent>(script.Value());
    auto child = world.AddComponent<SceneComponent>(other.Value());
    REQUIRE(root && child);
    REQUIRE(world.With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        CHECK(value.AttachTo(root.Value()));
    }));
    const auto parent = [&world, &child]() noexcept {
        return world
            .With<SceneComponent>(child.Value(),
                                  [](SceneComponent& value) noexcept { return value.Parent(); })
            .Value();
    };
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(bench.Remove());
        CHECK(parent().IsNull());
        REQUIRE(bench.History().Undo());
        CHECK(parent() == root.Value());
    }
}

// 기록 밖에서 다른 레벨 스크립트를 만들었으면 되살리기를 건너뛰고, 그 앞의 기록까지 갈 수 있다.
TEST(LevelScriptEdit_UnrecordedScriptDoesNotBlockUndo) {
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    TransactionHistory& history = bench.History();
    ObjectHandle spawned{};
    {
        TransactionScope scope(history, "Add Actor");
        auto made = editor::SpawnActorRecorded<Actor>(history, *bench.world);
        REQUIRE(made);
        spawned = made.Value();
    }

    REQUIRE(bench.Set<PlainLevelScript>());
    REQUIRE(bench.Set<TraceLevelScript>());
    auto outside =
        bench.world->SetLevelScript(bench.level, ClassRef<LevelScript>::Of<PlainLevelScript>());
    REQUIRE(outside);
    REQUIRE(bench.world->Settle());
    while (history.UndoCount() > 0) {
        REQUIRE(history.Undo());
        CHECK(bench.world->GetLevelScript(bench.level) == outside.Value());
    }

    CHECK(!bench.world->HasActor(spawned));
}

// 레벨의 패키지가 dirty가 된다.
TEST(LevelScriptEdit_MarksTheLevelPackage) {
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    editor::package_tracker_test::TestPackageTracker tracker;
    const AssetId package = editor::package_tracker_test::TestPackageId(1);
    REQUIRE(tracker.Open(package) && tracker.Assign(bench.level, package));
    bench.History().SetPackageTracker(&tracker);
    REQUIRE(bench.Set<PlainLevelScript>());
    CHECK(tracker.Dirty(package));
    REQUIRE(bench.History().Undo());
    CHECK(!tracker.Dirty(package));
    bench.History().SetPackageTracker(nullptr);
}

// 기록 없이 바꾸다가 실패해도 표시한 패키지를 바로 알린다. 다음 변경의 알림에 섞이지 않는다.
TEST(LevelScriptEdit_FailedUnrecordedChangeReportsItsPackage) {
    struct UnrecordedLog final : editor::TransactionListener {
        void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override {
            if (event.kind == editor::TransactionEventKind::Unrecorded) {
                ++events;
                packages = event.packages.Size();
                last = event.packages.IsEmpty() ? AssetId{} : event.packages[0];
            }
        }

        uint32 events = 0;
        usize packages = 0;
        AssetId last{};
    };
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    auto script = bench.Set<PlainLevelScript>();
    REQUIRE(script);
    editor::package_tracker_test::TestPackageTracker tracker;
    const AssetId package = editor::package_tracker_test::TestPackageId(1);
    REQUIRE(tracker.Open(package) && tracker.Assign(script.Value(), package));
    bench.History().SetPackageTracker(&tracker);
    UnrecordedLog log;
    REQUIRE(bench.History().AddListener(log));
    auto set = SetLevelScriptRecorded(bench.History(), *bench.world, bench.level,
                                      ClassRef<LevelScript>::Of<ColliderLevelScript>());
    CHECK(!set && set.Error() == ErrorCode::InvalidArgument);
    CHECK(log.events == 1 && log.packages == 1 && log.last == package);
    CHECK(tracker.Dirty(package));
    // 패키지를 표시하지 않은 다음 변경에는 아무것도 실리지 않는다.
    bench.History().NoteUnrecorded();
    CHECK(log.events == 2 && log.packages == 0);
    bench.History().RemoveListener(log);
    bench.History().SetPackageTracker(nullptr);
    REQUIRE(bench.world->Settle());
}

TEST(LevelScriptEdit_RefusalsChangeNothing) {
    {
        ScriptEditBench game(WorldKind::Game);
        REQUIRE(game.ready);
        CHECK(game.Set<PlainLevelScript>().Error() == ErrorCode::Unsupported);
    }

    ScriptEditBench bench;
    REQUIRE(bench.ready);
    // 없는 것을 지우면 아무것도 기록하지 않는다.
    auto nothing = bench.Remove();
    CHECK(nothing && nothing.Value().IsNull() && bench.History().UndoCount() == 0);
    auto script = bench.Set<PlainLevelScript>();
    REQUIRE(script);
    const usize count = bench.ActorCount();
    CHECK(bench.Set<AbstractLevelScript>().Error() == ErrorCode::InvalidArgument);
    {
        TransactionScope scope(bench.History(), "Set Level Script");
        CHECK(SetLevelScriptRecorded(bench.History(), *bench.world, ObjectHandle{},
                                     ClassRef<LevelScript>::Of<PlainLevelScript>())
                  .Error() == ErrorCode::StaleHandle);
    }

    CHECK(bench.Shows(script.Value(), count) && bench.History().UndoCount() == 1);
}

TEST(LevelScriptEdit_WorksWithoutATransaction) {
    ScriptEditBench bench;
    REQUIRE(bench.ready);
    const usize empty = bench.ActorCount();
    const auto set = [&bench](const ClassRef<LevelScript>& scriptClass) noexcept {
        auto made = SetLevelScriptRecorded(bench.History(), *bench.world, bench.level, scriptClass);
        CHECK(bench.world->Settle());
        return made;
    };
    auto first = set(ClassRef<LevelScript>::Of<PlainLevelScript>());
    REQUIRE(first);
    CHECK(bench.Shows(first.Value(), empty + 1));
    auto second = set(ClassRef<LevelScript>::Of<TraceLevelScript>());
    REQUIRE(second);
    CHECK(bench.Shows(second.Value(), empty + 1));
    REQUIRE(set({}));
    CHECK(bench.Shows({}, empty) && bench.History().UndoCount() == 0);
}

} // namespace level_script_edit_tests_file

#endif
