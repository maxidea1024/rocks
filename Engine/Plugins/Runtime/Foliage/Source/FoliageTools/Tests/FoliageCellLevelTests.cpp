// 식생 칸을 레벨에서 쓰는 시험이다(Docs/Design/Foliage 8.10절 FL1b): 칸 찾기와 만들기, 레벨 저장과
// 열기, 행이 없는 칸, 다른 레벨의 바닥, 레벨 복제, Tryout 복사, 삭제와 되돌리기의 데이터 왕복.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../../../../Source/Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../../../../Source/Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../Private/Cells/FoliageCellTable.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/UniquePtr.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellGrid.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageModule.h>
#include <Foliage/Volumes/FoliageBlockingVolume.generated.h>
#include <Foliage/Volumes/FoliageBlockingVolume.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/NativeEditData.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::test::foliage_cell_level_tests_file {

namespace {

using namespace rocks::editor_set_test;

constexpr uint64 LevelId = 5630;
constexpr uint64 OtherLevelId = 5631;
constexpr uint64 CopyId = 5632;
constexpr uint64 GrassId = 5640;
constexpr uint64 RockId = 5641;
constexpr IntVec2 TestCell{2, -3};

UniquePtr<World> MakeFoliageWorld(Allocator& allocator, TypeRegistry& types, WorldKind kind,
                                  uint64 salt, NamePool* names = nullptr) noexcept {
    WorldDesc desc;
    desc.name = "FoliageCells";
    desc.kind = kind;
    desc.context = {0x464f4c43454c4cull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.objects.names = names;
    auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

bool RegisterFoliageLevelTypes(ModuleRegistration& modules) noexcept {
    return RegisterWorldTypes(modules) && RegisterLevelAssetsTypes(modules) &&
           RegisterFoliageTypes(modules);
}

// 시험 프로젝트(잠금 파일만 디스크, Content는 메모리)와 레벨 hook 표다.
struct FoliageLevelScene {
    explicit FoliageLevelScene(const char* tag) noexcept
        : typed(env.Ready() && RegisterFoliageLevelTypes(env.modules)), root(tag),
          project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          registration(RegisterLevelAssetHooks(hooks)) {
        config = Config(env, project);
        config.hooks = &hooks;
        ready = typed && root.made && project.ready && project.Rebuild() && registration.IsOk() &&
                static_cast<bool>(lock.Acquire(project.layout, 0));
    }

    UniquePtr<World> MakeEditWorld(uint64 salt) noexcept {
        return MakeFoliageWorld(env.allocator, env.types, WorldKind::Editor, salt);
    }

    // id 레벨을 새로 만들어 world에 열고 그 Level을 돌려준다. 주 Level은 World에 하나뿐이다.
    ObjectHandle NewLevel(EditorPackageSet& set, World& world, uint64 id, const char* path,
                          bool isMain = true) noexcept {
        auto parsed = ParseLogicalPath(env.allocator, path);
        if (!(parsed &&
              NewLevelAsset(env.allocator, set, env.types, parsed.Value(), FixedId(id)))) {
            return {};
        }

        return Open(set, world, id, isMain);
    }

    // 저장된 id 레벨을 world에 연다. 데이터를 읽지 못한 노드가 있으면 null이다.
    ObjectHandle Open(EditorPackageSet& set, World& world, uint64 id, bool isMain = true) noexcept {
        auto opened = OpenLevel(env.allocator, set, world, FixedId(id), nullptr, isMain);
        if (!(opened && opened.Value().failedComponentData == 0 && !opened.Value().readOnly)) {
            return {};
        }
        return opened.Value().level;
    }

    bool Save(EditorPackageSet& set, World& world, ObjectHandle level, uint64 id) noexcept {
        return world.Settle() &&
               SaveLevel(env.allocator, set, lock, world, level, FixedId(id)).IsOk();
    }

    AssetEnv env;
    bool typed = false;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    Result<AssetTypeHookRegistration> registration;
    EditorPackageSetConfig config;
    AssetDatabaseLock lock;
    bool ready = false;
};

FoliageCellKey KeyAt(ObjectHandle level, IntVec2 cell = TestCell) noexcept {
    FoliageCellKey key;
    key.level = level;
    key.cell = cell;
    return key;
}

SoftObjectRef<FoliageType> TypeRef(uint64 id) noexcept {
    SoftObjectRef<FoliageType> type(FoliageAllocator());
    CHECK(type.TryAssign(FixedId(id), StringView()));
    return type;
}

// 칸 Actor의 식생 컴포넌트다. 칸이 아니면 null이다.
ObjectHandle FoliageOf(World& world, ObjectHandle actor) noexcept {
    ObjectHandle component;
    CHECK(world.With<FoliageCellActor>(actor, [&component](FoliageCellActor& cell) noexcept {
        component = cell.FoliageHandle();
    }));
    return component;
}

// actor의 식생 컴포넌트로 use를 부르고 그 결과를 돌려준다.
template <class Use>
bool WithFoliage(World& world, ObjectHandle actor, Use use) noexcept {
    auto used = world.With<FoliageCellComponent>(FoliageOf(world, actor), use);
    return used && used.Value();
}

// 컴포넌트를 가진 바닥 Actor다.
ObjectHandle SpawnGround(World& world, ObjectHandle level, const Transform& at) noexcept {
    auto actor = world.SpawnActorDeferred<Actor>(SpawnParams::At(at, level));
    if (!actor) {
        return {};
    }

    auto root = world.AddComponent<SceneComponent>(actor.Value());
    const bool isPlaced = root && world.With<Actor>(actor.Value(), [&root](Actor& value) noexcept {
        return value.SetRootComponent(root.Value());
    }) && world.FinishSpawning(actor.Value());
    return isPlaced ? actor.Value() : ObjectHandle{};
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    ObjectHandle root;
    CHECK(
        world.With<Actor>(actor, [&root](Actor& value) noexcept { root = value.RootComponent(); }));
    return root;
}

// 칸에 타입 둘과 바닥 하나, 풀 넷(번호 3을 지워 1, 2, 4가 남는다)과 바위 하나를 놓는다. 바위의
// Actor로는 바닥 Actor를 적는다. 칸 Actor를 돌려준다.
ObjectHandle PlantCell(World& world, ObjectHandle level, ObjectHandle ground) noexcept {
    auto actor = FindOrCreateFoliageCell(world, KeyAt(level));
    if (!(actor)) {
        return {};
    }
    auto entity = world.MakeEntityRef(FoliageAllocator(), RootOf(world, ground), level);
    if (!(entity)) {
        return {};
    }
    FoliageBaseRef base(FoliageAllocator());
    if (!(base.component.Assign(entity.Value()))) {
        return {};
    }
    base.worldTransform.translation = Vec3d(10.0, 20.0, 30.0);
    const FoliageInstanceActor rockActor{1, world.GetEntityId(ground)};
    const bool planted =
        WithFoliage(world, actor.Value(), [&](FoliageCellComponent& cell) noexcept {
            auto grass = cell.FindOrAddType(TypeRef(GrassId));
            auto rock = cell.FindOrAddType(TypeRef(RockId));
            auto number = cell.FindOrAddBase(base);
            if (!grass || !rock || !number) {
                return false;
            }

            FoliageInstance instances[4];
            // 심은 볼륨으로도 바닥 Actor를 적는다. 표는 어느 Actor인지 보지 않는다.
            SoftEntityId volume(FoliageAllocator());
            volume.entity = base.component.entity;
            auto owner = cell.FindOrAddVolume(volume);
            if (!owner) {
                return false;
            }

            for (uint32 index = 0; index < 4; ++index) {
                instances[index].position =
                    Vector3<float>(100.0f * static_cast<float>(index), -5.0f, 0.25f);
                instances[index].scale = Vector3<float>(1.0f, 1.5f, 2.0f);
                instances[index].base = number.Value();
                instances[index].flags = FoliageInstance::AlignToNormal;
                instances[index].volume = index == 3 ? owner.Value() : FoliageInstance::NoVolume;
            }

            Array<uint32> ids(FoliageAllocator());
            const uint32 removed = 3;
            return cell.AddInstances(grass.Value(), Span<const FoliageInstance>(instances), ids) &&
                   cell.AddInstances(rock.Value(), Span<const FoliageInstance>(instances, 1),
                                     ids) &&
                   cell.SetActors(rock.Value(), Span<const FoliageInstanceActor>(&rockActor, 1)) &&
                   cell.RemoveInstances(grass.Value(), Span<const uint32>(&removed, 1));
        });
    if (!(planted)) {
        return {};
    }
    return actor.Value();
}

// actor가 PlantCell의 칸과 같은 식생을 갖고 다음 번호도 이어지는지다. hasTables가 거짓이면 편집
// 전용인 바닥, Actor, 볼륨의 표가 없고 식생도 그것을 가리키지 않아야 한다.
bool IsPlanted(World& world, ObjectHandle actor, bool hasTables = true) noexcept {
    return WithFoliage(world, actor, [hasTables](FoliageCellComponent& cell) noexcept {
        const usize rows = hasTables ? 1 : 0;
        if (cell.Types().Size() != 2 || cell.Blocks().Size() != 2 || cell.Bases().Size() != rows ||
            cell.Volumes().Size() != rows || !(cell.Types()[0] == TypeRef(GrassId)) ||
            !(cell.Types()[1] == TypeRef(RockId))) {
            return false;
        }

        const Array<FoliageInstance>& grass = cell.Blocks()[0].instances;
        const Array<FoliageInstance>& rock = cell.Blocks()[1].instances;
        if (grass.Size() != 3 || rock.Size() != 1 || cell.Blocks()[0].nextId != 5 ||
            cell.Blocks()[1].nextId != 2 || cell.Actors().Size() != rows ||
            (cell.FindActor(1, 1) == Guid{}) == hasTables) {
            return false;
        }

        const uint32 ids[] = {1, 2, 4};
        const float places[] = {0.0f, 100.0f, 300.0f};
        for (usize index = 0; index < 3; ++index) {
            FoliageInstance expected;
            expected.id = ids[index];
            expected.position = Vector3<float>(places[index], -5.0f, 0.25f);
            expected.scale = Vector3<float>(1.0f, 1.5f, 2.0f);
            expected.base = hasTables ? 0 : FoliageInstance::NoBase;
            expected.flags = FoliageInstance::AlignToNormal;
            expected.volume = hasTables && index == 2 ? 0 : FoliageInstance::NoVolume;
            if (!(grass[index] == expected)) {
                return false;
            }
        }

        return true;
    });
}

// actor의 첫 바닥이 가리키는 엔티티와 그것이 푼 객체다.
struct BaseTarget {
    Guid entity;
    ObjectHandle object;
};

BaseTarget BaseOf(World& world, ObjectHandle level, ObjectHandle actor) noexcept {
    BaseTarget target;
    EntityRef ref(FoliageAllocator());
    CHECK(WithFoliage(world, actor, [&ref](FoliageCellComponent& cell) noexcept {
        auto made = cell.Bases().Size() == 1 ? cell.Bases()[0].component.ToRef(FoliageAllocator())
                                             : Result<EntityRef>::Failure(ErrorCode::NotFound);
        if (!made) {
            return false;
        }

        ref = Move(made.Value());
        return true;
    }));
    target.entity = ref.entity;
    target.object = world.Resolve(ref, level);
    return target;
}

ObjectHandle FindCell(World& world, ObjectHandle level) noexcept {
    auto found = FindFoliageCell(world, KeyAt(level));
    CHECK(found);
    return found ? found.Value() : ObjectHandle{};
}

} // namespace

TEST(FoliageTools_CellIsMadeOnceAndFoundByKey) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterFoliageLevelTypes(env.modules));
    UniquePtr<World> world =
        MakeFoliageWorld(env.allocator, env.types, WorldKind::Editor, 1, &env.names);
    REQUIRE(world.Get() != nullptr);
    CHECK(FindCell(*world, {}).IsNull());

    auto made = FindOrCreateFoliageCell(*world, KeyAt({}));
    REQUIRE(made && !made.Value().IsNull());
    CHECK(world->With<FoliageCellActor>(made.Value(), [](FoliageCellActor& cell) noexcept {
        CHECK(cell.cell == TestCell && cell.gridSize == FoliageSettings::DefaultGridSize);
        CHECK(cell.IsInPlace());
    }));
    auto again = FindOrCreateFoliageCell(*world, KeyAt({}));
    CHECK(again && again.Value() == made.Value());
    CHECK(FindCell(*world, world->PersistentLevel()) == made.Value());

    // 칸, 격자 크기, 스트리밍 격자, 월드 층 가운데 하나만 달라도 다른 칸이다.
    auto grid = env.names.TryIntern("Far");
    REQUIRE(grid);
    SoftObjectRef<Object> layers[3] = {SoftObjectRef<Object>(env.allocator),
                                       SoftObjectRef<Object>(env.allocator),
                                       SoftObjectRef<Object>(env.allocator)};
    REQUIRE(layers[0].TryAssign(FixedId(1), StringView()) &&
            layers[1].TryAssign(FixedId(2), StringView()) &&
            layers[2].TryAssign(FixedId(1), StringView()));
    FoliageCellKey others[] = {KeyAt({}, IntVec2(2, 3)), KeyAt({}), KeyAt({}), KeyAt({})};
    others[1].gridSize = 6400;
    others[2].runtimeGrid = grid.Value();
    others[3].worldLayers = Span<const SoftObjectRef<Object>>(layers, 2);
    ObjectHandle found[4];
    for (usize index = 0; index < 4; ++index) {
        auto missing = FindFoliageCell(*world, others[index]);
        CHECK(missing && missing.Value().IsNull());
        auto other = FindOrCreateFoliageCell(*world, others[index]);
        REQUIRE(other);
        found[index] = other.Value();
        CHECK(!(found[index] == made.Value()));
    }

    for (usize index = 0; index < 4; ++index) {
        auto same = FindFoliageCell(*world, others[index]);
        CHECK(same && same.Value() == found[index]);
    }

    // 층의 순서는 보지 않는다.
    others[3].worldLayers = Span<const SoftObjectRef<Object>>(layers + 1, 2);
    auto reordered = FindFoliageCell(*world, others[3]);
    CHECK(reordered && reordered.Value() == found[3]);
    FoliageCellKey invalid = KeyAt({});
    invalid.gridSize = FoliageSettings::MinGridSize - 1;
    CHECK(FindOrCreateFoliageCell(*world, invalid).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world->Shutdown());
}

// 레벨을 정하지 않은 키는 주 Level을 뜻한다. 명령이 쓰는 표도 FindFoliageCell과 같은 답을 준다.
TEST(FoliageTools_UnnamedLevelIsTheMainLevel) {
    FoliageLevelScene scene("cell-main-level");
    REQUIRE(scene.ready);
    EditorPackageSet set(scene.env.allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = scene.MakeEditWorld(1);
    REQUIRE(world.Get() != nullptr);
    const ObjectHandle level = scene.NewLevel(set, *world, LevelId, "/Game/Levels/Main");
    REQUIRE(!level.IsNull() && level != world->PersistentLevel());
    auto made = FindOrCreateFoliageCell(*world, KeyAt({}));
    REQUIRE(made && world->GetActorLevel(made.Value()).Value() == level);

    FoliageCellTable table(*world);
    CHECK(table.Find(KeyAt({})).Value() == made.Value());
    CHECK(table.Find(KeyAt(level)).Value() == made.Value());
    CHECK(table.Find(KeyAt(world->PersistentLevel())).Value().IsNull());
    auto next = FindOrCreateFoliageCell(*world, KeyAt({}, {7, 7}));
    REQUIRE(next && table.Add(KeyAt({}, {7, 7}), next.Value()));
    CHECK(table.Find(KeyAt(level, {7, 7})).Value() == next.Value());
}

TEST(FoliageTools_CellChoiceSkipsMovedAndPicksSmallestEntity) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterFoliageLevelTypes(env.modules));
    UniquePtr<World> world = MakeFoliageWorld(env.allocator, env.types, WorldKind::Editor, 2);
    REQUIRE(world.Get() != nullptr);
    auto spawn = [&world](uint64 id) noexcept {
        Transform place;
        place.translation = FoliageCellGrid::Center(TestCell, FoliageSettings::DefaultGridSize);
        SpawnParams params = SpawnParams::At(place);
        params.entityGuid = Guid{0x43454c4cull, id};
        auto actor = world->SpawnActorDeferred<FoliageCellActor>(params);
        CHECK(actor);
        CHECK(world->With<FoliageCellActor>(
            actor.Value(), [](FoliageCellActor& cell) noexcept { cell.cell = TestCell; }));
        CHECK(world->FinishSpawning(actor.Value()));
        return actor.Value();
    };
    // 만든 순서가 아니라 엔티티 번호로 고른다.
    const ObjectHandle large = spawn(9);
    const ObjectHandle small = spawn(4);
    const ObjectHandle middle = spawn(7);
    CHECK(FindCell(*world, {}) == small);

    // 옮긴 칸은 새 식생을 받지 않는다. 파괴한 칸도 마찬가지다.
    REQUIRE(world->With<FoliageCellComponent>(FoliageOf(*world, small),
                                              [](FoliageCellComponent& cell) noexcept {
                                                  Transform moved = cell.RelativeTransform();
                                                  moved.translation.x += 1.0;
                                                  CHECK(cell.SetRelativeTransform(moved));
                                              }));
    CHECK(FindCell(*world, {}) == middle);
    REQUIRE(world->DestroyActor(middle));
    CHECK(FindCell(*world, {}) == large);
    REQUIRE(world->Shutdown());
}

TEST(FoliageTools_CellSurvivesLevelSaveAndOpen) {
    FoliageLevelScene scene("foliage-cell-save");
    REQUIRE(scene.ready);
    Guid groundEntity;
    {
        EditorPackageSet set(scene.env.allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = scene.MakeEditWorld(3);
        REQUIRE(world.Get() != nullptr);
        const ObjectHandle level = scene.NewLevel(set, *world, LevelId, "/Game/Maps/Field");
        REQUIRE(!level.IsNull());
        const ObjectHandle ground = SpawnGround(*world, level, Transform{});
        REQUIRE(!ground.IsNull());
        const ObjectHandle cell = PlantCell(*world, level, ground);
        REQUIRE(!cell.IsNull() && IsPlanted(*world, cell));
        // 식생이 없는 칸도 저장하고 연다.
        REQUIRE(FindOrCreateFoliageCell(*world, KeyAt(level, IntVec2(0, 0))));
        groundEntity = world->GetEntityId(ground);
        REQUIRE(scene.Save(set, *world, level, LevelId));
    }

    EditorPackageSet set(scene.env.allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = scene.MakeEditWorld(4);
    REQUIRE(world.Get() != nullptr);
    const ObjectHandle level = scene.Open(set, *world, LevelId);
    REQUIRE(!level.IsNull());
    const ObjectHandle cell = FindCell(*world, level);
    REQUIRE(!cell.IsNull());
    CHECK(IsPlanted(*world, cell));
    const BaseTarget base = BaseOf(*world, level, cell);
    CHECK(base.entity == groundEntity);
    CHECK(base.object == RootOf(*world, world->FindActorByEntityId(groundEntity)));
    CHECK(WithFoliage(*world, cell, [&groundEntity](FoliageCellComponent& foliage) noexcept {
        return foliage.Bases()[0].worldTransform.translation == Vec3d(10.0, 20.0, 30.0) &&
               foliage.FindActor(1, 1) == groundEntity &&
               foliage.Volumes()[0].entity == groundEntity;
    }));

    auto empty = FindFoliageCell(*world, KeyAt(level, IntVec2(0, 0)));
    REQUIRE(empty && !empty.Value().IsNull());
    CHECK(WithFoliage(*world, empty.Value(), [](FoliageCellComponent& foliage) noexcept {
        return foliage.Types().Size() == 0 && foliage.Blocks().Size() == 0;
    }));

    // 비운 칸의 다음 번호도 저장된다. 다시 심어도 옛 번호를 쓰지 않는다.
    REQUIRE(WithFoliage(*world, cell, [](FoliageCellComponent& foliage) noexcept {
        const uint32 ids[] = {4, 1, 2};
        return foliage.RemoveInstances(0, Span<const uint32>(ids)).IsOk();
    }));
    REQUIRE(scene.Save(set, *world, level, LevelId));
    UniquePtr<World> next = scene.MakeEditWorld(5);
    EditorPackageSet nextSet(scene.env.allocator, scene.config);
    REQUIRE(next.Get() != nullptr && nextSet.Initialize());
    const ObjectHandle nextLevel = scene.Open(nextSet, *next, LevelId);
    REQUIRE(!nextLevel.IsNull());
    CHECK(
        WithFoliage(*next, FindCell(*next, nextLevel), [](FoliageCellComponent& foliage) noexcept {
            Array<uint32> ids(FoliageAllocator());
            const FoliageInstance instance;
            return foliage.Blocks().Size() == 2 && foliage.Blocks()[0].instances.IsEmpty() &&
                   foliage.AddInstances(0, Span<const FoliageInstance>(&instance, 1), ids) &&
                   ids[0] == 5;
        }));
}

// 행이 사라진 칸은 타입과 바닥을 지키고 빈 묶음으로 열린다. 심고 저장하면 다시 행이 생긴다.
TEST(FoliageTools_CellWithoutRowOpensEmpty) {
    FoliageLevelScene scene("foliage-cell-row");
    REQUIRE(scene.ready);
    EditorPackageSet set(scene.env.allocator, scene.config);
    REQUIRE(set.Initialize());
    {
        UniquePtr<World> world = scene.MakeEditWorld(6);
        REQUIRE(world.Get() != nullptr);
        const ObjectHandle level = scene.NewLevel(set, *world, LevelId, "/Game/Maps/Field");
        REQUIRE(!level.IsNull());
        const ObjectHandle ground = SpawnGround(*world, level, Transform{});
        REQUIRE(!ground.IsNull() && !PlantCell(*world, level, ground).IsNull());
        REQUIRE(scene.Save(set, *world, level, LevelId));
    }

    {
        auto borrowed = set.Registry().ResolveForWrite<LevelAsset>(set.Access(),
                                                                   RepresentativeOf(set, LevelId));
        REQUIRE(borrowed);
        auto asset = borrowed.Value().Get();
        REQUIRE(asset && asset.Value()->componentData.Size() == 1);
        CHECK(asset.Value()->componentData[0].type == ObjectTypeIdOf<FoliageCellComponent>());
        asset.Value()->componentData.Clear();
    }

    UniquePtr<World> world = scene.MakeEditWorld(7);
    REQUIRE(world.Get() != nullptr);
    const ObjectHandle level = scene.Open(set, *world, LevelId);
    REQUIRE(!level.IsNull());
    CHECK(WithFoliage(*world, FindCell(*world, level), [](FoliageCellComponent& cell) noexcept {
        Array<uint32> ids(FoliageAllocator());
        const FoliageInstance instance;
        return cell.Types().Size() == 2 && cell.Bases().Size() == 1 && cell.Blocks().Size() == 2 &&
               cell.Blocks()[0].instances.IsEmpty() && cell.Blocks()[1].instances.IsEmpty() &&
               cell.AddInstances(1, Span<const FoliageInstance>(&instance, 1), ids) && ids[0] == 1;
    }));
    REQUIRE(scene.Save(set, *world, level, LevelId));
    const LevelAsset* saved = Pointer<LevelAsset>(set.Registry(), RepresentativeOf(set, LevelId));
    CHECK(saved != nullptr && saved->componentData.Size() == 1);
}

// 다른 레벨의 바닥은 그 레벨이 열려 있을 때만 풀린다.
TEST(FoliageTools_CellBaseInAnotherLevel) {
    FoliageLevelScene scene("foliage-cell-base");
    REQUIRE(scene.ready);
    EditorPackageSet set(scene.env.allocator, scene.config);
    REQUIRE(set.Initialize());
    Guid groundEntity;
    {
        UniquePtr<World> world = scene.MakeEditWorld(8);
        REQUIRE(world.Get() != nullptr);
        const ObjectHandle level = scene.NewLevel(set, *world, LevelId, "/Game/Maps/Field");
        const ObjectHandle other =
            scene.NewLevel(set, *world, OtherLevelId, "/Game/Maps/Ground", false);
        REQUIRE(!level.IsNull() && !other.IsNull());
        const ObjectHandle ground = SpawnGround(*world, other, Transform{});
        REQUIRE(!ground.IsNull() && !PlantCell(*world, level, ground).IsNull());
        groundEntity = world->GetEntityId(ground);
        REQUIRE(scene.Save(set, *world, level, LevelId));
        REQUIRE(scene.Save(set, *world, other, OtherLevelId));
    }

    UniquePtr<World> world = scene.MakeEditWorld(9);
    REQUIRE(world.Get() != nullptr);
    const ObjectHandle level = scene.Open(set, *world, LevelId);
    REQUIRE(!level.IsNull());
    const ObjectHandle cell = FindCell(*world, level);
    REQUIRE(!cell.IsNull());
    BaseTarget base = BaseOf(*world, level, cell);
    CHECK(base.entity == groundEntity && base.object.IsNull());
    REQUIRE(!scene.Open(set, *world, OtherLevelId, false).IsNull());
    base = BaseOf(*world, level, cell);
    CHECK(!base.object.IsNull() &&
          base.object == RootOf(*world, world->FindActorByEntityId(groundEntity)));
}

// 막는 볼륨의 대상은 다른 레벨에 있을 수 있다. 그 레벨이 열리면 풀린다.
TEST(FoliageTools_BlockerTargetsAVolumeInAnotherLevel) {
    FoliageLevelScene scene("foliage-blocker-other");
    REQUIRE(scene.ready);
    EditorPackageSet set(scene.env.allocator, scene.config);
    REQUIRE(set.Initialize());
    Guid volumeEntity;
    Guid blockerEntity;
    {
        UniquePtr<World> world = scene.MakeEditWorld(15);
        REQUIRE(world.Get() != nullptr);
        const ObjectHandle level = scene.NewLevel(set, *world, LevelId, "/Game/Maps/Field");
        const ObjectHandle other =
            scene.NewLevel(set, *world, OtherLevelId, "/Game/Maps/Forest", false);
        REQUIRE(!level.IsNull() && !other.IsNull());
        auto volume = world->SpawnActor<FoliageVolume>(SpawnParams::At(Transform{}, other));
        auto blocker =
            world->SpawnActor<FoliageBlockingVolume>(SpawnParams::At(Transform{}, level));
        REQUIRE(volume && blocker);
        auto ref = world->MakeEntityRef(FoliageAllocator(), volume.Value(), level);
        REQUIRE(ref);
        REQUIRE(world->With<FoliageBlockingVolume>(
            blocker.Value(), [&ref](FoliageBlockingVolume& value) noexcept {
                return value.targetVolume.Assign(ref.Value());
            }));
        volumeEntity = world->GetEntityId(volume.Value());
        blockerEntity = world->GetEntityId(blocker.Value());
        REQUIRE(scene.Save(set, *world, level, LevelId));
        REQUIRE(scene.Save(set, *world, other, OtherLevelId));
    }

    UniquePtr<World> world = scene.MakeEditWorld(16);
    REQUIRE(world.Get() != nullptr);
    const ObjectHandle level = scene.Open(set, *world, LevelId);
    REQUIRE(!level.IsNull());
    const ObjectHandle blocker = world->FindActorByEntityId(blockerEntity);
    REQUIRE(!blocker.IsNull());
    auto target = Result<EntityRef>::Failure(ErrorCode::NotFound);
    REQUIRE(world->With<FoliageBlockingVolume>(
        blocker, [&target](const FoliageBlockingVolume& value) noexcept {
            target = value.targetVolume.ToRef(FoliageAllocator());
        }));
    REQUIRE(target && target.Value().entity == volumeEntity);
    CHECK(world->Resolve(target.Value(), level).IsNull());
    REQUIRE(!scene.Open(set, *world, OtherLevelId, false).IsNull());
    const ObjectHandle resolved = world->Resolve(target.Value(), level);
    CHECK(!resolved.IsNull() && resolved == world->FindActorByEntityId(volumeEntity));
}

// 복제한 레벨의 칸은 사본의 바닥과 사본의 Actor를 가리킨다.
TEST(FoliageTools_CellFollowsLevelDuplicate) {
    FoliageLevelScene scene("foliage-cell-duplicate");
    REQUIRE(scene.ready);
    EditorPackageSet set(scene.env.allocator, scene.config);
    REQUIRE(set.Initialize());
    Guid groundEntity;
    {
        UniquePtr<World> world = scene.MakeEditWorld(10);
        REQUIRE(world.Get() != nullptr);
        const ObjectHandle level = scene.NewLevel(set, *world, LevelId, "/Game/Maps/Field");
        REQUIRE(!level.IsNull());
        const ObjectHandle ground = SpawnGround(*world, level, Transform{});
        REQUIRE(!ground.IsNull() && !PlantCell(*world, level, ground).IsNull());
        groundEntity = world->GetEntityId(ground);
        REQUIRE(scene.Save(set, *world, level, LevelId));
    }

    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/FieldCopy");
    REQUIRE(path);
    REQUIRE(set.Duplicate(FixedId(LevelId), path.Value(), FixedId(CopyId), scene.lock));
    REQUIRE(set.Open(FixedId(CopyId)));
    UniquePtr<World> world = scene.MakeEditWorld(11);
    REQUIRE(world.Get() != nullptr);
    const ObjectHandle level = scene.Open(set, *world, CopyId);
    REQUIRE(!level.IsNull());
    const ObjectHandle cell = FindCell(*world, level);
    REQUIRE(!cell.IsNull());
    CHECK(IsPlanted(*world, cell));
    const Guid copied =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(CopyId).value, groundEntity);
    const BaseTarget base = BaseOf(*world, level, cell);
    CHECK(base.entity == copied);
    CHECK(!base.object.IsNull() &&
          base.object == RootOf(*world, world->FindActorByEntityId(copied)));
    CHECK(WithFoliage(*world, cell, [&copied](FoliageCellComponent& foliage) noexcept {
        return foliage.FindActor(1, 1) == copied && foliage.Volumes()[0].entity == copied;
    }));
}

// 저장하지 않은 식생도 Tryout World로 간다. 편집 전용인 표는 가지 않는다.
TEST(FoliageTools_CellIsCopiedToTryout) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterFoliageLevelTypes(env.modules));
    UniquePtr<World> edit = MakeFoliageWorld(env.allocator, env.types, WorldKind::Editor, 12);
    UniquePtr<World> tryout = MakeFoliageWorld(env.allocator, env.types, WorldKind::Tryout, 13);
    REQUIRE(edit.Get() != nullptr && tryout.Get() != nullptr);
    auto level = edit->CreateLevel("Field");
    REQUIRE(level);
    const ObjectHandle ground = SpawnGround(*edit, level.Value(), Transform{});
    REQUIRE(!ground.IsNull());
    const ObjectHandle cell = PlantCell(*edit, level.Value(), ground);
    REQUIRE(!cell.IsNull());
    const Guid cellEntity = edit->GetEntityId(cell);

    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level.Value(), body));
    auto adopted = AdoptTryoutLevel(env.allocator, *tryout, body, nullptr);
    REQUIRE(adopted);
    CHECK(adopted.Value().nativeDataNodes == 1 &&
          adopted.Value().nativeDataError == ErrorCode::None);
    const ObjectHandle copied = tryout->FindActorByEntityId(cellEntity);
    REQUIRE(!copied.IsNull());
    CHECK(IsPlanted(*tryout, copied, false));
    CHECK(!tryout->FindActorByEntityId(edit->GetEntityId(ground)).IsNull());
    REQUIRE(tryout->Shutdown());
    REQUIRE(edit->Shutdown());
}

// 삭제를 되돌릴 때의 데이터 왕복이다. 편집기의 되돌리기는 그 단계의 시험이 본다.
TEST(FoliageTools_CellUndoDataRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterFoliageLevelTypes(env.modules));
    UniquePtr<World> world = MakeFoliageWorld(env.allocator, env.types, WorldKind::Editor, 14);
    REQUIRE(world.Get() != nullptr);
    const ObjectHandle level = world->PersistentLevel();
    const ObjectHandle ground = SpawnGround(*world, level, Transform{});
    REQUIRE(!ground.IsNull());
    const ObjectHandle cell = PlantCell(*world, level, ground);
    REQUIRE(!cell.IsNull());
    const ObjectHandle nodes[] = {cell, FoliageOf(*world, cell)};
    Array<uint8> block(env.allocator);
    REQUIRE(AppendNativeEditData(world->Objects(), world->Access(), Span<const ObjectHandle>(nodes),
                                 block));
    CHECK(!block.IsEmpty());
    REQUIRE(WithFoliage(*world, cell, [](FoliageCellComponent& foliage) noexcept {
        const uint32 ids[] = {1, 2, 4};
        return foliage.RemoveInstances(0, Span<const uint32>(ids)).IsOk();
    }));
    CHECK(!IsPlanted(*world, cell));
    REQUIRE(ApplyNativeEditData(world->Objects(), world->Access(), Span<const ObjectHandle>(nodes),
                                block.View()));
    CHECK(IsPlanted(*world, cell));
    REQUIRE(world->Shutdown());
}

} // namespace rocks::test::foliage_cell_level_tests_file
#endif
