#include <Base/Compiler.h>

// 놓인 묶음 Actor를 제자리에서 다시 묶는 동작의 시험이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.9절 — 화면 없이): 만들기와 되돌리기, 원본이 바뀐 뒤, 같은 내용과
// 억지, 사람이 붙인 것, 거부와 실패, 저장하고 다시 열기.
#if ROCKS_WITH_EDITOR_DATA

#include "EditorLevelSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/MeshBatchActions.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelMeshBatching/LevelMeshBatchContents.h>
#include <Prefab/PrefabModule.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

using namespace rocks;

namespace mesh_batch_actions_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::ComponentEditTarget;
using editor::MeshBatchActions;
using editor::MeshBatchRebuildInput;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;

namespace {

// 색인에 없는 메시다. 묶기는 값만 본다.
constexpr uint64 ChairMesh = 5761;
constexpr uint64 TableMesh = 5762;
constexpr ContextId SourceContext{0x4d42414354ull, 1};
constexpr ContextId RebuildContext{0x4d42414354ull, 2};
constexpr double PlaceStep = 100.0;

Transform Place(int32 index) noexcept {
    return Transform(Quatd::Identity(), Vec3d(PlaceStep * double(index), 0.0, 0.0), Vec3d::One());
}

bool RegisterBatchTypes(ModuleRegistration& modules) noexcept {
    return RegisterPrefabTypes(modules).IsOk() && RegisterWorldIntegrationTypes(modules).IsOk();
}

// 구운 컴포넌트 하나의 모습이다.
struct BakedPart {
    ObjectHandle component;
    AssetId mesh;
    int32 instances = 0;
    bool isAttached = false;

    bool operator==(const BakedPart& other) const noexcept {
        return component == other.component && mesh == other.mesh && instances == other.instances &&
               isAttached == other.isAttached;
    }
};

// 원본은 Other 레벨이고, 열린 Main 레벨에 묶음 Actor 하나가 있다.
struct RebuildScene {
    explicit RebuildScene(AssetEnv& env) noexcept : RebuildScene(env, env.allocator) {
    }

    // session은 편집 세션(World와 기록)이 쓰는 할당기다.
    RebuildScene(AssetEnv& env, Allocator& session) noexcept
        : env(env), allocator(env.allocator), scene(env), report(env.allocator) {
        scene.extraTypes = &RegisterBatchTypes;
        scene.sessionAllocator = &session;
        if (!scene.Start(env) || !scene.levels->Open(FixedId(MainLevelId)) ||
            !AddToSource({ChairMesh, TableMesh, ChairMesh})) {
            return;
        }

        SpawnParams params;
        params.level = scene.levels->Level();
        params.transform = Place(7);
        actor = scene.levels->StructureCommands()
                    .SpawnActor(scene.Header(), GeneratedType<LevelMeshBatchActor>::Id(), params)
                    .created;
        ready = !actor.IsNull() && SetSource(FixedId(OtherLevelId));
    }

    World& Level() noexcept {
        return *scene.levels->GetWorld();
    }

    editor::WorldDocument& Document() noexcept {
        return *scene.levels->Document();
    }

    usize Records() noexcept {
        return Document().History().UndoCount();
    }

    bool SetSource(AssetId source) noexcept {
        return static_cast<bool>(
            Level().With<LevelMeshBatchActor>(actor, [&](LevelMeshBatchActor& value) noexcept {
                return value.sourceLevel.TryAssign(source, StringView());
            }));
    }

    Guid Key() noexcept {
        auto key = Level().With<LevelMeshBatchActor>(
            actor, [](LevelMeshBatchActor& value) noexcept { return value.batchKey; });
        return key ? key.Value() : Guid{};
    }

    // 원본 레벨을 고쳐 저장한다. 편집 세션의 패키지 집합을 쓴다.
    template <class Fn>
    bool EditSource(Fn&& fn) noexcept {
        EditorPackageSet& packages = scene.base.session.Packages();
        EditorLevelWorldDesc desc;
        desc.packages = &packages;
        desc.types = &env.types;
        desc.names = &env.names;
        desc.name = "MeshBatchSource";
        desc.context = SourceContext;
        EditorLevelWorld world(allocator);
        if (!world.Open(desc)) {
            return false;
        }

        auto opened = world.OpenLevel(FixedId(OtherLevelId), true, nullptr);
        if (!opened || !fn(world.Get(), opened.Value().level) || !world.Get().Settle()) {
            return false;
        }

        auto scope = scene.base.session.BeginWrite();
        return scope && SaveLevel(allocator, packages, scope.Value().Lock(), world.Get(),
                                  opened.Value().level, FixedId(OtherLevelId))
                            .IsOk();
    }

    bool AddToSource(std::initializer_list<uint64> meshes) noexcept {
        return EditSource([&](World& world, ObjectHandle level) noexcept {
            int32 index = 0;
            for (const uint64 mesh : meshes) {
                auto made =
                    world.SpawnActor<StaticMeshActor>(SpawnParams::At(Place(index++), level));
                SoftObjectRef<StaticMesh> reference(allocator);
                if (!made || !reference.TryAssign(FixedId(mesh), StringView())) {
                    return false;
                }

                ObjectHandle root;
                (void)world.With<Actor>(
                    made.Value(), [&](Actor& value) noexcept { root = value.RootComponent(); });
                if (!world.With<StaticMeshComponent>(root,
                                                     [&](StaticMeshComponent& value) noexcept {
                                                         return value.SetStaticMesh(reference);
                                                     })) {
                    return false;
                }
            }

            return true;
        });
    }

    ComponentEditTarget Target() noexcept {
        return {.allocator = working != nullptr ? working : &allocator,
                .world = &Level(),
                .document = &Document(),
                .commands = &scene.levels->Commands(),
                .structure = &scene.levels->StructureCommands()};
    }

    CommandResult Rebuild(bool force = false) noexcept {
        return RebuildAt(actor, Document().Revision(), force);
    }

    CommandResult RebuildAt(ObjectHandle target, uint64 revision, bool force) noexcept {
        MeshBatchRebuildInput input;
        input.packages = &scene.base.session.Packages();
        input.names = &env.names;
        input.context = RebuildContext;
        input.force = force;
        return MeshBatchActions::Rebuild(Target(), revision, target, input, report, nullptr);
    }

    // 구운 컴포넌트를 Actor의 목록 순서로 읽는다.
    Array<BakedPart> Baked() noexcept {
        Array<BakedPart> out(allocator);
        const ObjectHandle root = scene.RootOf(actor);
        for (const ObjectHandle component : Components()) {
            auto isBaked = IsBakedMeshBatchComponent(allocator, Level(), component);
            CHECK(isBaked);
            if (!isBaked || !isBaked.Value()) {
                continue;
            }

            BakedPart part;
            part.component = component;
            CHECK(Level().With<InstancedStaticMeshComponent>(
                component, [&](InstancedStaticMeshComponent& value) noexcept {
                    part.mesh = value.GetStaticMesh().asset;
                    part.instances = value.GetInstanceCount();
                    part.isAttached = value.Parent() == root;
                }));
            CHECK(out.TryPushBack(part));
        }

        return out;
    }

    Array<ObjectHandle> Components() noexcept {
        Array<ObjectHandle> out(allocator);
        CHECK(Level().With<Actor>(
            actor, [&](Actor& value) noexcept { return out.TryAppend(value.Components()); }));
        return out;
    }

    // mesh 묶음의 인스턴스 수다(붙어 있지 않거나 없으면 -1).
    int32 CountOf(uint64 mesh) noexcept {
        for (const BakedPart& part : Baked()) {
            if (part.mesh == FixedId(mesh)) {
                return part.isAttached ? part.instances : -1;
            }
        }

        return -1;
    }

    AssetEnv& env;
    Allocator& allocator;
    LevelScene scene;
    MeshBatchReport report;
    ObjectHandle actor;
    // null이 아니면 동작이 쓰는 할당기다.
    Allocator* working = nullptr;
    bool ready = false;
};

bool IsSame(const Array<BakedPart>& left, const Array<BakedPart>& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

} // namespace

TEST(MeshBatchActions_BuildsAndUndoes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebuildScene setup(env);
    REQUIRE(setup.ready);
    const usize records = setup.Records();
    REQUIRE(setup.Rebuild().IsSuccess());
    CHECK(!setup.report.isUpToDate);
    CHECK((setup.report.batches == 2 && setup.report.instances == 3));
    CHECK(setup.Records() == records + 1);
    CHECK(setup.Document().History().NextUndoTitle() == MeshBatchActions::RebuildTitle);
    CHECK((setup.CountOf(ChairMesh) == 2 && setup.CountOf(TableMesh) == 1));
    const Array<BakedPart> built = setup.Baked();
    const Guid key = setup.Key();
    CHECK((built.Size() == 2 && key != Guid{}));

    // 인스턴스는 Actor의 자리를 따른다.
    for (const BakedPart& part : built) {
        CHECK(setup.Level().With<InstancedStaticMeshComponent>(
            part.component, [](InstancedStaticMeshComponent& value) noexcept {
                CHECK(value.RelativeTransform().translation == Vec3d::Zero());
                auto placed = value.TryWorldTransform();
                CHECK((placed && placed.Value().translation == Place(7).translation));
            }));
    }

    // 원본이 바뀌면 옛 컴포넌트를 지우고 새로 만든다.
    REQUIRE(setup.AddToSource({ChairMesh}));
    REQUIRE(setup.Rebuild().IsSuccess());
    CHECK(setup.Records() == records + 2);
    CHECK((setup.CountOf(ChairMesh) == 3 && setup.CountOf(TableMesh) == 1));
    const Array<BakedPart> changed = setup.Baked();
    CHECK(setup.Key() != key);

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(setup.Document().History().Undo());
        CHECK((IsSame(setup.Baked(), built) && setup.Key() == key));
        REQUIRE(setup.Document().History().Undo());
        CHECK((setup.Baked().IsEmpty() && setup.Key() == Guid{}));
        REQUIRE(setup.Document().History().Redo());
        CHECK((IsSame(setup.Baked(), built) && setup.Key() == key));
        REQUIRE(setup.Document().History().Redo());
        CHECK((IsSame(setup.Baked(), changed) && setup.Key() != key));
    }
}

TEST(MeshBatchActions_SameContentIsNotRebuilt) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebuildScene setup(env);
    REQUIRE((setup.ready && setup.Rebuild().IsSuccess()));
    const Array<BakedPart> built = setup.Baked();
    const usize records = setup.Records();
    REQUIRE(setup.Rebuild().IsSuccess());
    CHECK(setup.report.isUpToDate);
    CHECK((setup.Records() == records && IsSame(setup.Baked(), built)));

    // 구운 컴포넌트를 지워도 내용은 같다. 억지로 다시 묶으면 돌아온다.
    REQUIRE(built.Size() == 2);
    const ObjectHandle first[] = {built[0].component};
    REQUIRE(setup.scene.levels->StructureCommands()
                .DestroyObjects(setup.scene.Header(), first)
                .IsSuccess());
    REQUIRE(setup.Rebuild().IsSuccess());
    CHECK((setup.report.isUpToDate && setup.Baked().Size() == 1));
    REQUIRE(setup.Rebuild(true).IsSuccess());
    CHECK(!setup.report.isUpToDate);
    CHECK((setup.CountOf(ChairMesh) == 2 && setup.CountOf(TableMesh) == 1));
}

// 사람이 붙인 컴포넌트와 Actor의 값은 남는다. 구운 컴포넌트에 붙였던 것은 root로 옮겨 간다.
TEST(MeshBatchActions_OwnPartsAreKept) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebuildScene setup(env);
    REQUIRE((setup.ready && setup.Rebuild().IsSuccess()));
    World& world = setup.Level();
    CHECK(world.With<Actor>(setup.actor,
                            [](Actor& value) noexcept { return value.SetLabel("Kept"); }));
    auto own = world.AddComponent<SceneComponent>(setup.actor);
    auto sign = world.AddComponent<InstancedStaticMeshComponent>(setup.actor);
    REQUIRE(own && sign);
    const ObjectHandle baked = setup.Baked()[0].component;
    CHECK(world.With<SceneComponent>(
        own.Value(), [&](SceneComponent& value) noexcept { return value.AttachTo(baked); }));

    REQUIRE(setup.AddToSource({TableMesh}));
    REQUIRE(setup.Rebuild().IsSuccess());
    CHECK((setup.CountOf(ChairMesh) == 2 && setup.CountOf(TableMesh) == 2));
    const Array<ObjectHandle> components = setup.Components();
    CHECK(components.Contains(own.Value()));
    CHECK(components.Contains(sign.Value()));
    CHECK(world.With<SceneComponent>(own.Value(), [&](SceneComponent& value) noexcept {
        CHECK(value.Parent() == setup.scene.RootOf(setup.actor));
    }));
    CHECK(world.With<Actor>(setup.actor,
                            [](Actor& value) noexcept { CHECK(value.Label() == "Kept"); }));

    REQUIRE(setup.Document().History().Undo());
    CHECK(world.With<SceneComponent>(
        own.Value(), [&](SceneComponent& value) noexcept { CHECK(value.Parent() == baked); }));
}

TEST(MeshBatchActions_RefusesOtherTargets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebuildScene setup(env);
    REQUIRE(setup.ready);
    World& world = setup.Level();
    const ObjectHandle plain = setup.scene.Spawn();
    REQUIRE(!plain.IsNull());
    const uint64 revision = setup.Document().Revision();
    const usize records = setup.Records();
    CHECK(setup.RebuildAt(plain, revision, false).issue == CommandIssue::InvalidTarget);
    CHECK(setup.RebuildAt(ObjectHandle{}, revision, false).issue == CommandIssue::StaleTarget);
    CHECK(setup.RebuildAt(setup.actor, revision + 1, false).status == CommandStatus::Conflict);

    // prefab 인스턴스의 Actor다.
    REQUIRE(world.Objects().SetOrigin(world.Access(), setup.actor, ObjectOrigin::PrefabNode));
    CHECK(setup.Rebuild().issue == CommandIssue::InvalidTarget);
    REQUIRE(world.Objects().SetOrigin(world.Access(), setup.actor, ObjectOrigin::Default));

    const ObjectHandle root = setup.scene.RootOf(setup.actor);
    const auto move = [&](ComponentMobility mobility) noexcept {
        return world.With<SceneComponent>(
            root, [&](SceneComponent& value) noexcept { value.SetMobility(mobility); });
    };
    CHECK(move(ComponentMobility::Movable));
    CHECK(setup.Rebuild().issue == CommandIssue::InvalidTarget);
    CHECK(move(ComponentMobility::Static));

    setup.Document().SetReadOnly(true);
    CHECK(setup.Rebuild().issue == CommandIssue::ReadOnly);
    setup.Document().SetReadOnly(false);

    MeshBatchRebuildInput empty;
    CHECK(MeshBatchActions::Rebuild(setup.Target(), revision, setup.actor, empty, setup.report,
                                    nullptr)
              .issue == CommandIssue::InvalidValue);
    CHECK((setup.Records() == records && setup.Baked().IsEmpty()));
    CHECK(setup.Rebuild().IsSuccess());
}

// 원본을 읽지 못하면 있던 것이 그대로다.
TEST(MeshBatchActions_UnreadableSourceChangesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebuildScene setup(env);
    REQUIRE((setup.ready && setup.Rebuild().IsSuccess()));
    const Array<BakedPart> built = setup.Baked();
    const usize records = setup.Records();
    const auto fails = [&](ErrorCode error) noexcept {
        const CommandResult rebuilt = setup.Rebuild();
        return rebuilt.status == CommandStatus::Failed && rebuilt.error == error &&
               setup.Records() == records && IsSame(setup.Baked(), built);
    };

    REQUIRE(setup.SetSource(AssetId{}));
    CHECK(fails(ErrorCode::InvalidArgument));
    REQUIRE(setup.SetSource(FixedId(editor_level_session_test::UnknownId)));
    CHECK(fails(ErrorCode::NotFound));
    // 묶음이 놓인 레벨 자신과, 그 레벨을 담은 원본이다.
    REQUIRE(setup.SetSource(FixedId(MainLevelId)));
    CHECK(fails(ErrorCode::InvalidArgument));
    REQUIRE(setup.SetSource(FixedId(OtherLevelId)));
    REQUIRE(setup.EditSource([](World& world, ObjectHandle level) noexcept {
        auto placed = world.SpawnActor<LevelInstanceActor>(SpawnParams::At(Place(5), level));
        return placed && world.With<LevelInstanceActor>(
                             placed.Value(), [](LevelInstanceActor& value) noexcept {
                                 return value.level.TryAssign(FixedId(MainLevelId), StringView());
                             });
    }));
    CHECK(fails(ErrorCode::InvalidArgument));
}

// 만들다 실패하면 지운 것까지 모두 돌아온다: 둘째 묶음의 이름을 다른 컴포넌트가 쓴다.
TEST(MeshBatchActions_FailureWhileBuildingRestoresAll) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebuildScene setup(env);
    REQUIRE((setup.ready && setup.Rebuild().IsSuccess()));
    World& world = setup.Level();
    String name(env.allocator);
    const Array<BakedPart> built = setup.Baked();
    REQUIRE(built.Size() == 2);
    REQUIRE(world.Objects().GetName(world.Access(), built[1].component, name));
    const ObjectHandle second[] = {built[1].component};
    REQUIRE(setup.scene.levels->StructureCommands()
                .DestroyObjects(setup.scene.Header(), second)
                .IsSuccess());
    const Guid key = setup.Key();
    ComponentCreateOptions options;
    options.name = name.View();
    auto squatter = world.AddComponent(setup.actor, ObjectTypeIdOf<SceneComponent>(), options);
    REQUIRE(squatter);
    const Array<ObjectHandle> before = setup.Components();
    const usize records = setup.Records();
    const CommandResult failed = setup.Rebuild(true);
    CHECK((failed.status == CommandStatus::Failed && failed.error == ErrorCode::AlreadyExists));
    CHECK(!setup.Document().History().IsOpen());
    CHECK((setup.Records() == records && setup.Key() == key));
    CHECK(setup.Baked().Size() == 1);
    CHECK(setup.Baked()[0] == built[0]);
    const Array<ObjectHandle> after = setup.Components();
    REQUIRE(after.Size() == before.Size());
    for (usize index = 0; index < after.Size(); ++index) {
        CHECK(after[index] == before[index]);
    }
}

// 마지막 할당들이 하나씩 실패해도 기록이 남지 않고 옛 묶음이 그대로다.
TEST(MeshBatchActions_AllocationFailuresRestoreAll) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebuildScene setup(env);
    REQUIRE((setup.ready && setup.Rebuild().IsSuccess()));
    // 첫 실행이 채우는 캐시를 지난 뒤의 할당 수를 잰다.
    test::NFailAllocator failing(env.allocator);
    setup.working = &failing;
    REQUIRE(setup.Rebuild(true).IsSuccess());
    const uint64 warm = failing.Attempts();
    REQUIRE(setup.Rebuild(true).IsSuccess());
    const uint64 total = failing.Attempts() - warm;
    constexpr uint64 CheckedAllocations = 48;
    const Array<BakedPart> built = setup.Baked();
    const Guid key = setup.Key();
    const usize records = setup.Records();
    uint32 failures = 0;
    for (uint64 back = 0; back < CheckedAllocations && back < total; ++back) {
        failing.FailFromAttempt(total - back);
        const CommandResult rebuilt = setup.Rebuild(true);
        failing.DisableFailure();
        if (rebuilt.IsSuccess()) {
            REQUIRE(setup.Document().History().Undo());
        } else {
            ++failures;
            CHECK(rebuilt.error == ErrorCode::OutOfMemory);
        }

        CHECK((setup.Records() == records && setup.Key() == key));
        CHECK(IsSame(setup.Baked(), built));
    }

    CHECK(failures > 0);
    setup.working = nullptr;
}

// 편집 세션의 할당이 하나씩 실패한다. 컴포넌트를 만들고 기록하지 못한 때를 포함해 어디서 실패해도
// 옛 묶음이 같은 이름으로 돌아온다.
TEST(MeshBatchActions_SessionAllocationFailuresRestoreAll) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::NFailAllocator failing(env.allocator);
    RebuildScene setup(env, failing);
    REQUIRE((setup.ready && setup.Rebuild().IsSuccess()));
    const Array<BakedPart> built = setup.Baked();
    const Guid key = setup.Key();
    const usize records = setup.Records();
    REQUIRE(built.Size() == 2);
    uint32 failures = 0;
    bool reachedEnd = false;
    for (uint64 attempt = 1; !reachedEnd; ++attempt) {
        failing.FailOnAttempt(attempt);
        const CommandResult rebuilt = setup.Rebuild(true);
        reachedEnd = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (rebuilt.IsSuccess()) {
            REQUIRE(setup.Document().History().Undo());
        } else {
            ++failures;
        }

        REQUIRE(!setup.Document().History().IsOpen());
        REQUIRE((setup.Records() == records && setup.Key() == key));
        REQUIRE(IsSame(setup.Baked(), built));
    }

    CHECK(failures > 0);
}

TEST(MeshBatchActions_SavesAndReopens) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RebuildScene setup(env);
    REQUIRE((setup.ready && setup.Rebuild().IsSuccess()));
    const Guid key = setup.Key();
    const Guid entity = setup.Level().GetEntityId(setup.actor);
    REQUIRE(setup.scene.SaveSettled());
    REQUIRE(setup.scene.levels->Open(FixedId(OtherLevelId)));
    REQUIRE(setup.scene.levels->Open(FixedId(MainLevelId)));
    setup.actor = {};
    setup.Level().ForEachActor([&](ObjectHandle actor) noexcept {
        if (setup.Level().GetEntityId(actor) == entity) {
            setup.actor = actor;
        }
    });
    REQUIRE(!setup.actor.IsNull());
    CHECK((setup.CountOf(ChairMesh) == 2 && setup.CountOf(TableMesh) == 1));
    CHECK(setup.Key() == key);

    // 다시 연 뒤에도 같은 묶음이다.
    REQUIRE(setup.Rebuild().IsSuccess());
    CHECK(setup.report.isUpToDate);
}

} // namespace mesh_batch_actions_tests_file

#endif
