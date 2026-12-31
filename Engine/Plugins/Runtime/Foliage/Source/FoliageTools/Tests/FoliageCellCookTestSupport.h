#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../../../../Source/Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../../../../Source/Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../../../../Source/Developer/LevelAssetsEditor/Tests/CookedLevelTestSupport.h"

#include "../Private/Cook/FoliageTypeHooks.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Memory/UniquePtr.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCookedCellData.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageModule.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <FoliageTools/Cook/FoliageCellDataCooker.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Material/MaterialModule.h>
#include <Mesh/MeshBuildSettings.h>
#include <Object/ClassRef.h>
#include <Object/NativeEditData.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 식생 칸을 쿠킹하는 시험들이 함께 쓰는 장면이다(FoliageCellCookTests, FoliageCellStreamingTests).
namespace rocks::test::foliage_cell_cook {

using namespace rocks::editor_set_test;
using namespace rocks::cooked_level_test;

inline constexpr uint64 LevelId = 5660;
inline constexpr uint64 GrassId = 5661;
inline constexpr uint64 TreeId = 5662;
inline constexpr uint64 GoneId = 5663;
inline constexpr uint64 BushId = 5664;
inline constexpr IntVec2 PlantedCell{2, -3};

// 식생 타입 둘(풀은 충돌이 없고 나무는 있다)이 있는 프로젝트와, 칸 하나를 심은 편집 World다.
struct CellCookScene {
    explicit CellCookScene(const char* tag) noexcept
        : root(tag), project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          tokens(env.allocator), profile(env.allocator), level(env.allocator),
          warnings(env.allocator), edit(FoliageAllocator()) {
        ready = Build();
    }

    ~CellCookScene() {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    bool Build() noexcept {
        if (!env.Ready() || !RegisterWorldTypes(env.modules) || !RegisterMeshTypes(env.modules) ||
            !RegisterMaterialTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            !RegisterFoliageTypes(env.modules) || !root.made || !project.ready ||
            !project.Rebuild()) {
            return false;
        }

        auto levelHooks = RegisterLevelAssetHooks(hooks);
        if (!levelHooks || !tokens.TryPushBack(Move(levelHooks.Value())) ||
            !RegisterFoliageTypeHooks(nullptr, hooks, tokens)) {
            return false;
        }

        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator,
                                                         SaveConfig(env, project, hooks));
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0) ||
            !profile.id.TryAssign("Windows")) {
            return false;
        }

        set = Move(made.Value());
        level.id = FixedId(LevelId);
        return AddType(GrassId, "/Game/Foliage/Grass", "NoCollision") &&
               AddType(TreeId, "/Game/Foliage/Tree", "BlockAll") && OpenWorld();
    }

    bool AddType(uint64 id, const char* path, StringView collision) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        return logical &&
               set->Create(logical.Value(), GeneratedType<FoliageTypeStaticMesh>::Id(), FixedId(id))
                   .IsOk() &&
               EditType(id, [collision](FoliageTypeStaticMesh& type) noexcept {
                   CHECK(type.collisionProfileName.TryAssign(collision));
               });
    }

    // Actor를 놓는 타입을 더한다.
    bool AddActorType() noexcept {
        auto logical = ParseLogicalPath(env.allocator, "/Game/Foliage/Bush");
        if (!logical ||
            !set->Create(logical.Value(), GeneratedType<FoliageTypeActor>::Id(), FixedId(BushId))) {
            return false;
        }

        return EditActorType([](FoliageTypeActor& type, ObjectHandle) noexcept {
            type.actorClass = ClassRef<Actor>::Of<Actor>();
        });
    }

    // Actor를 놓는 타입을 fn(type, 그 handle)로 고쳐 저장한다.
    template <class Fn>
    bool EditActorType(Fn&& fn) noexcept {
        const ObjectHandle asset = RepresentativeOf(*set, BushId);
        return !asset.IsNull() &&
               WithBorrow<FoliageTypeActor>(set->Registry(), asset,
                                            [&](FoliageTypeActor& type) noexcept {
                                                fn(type, asset);
                                                return true;
                                            }) &&
               set->MarkDirty(FixedId(BushId)).IsOk() &&
               set->Save(FixedId(BushId), lock, EditorSaveOptions{}).IsOk();
    }

    // 타입을 고쳐 저장한다. 색인의 지문이 바뀐다.
    template <class Fn>
    bool EditType(uint64 id, Fn&& fn) noexcept {
        const ObjectHandle asset = RepresentativeOf(*set, id);
        return !asset.IsNull() &&
               WithBorrow<FoliageTypeStaticMesh>(set->Registry(), asset,
                                                 [&](FoliageTypeStaticMesh& type) noexcept {
                                                     fn(type);
                                                     return true;
                                                 }) &&
               set->MarkDirty(FixedId(id)).IsOk() &&
               set->Save(FixedId(id), lock, EditorSaveOptions{}).IsOk();
    }

    bool OpenWorld() noexcept {
        WorldDesc desc;
        desc.name = "FoliageCellCook";
        desc.kind = WorldKind::Editor;
        desc.context = {0x464f4c434f4f4bull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Field");
        if (!made || !made.Value()->Initialize() || !path ||
            !NewLevelAsset(env.allocator, *set, env.types, path.Value(), FixedId(LevelId))) {
            return false;
        }

        world = Move(made.Value());
        auto opened = OpenLevel(env.allocator, *set, *world, FixedId(LevelId));
        if (!opened) {
            return false;
        }

        levelHandle = opened.Value().level;
        node = AddCell(PlantedCell);
        return !node.IsNull();
    }

    // cell의 칸을 찾거나 만들어 식생 컴포넌트를 돌려준다. 실패하면 null이다.
    ObjectHandle AddCell(IntVec2 cell) noexcept {
        FoliageCellKey key;
        key.level = levelHandle;
        key.cell = cell;
        auto actor = FindOrCreateFoliageCell(*world, key);
        ObjectHandle foliage;
        if (actor) {
            (void)world->With<FoliageCellActor>(
                actor.Value(),
                [&foliage](FoliageCellActor& owner) noexcept { foliage = owner.FoliageHandle(); });
        }

        return foliage;
    }

    // id 타입의 묶음에 count개를 흩어 놓는다.
    bool Plant(uint64 id, uint32 count) noexcept {
        return PlantIn(node, id, count);
    }

    bool PlantIn(ObjectHandle foliage, uint64 id, uint32 count) noexcept {
        auto planted =
            world->With<FoliageCellComponent>(foliage, [&](FoliageCellComponent& cell) noexcept {
                SoftObjectRef<FoliageType> type(FoliageAllocator());
                CHECK(type.TryAssign(FixedId(id), StringView()));
                auto block = cell.FindOrAddType(type);
                Array<FoliageInstance> instances(FoliageAllocator());
                for (uint32 index = 0; index < count; ++index) {
                    FoliageInstance instance;
                    // 순서대로 놓으면 정렬을 보지 못한다. 31은 1024와 서로소다.
                    const uint32 at = (index * 31) % 1024;
                    instance.position = Vector3<float>(static_cast<float>(at % 32) * 100.0f,
                                                       static_cast<float>(at / 32) * 100.0f,
                                                       static_cast<float>(index));
                    CHECK(instances.TryPushBack(instance));
                }

                Array<uint32> ids(FoliageAllocator());
                return block && cell.AddInstances(block.Value(), instances.View(), ids).IsOk();
            });
        return planted && planted.Value();
    }

    LevelComponentCookInput Input() noexcept {
        edit.Clear();
        CHECK(world->With<FoliageCellComponent>(node, [this](FoliageCellComponent& cell) noexcept {
            NativeEditDataWriter writer(edit, NativeEditDataPurpose::LevelSave);
            CHECK(cell.WriteNativeEditData(writer));
        }));
        row = LevelComponentCookRow{};
        row.type = GeneratedType<FoliageCellComponent>::Id();
        row.bytes = edit.View();
        LevelComponentCookInput input;
        input.row = &row;
        input.cookerType = row.type;
        input.registry = &world->Objects();
        input.access = world->Access();
        input.node = node;
        input.rows = Span<const LevelComponentCookRow>(&row, 1);
        input.index = &project.index;
        return input;
    }

    // 칸의 행을 쿠커로 바로 쿠킹해 묶음을 읽는다. 행이 없으면 빈 배열이다.
    Array<FoliageCookedBlock> Cook(usize types) noexcept {
        warnings.Clear();
        failure = AssetDiagnostic{};
        uint64 opens = 0;
        EditorDependencyOpener opener(*set, opens);
        const LevelComponentCookInput input = Input();
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &set->Registry();
        context.access = set->Registry().OwnerAccess();
        context.entry = &level;
        context.index = &project.index;
        context.hooks = &hooks;
        context.profile = &profile;
        context.failure = &failure;
        context.warnings = &warnings;
        context.dependencies = &opener;
        Array<uint8> bytes(FoliageAllocator());
        ObjectAccessScope scope(input.access);
        CHECK(cooker.CookComponent(context, input, bytes));
        if (bytes.IsEmpty()) {
            return Array<FoliageCookedBlock>(FoliageAllocator());
        }

        CHECK(cooker.ReportCooked(context, input, bytes.View()));
        auto read = FoliageCookedCellData::TryRead(bytes.View(), types);
        CHECK(read);
        return read ? Move(read.Value()) : Array<FoliageCookedBlock>(FoliageAllocator());
    }

    ContentHash Key() noexcept {
        NuggetKeyWriter writer;
        const LevelComponentCookInput input = Input();
        ObjectAccessScope scope(input.access);
        CHECK(cooker.WriteComponentKey(writer, input));
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    bool UseGraphics() noexcept {
        String backend(env.allocator);
        return backend.TryAssign("D3D12") && profile.graphicsBackends.TryPushBack(Move(backend));
    }

    // 저장한 레벨을 쿠킹한다. 결과는 sink와 warnings에 있다.
    bool CookLevel(MemoryPackageSink& sink) noexcept {
        const EditorPackageInfo* opened = set->Find(FixedId(LevelId));
        auto entry = project.index.FindById(FixedId(LevelId));
        if (opened == nullptr || !entry) {
            return false;
        }

        uint64 opens = 0;
        EditorDependencyOpener opener(*set, opens);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &set->Registry();
        context.access = set->Registry().OwnerAccess();
        context.package = opened->package;
        context.entry = entry.Value();
        context.index = &project.index;
        context.hooks = &hooks;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = opened->store;
        context.sink = &sink;
        context.failure = &failure;
        context.warnings = &warnings;
        context.dependencies = &opener;
        LevelCookProcessor processor(env.allocator);
        return processor.AddComponentDataCooker(GeneratedType<FoliageCellComponent>::Id(), cooker)
                   .IsOk() &&
               processor.Cook(context).IsOk();
    }

    bool SaveLevelPackage() noexcept {
        return world->Settle() &&
               SaveLevel(env.allocator, *set, lock, *world, levelHandle, FixedId(LevelId)).IsOk();
    }

    AssetEnv env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> tokens;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    UniquePtr<World> world;
    ObjectHandle levelHandle;
    ObjectHandle node;
    TargetProfile profile;
    AssetIndexEntry level;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
    Array<uint8> edit;
    LevelComponentCookRow row;
    FoliageCellDataCooker cooker;
    bool ready = false;
};

} // namespace rocks::test::foliage_cell_cook

#endif
