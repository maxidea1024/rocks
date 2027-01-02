// HLOD 굽기를 실제 프로젝트에서 확인할 레벨을 만드는 도구이자 그 내용의 시험이다(Docs/Design/Hlod
// 3.7절). 레벨은 셀로 나뉜 긴 마당이고, 층 둘이 가까운 대신과 먼 대신을 만든다.
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <TestSupport/Environment.h>
#include <TestSupport/Test.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <stdio.h>

#include "../../../../../../Source/Developer/AssetCommandlets/Tests/AssetCommandletTestSupport.h"

namespace rocks::hlod_yard_content_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

// 이 변수가 있으면 그 프로젝트에 저장한다.
constexpr const char* HlodYardProjectVariable = "ROCKS_HLOD_YARD_PROJECT";
constexpr ContextId HlodYardContext{0x484c4f4459415244ull, 1};
// 에셋과 Actor의 고정 id다.
constexpr uint64 HlodYardIdHigh = 0x484c4f4459415245ull;
constexpr AssetId HlodYardLevel{Guid{HlodYardIdHigh, 1}};
constexpr AssetId HlodYardNear{Guid{HlodYardIdHigh, 2}};
constexpr AssetId HlodYardFar{Guid{HlodYardIdHigh, 3}};
constexpr uint64 HlodYardFirstActor = 0x100;
constexpr StringView HlodYardLevelPath = "/Game/Maps/HlodYard";
constexpr StringView HlodYardNearPath = "/Game/Hlod/HL_YardNear";
constexpr StringView HlodYardFarPath = "/Game/Hlod/HL_YardFar";

// 마당의 셀 한 변과 로드 범위(cm)다. 대신의 격자는 단계마다 그 두 배다.
constexpr int32 HlodYardCellSize = 2000;
constexpr int32 HlodYardRange = 4000;
// 시작점 앞으로 뻗은 상자의 줄과 칸, 사이(cm)다.
constexpr int32 HlodYardRows = 60;
constexpr int32 HlodYardColumns = 10;
constexpr double HlodYardSpacing = 400.0;
constexpr double HlodYardTile = 2000.0;
constexpr int32 HlodYardTileRows = 12;
constexpr int32 HlodYardTileColumns = 2;
// 바닥 조각, 상자, 해, PlayerStart다.
constexpr int32 HlodYardActors =
    HlodYardTileRows * HlodYardTileColumns + HlodYardRows * HlodYardColumns + 2;

// 메시는 한 변이 1 cm이고 원점이 가운데인 정육면체다.
struct HlodYardAssets {
    AssetId cube{Guid{HlodYardIdHigh, 0x20}};
    AssetId materials[3] = {AssetId{Guid{HlodYardIdHigh, 0x21}},
                            AssetId{Guid{HlodYardIdHigh, 0x22}},
                            AssetId{Guid{HlodYardIdHigh, 0x23}}};
};

struct HlodYardProject {
    HlodYardProject() noexcept : project("hlod-yard"), captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeHooks.registerHooks = &RegisterProductTypeHooks;
    }

    // directory의 프로젝트를 열어 fn(EditSession&)을 부른다.
    template <class Fn>
    bool Open(StringView directory, bool write, Fn&& fn) noexcept {
        EditSession session(context);
        auto failure = Result<int32>::Success(1);
        CommandletOutput output = captured.Output();
        const bool passed = OpenSession(output, allocator, "hlod-yard", directory, StringView(),
                                        StringView(), write, session, failure) &&
                            fn(session);
        const StringView error = captured.error.View();
        if (!error.IsEmpty()) {
            printf("%.*s", static_cast<int>(error.ByteCount()), error.Data());
        }

        return passed;
    }

    SystemAllocator allocator;
    CommandScene project;
    AssetCommandContext context;
    Captured captured;
};

class HlodYardContent {
public:
    HlodYardContent(Allocator& allocator, EditSession& session,
                    const HlodYardAssets& assets) noexcept
        : allocator_(allocator), session_(session), assets_(assets) {
    }

    Result<void> Save() noexcept {
        auto saved = SaveLayer(HlodYardFar, HlodYardFarPath, AssetId{});
        saved = saved ? SaveLayer(HlodYardNear, HlodYardNearPath, HlodYardFar) : Move(saved);
        return saved ? SaveYard() : Move(saved);
    }

private:
    EditorPackageSet& Packages() noexcept {
        return session_.service->Packages();
    }

    static Result<void> SetParent(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle asset, void* user) noexcept {
        auto borrowed = registry.ResolveForWrite<HlodLayerAsset>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value()->parentLayer.TryAssign(*static_cast<const AssetId*>(user),
                                                            StringView())
                     : Result<void>::Failure(value.Error());
    }

    Result<void> SaveLayer(AssetId id, StringView path, AssetId parent) noexcept {
        auto logical = ParseLogicalPath(allocator_, path);
        if (!logical) {
            return Result<void>::Failure(logical.Error());
        }

        auto made = Packages().Create(logical.Value(), GeneratedType<HlodLayerAsset>::Id(), id);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (!parent.IsNull()) {
            if (auto set = Packages().WriteSaveFields(id, &SetParent, &parent); !set) {
                return set;
            }
        }

        auto saved = Packages().Save(id, session_.lock, EditorSaveOptions{});
        return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    Result<void> SaveYard() noexcept {
        auto logical = ParseLogicalPath(allocator_, HlodYardLevelPath);
        if (!logical) {
            return Result<void>::Failure(logical.Error());
        }

        auto made = NewLevelAsset(allocator_, Packages(), session_.types.Types(), logical.Value(),
                                  HlodYardLevel);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        EditorLevelWorldDesc desc;
        desc.packages = &Packages();
        desc.types = &session_.types.Types();
        desc.names = &session_.types.Names();
        desc.name = "HlodYardContent";
        desc.context = HlodYardContext;
        EditorLevelWorld world(allocator_);
        if (auto opened = world.Open(desc); !opened) {
            return opened;
        }

        auto level = world.OpenLevel(HlodYardLevel, true, nullptr);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        const ObjectHandle target = level.Value().level;
        auto filled = SpawnView(world.Get(), target);
        filled = filled ? SpawnBlocks(world.Get(), target) : Move(filled);
        filled = filled ? SetStreaming(world.Get()) : Move(filled);
        filled = filled ? world.Get().Settle() : Move(filled);
        if (!filled) {
            return filled;
        }

        auto saved = SaveLevel(allocator_, Packages(), session_.lock, world.Get(), target,
                               HlodYardLevel, nullptr);
        return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    static Result<void> SetStreaming(World& world) noexcept {
        return world.WithWorldSettings<WorldSettings>([](WorldSettings& settings) noexcept {
            settings.streaming.enabled = true;
            settings.streaming.mainGrid.cellSize = HlodYardCellSize;
            settings.streaming.mainGrid.loadingRange = HlodYardRange;
            return settings.streaming.defaultHlodLayer.TryAssign(HlodYardNear, StringView());
        });
    }

    SpawnParams NextAt(const Transform& place, ObjectHandle level) noexcept {
        SpawnParams params = SpawnParams::At(place, level);
        params.entityGuid = Guid{HlodYardIdHigh, HlodYardFirstActor + actorCount_++};
        return params;
    }

    // 해와 PlayerStart다. 해는 카메라 뒤에서 비춘다.
    Result<void> SpawnView(World& world, ObjectHandle level) noexcept {
        auto light = world.SpawnActor<DirectionalLight>(NextAt(Transform{}, level));
        if (!light) {
            return Result<void>::Failure(light.Error());
        }

        auto component =
            world.With<DirectionalLight>(light.Value(), [](DirectionalLight& value) noexcept {
                return value.LightComponentHandle();
            });
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        auto turned = world.With<SceneComponent>(
            component.Value(), [](SceneComponent& value) noexcept -> Result<void> {
                value.SetMobility(ComponentMobility::Movable);
                return value.SetRelativeRotation(Rotator<double>(-46.0, 30.0, 0.0).ToQuaternion());
            });
        if (!turned) {
            return turned;
        }

        const Transform start(Rotator<double>(-12.0, 0.0, 0.0).ToQuaternion(),
                              Vec3d(-900.0, 0.0, 700.0), Vec3d::One());
        auto spawned = world.SpawnActor<PlayerStart>(NextAt(start, level));
        return spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
    }

    // 셀마다 대신이 생기도록 바닥도 셀 크기의 조각으로 놓는다.
    Result<void> SpawnBlocks(World& world, ObjectHandle level) noexcept {
        for (int32 index = 0; index < HlodYardTileRows * HlodYardTileColumns; ++index) {
            const double x = (index / HlodYardTileColumns + 0.5) * HlodYardTile;
            const double y = (index % HlodYardTileColumns - 0.5) * HlodYardTile;
            const Transform place(Quatd::Identity(), Vec3d(x, y, -10.0),
                                  Vec3d(HlodYardTile, HlodYardTile, 20.0));
            if (auto spawned = SpawnBlock(world, level, place, 0); !spawned) {
                return spawned;
            }
        }

        for (int32 index = 0; index < HlodYardRows * HlodYardColumns; ++index) {
            const int32 row = index / HlodYardColumns;
            const int32 column = index % HlodYardColumns;
            const double height = 80.0 + 60.0 * ((row + column) % 5);
            const Vec3d center((row + 0.5) * HlodYardSpacing,
                               (column + 0.5) * HlodYardSpacing - HlodYardTile, height * 0.5);
            const Transform place(Rotator<double>(0.0, 15.0 * index, 0.0).ToQuaternion(), center,
                                  Vec3d(120.0, 120.0, height));
            if (auto spawned = SpawnBlock(world, level, place, index % 3); !spawned) {
                return spawned;
            }
        }

        return Result<void>::Success();
    }

    Result<void> SpawnBlock(World& world, ObjectHandle level, const Transform& place,
                            int32 material) noexcept {
        auto actor = world.SpawnActor<StaticMeshActor>(NextAt(place, level));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto mesh = world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
        if (!mesh) {
            return Result<void>::Failure(mesh.Error());
        }

        SoftObjectRef<StaticMesh> cube(allocator_);
        SoftObjectRef<MaterialBase> surface(allocator_);
        auto assigned = cube.TryAssign(assets_.cube, StringView());
        assigned = assigned ? surface.TryAssign(assets_.materials[material], StringView())
                            : Move(assigned);
        if (!assigned) {
            return assigned;
        }

        return world.With<StaticMeshComponent>(
            mesh.Value(), [&](StaticMeshComponent& value) noexcept -> Result<void> {
                auto set = value.SetStaticMesh(cube);
                return set ? value.SetMaterial(0, surface) : Move(set);
            });
    }

    Allocator& allocator_;
    EditSession& session_;
    HlodYardAssets assets_;
    uint64 actorCount_ = 0;
};

// Sandbox TestContent의 Cornell box 에셋을 찾는다. 하나라도 없으면 거짓이다.
bool FindHlodYardAssets(Allocator& allocator, EditSession& session, HlodYardAssets& out) noexcept {
    const StringView paths[] = {"/Game/CornellBox/SM_CornellCube", "/Game/CornellBox/M_White",
                                "/Game/CornellBox/M_Red", "/Game/CornellBox/M_Green"};
    AssetId* const ids[] = {&out.cube, &out.materials[0], &out.materials[1], &out.materials[2]};
    for (usize index = 0; index < 4; ++index) {
        auto logical = ParseLogicalPath(allocator, paths[index]);
        if (!logical) {
            return false;
        }

        auto found = session.service->Index().FindByPath(logical.Value());
        if (!found) {
            printf("  %.*s is not in the project\n", static_cast<int>(paths[index].ByteCount()),
                   paths[index].Data());
            return false;
        }

        *ids[index] = found.Value()->id;
    }

    return true;
}

} // namespace

// ROCKS_HLOD_YARD_PROJECT가 있으면 그 프로젝트에 쓴다. 레벨이나 층이 이미 있으면 실패한다. 예:
//   ROCKS_HLOD_YARD_PROJECT=Programs/Sandbox/TestContent EngineTests --filter HlodYardContent_
//   RocksStrata Programs/Sandbox/TestContent --run=bake-hlod --level=/Game/Maps/HlodYard
TEST(HlodYardContent_SavesLevel) {
    HlodYardProject yard;
    REQUIRE(yard.project.ready);
    StringBuilder<512> given(yard.allocator);
    (void)test::ReadEnvironmentVariable(HlodYardProjectVariable, given);
    const bool isGiven = !given.View().IsEmpty();
    const StringView directory = isGiven ? given.View() : yard.project.root.Root();
    HlodYardAssets assets;
    REQUIRE(yard.Open(directory, true, [&](EditSession& session) noexcept {
        return (!isGiven || FindHlodYardAssets(yard.allocator, session, assets)) &&
               HlodYardContent(yard.allocator, session, assets).Save().IsOk();
    }));

    CHECK(yard.Open(directory, false, [&](EditSession& session) noexcept {
        EditorLevelWorldDesc desc;
        desc.packages = &session.service->Packages();
        desc.types = &session.types.Types();
        desc.names = &session.types.Names();
        desc.name = "HlodYardReading";
        desc.context = HlodYardContext;
        EditorLevelWorld world(yard.allocator);
        if (!world.Open(desc)) {
            return false;
        }

        auto level = world.OpenLevel(HlodYardLevel, true, nullptr);
        if (!level) {
            return false;
        }

        // 저장한 Actor와 레벨의 WorldSettings다.
        CHECK(level.Value().actors == HlodYardActors + 1);
        CHECK(world.Get().WithWorldSettings<WorldSettings>([](WorldSettings& settings) noexcept {
            CHECK(settings.streaming.enabled);
            CHECK(settings.streaming.defaultHlodLayer.asset == HlodYardNear);
        }));
        return true;
    }));
}

} // namespace rocks::hlod_yard_content_tests_file
