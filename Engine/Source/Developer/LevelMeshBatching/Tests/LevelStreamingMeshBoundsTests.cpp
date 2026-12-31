#include "MeshBatchTestScene.h"

#include <AssetRuntime/AssetBoundsExtension.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SharedPtr.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <math.h>

// 레벨 저장이 메시 정보가 아직 없는 Component의 크기를 에셋에서 읽는지
// 본다(Docs/Design/WorldStreaming 2.5.1절 WSD21). 크기는 시험용 확장이 메시의
// positiveBoundsExtension에서 읽는다.
namespace level_streaming_mesh_bounds_tests_file {

using namespace rocks;
using namespace rocks::mesh_batch_test;

namespace {

constexpr uint64 CrateMesh = 5871;
constexpr uint64 PlainMesh = 5872;
constexpr uint64 LostMesh = 5873;
constexpr uint64 BodyMesh = 5874;
constexpr uint64 BrokenMesh = 5876;
constexpr uint64 SourceLevelId = 5875;
constexpr const char* SourceLevelPath = "/Game/Maps/BoundsSource";
constexpr Guid PlacedBatch{0x42534e44ull, 1};
constexpr Guid MovedLevel{0x42534e44ull, 2};
constexpr uint64 AuthorSalt = 40;
constexpr Vec3d CrateSize{200.0, 100.0, 50.0};
constexpr Vec3d BodySize{60.0, 40.0, 180.0};
constexpr double YawDegrees = 30.0;
constexpr double BoundsTolerance = 1.0e-6;
constexpr usize MaxFailedAllocations = 65536;
constexpr int32 OwnerCellSize = 1000;

// 확장을 부른 수다. 시험마다 처음에 비운다.
usize meshBoundsReads = 0;

template <class T>
Result<bool> ReadSizeField(Allocator&, ObjectRegistry& registry, const ObjectAccessContext&,
                           ObjectHandle object, Box<double>& box) noexcept {
    ++meshBoundsReads;
    const T* mesh = Pointer<T>(registry, object);
    if (mesh == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    if (mesh->positiveBoundsExtension == Vec3d(0.0, 0.0, 0.0)) {
        return Result<bool>::Success(false);
    }

    // 음수 크기는 손상된 원본을 흉내 낸다.
    if (mesh->positiveBoundsExtension.x < 0.0) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    box = Box<double>(Vec3d(0.0, 0.0, 0.0), mesh->positiveBoundsExtension);
    return Result<bool>::Success(true);
}

constexpr AssetBoundsHook StaticSizeHook{&ReadSizeField<StaticMesh>};
constexpr AssetBoundsHook SkeletalSizeHook{&ReadSizeField<SkeletalMesh>};

// needle이 든 Warning을 센다.
class WarningCounter final : public RuntimeLogSink {
public:
    explicit WarningCounter(StringView text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView text = event.message;
        for (usize start = 0; start + needle.ByteCount() <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle.Data(), needle.ByteCount()) == 0) {
                count += event.level == LogLevel::Warning ? 1 : 0;
                break;
            }
        }

        return Result<void>::Success();
    }

    StringView needle;
    uint32 count = 0;
};

struct SaveLogs {
    SaveLogs() noexcept
        : counter("whose size could not be read"), logs(allocator, Config()), installed(logs) {
        ready = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    WarningCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
    bool ready = false;
};

struct RowBox {
    Vec3d min;
    Vec3d max;

    bool operator==(const RowBox&) const noexcept = default;
};

// 크기 확장을 건 메시 묶기 장면이다.
struct BoundsScene {
    explicit BoundsScene(const char* name) noexcept : batch(name) {
        meshBoundsReads = 0;
        ready = batch.ready &&
                Install(GeneratedType<StaticMesh>::Id(), StaticSizeHook, staticToken) &&
                Install(GeneratedType<SkeletalMesh>::Id(), SkeletalSizeHook, skeletalToken) &&
                NewMesh<StaticMesh>(CrateMesh, "/Game/Meshes/Crate") &&
                SetSize<StaticMesh>(CrateMesh, CrateSize) && SaveAndClose(CrateMesh);
    }

    bool Install(TypeId type, const AssetBoundsHook& hook,
                 AssetTypeHookRegistration& token) noexcept {
        AssetTypeHooks hooks;
        hooks.extension = &hook;
        hooks.extensionKind = AssetBoundsExtension;
        auto registered = batch.scene.hooks.Register(type, hooks);
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        return token.IsActive();
    }

    EditorPackageSet& Packages() noexcept {
        return *batch.scene.set;
    }

    template <class T>
    bool NewMesh(uint64 id, StringView path) noexcept {
        auto logical = ParseLogicalPath(batch.scene.env.allocator, path);
        return logical &&
               Packages().Create(logical.Value(), GeneratedType<T>::Id(), FixedId(id)).IsOk();
    }

    template <class T>
    bool SetSize(uint64 id, const Vec3d& size) noexcept {
        const EditorPackageInfo* info = Packages().Find(FixedId(id));
        if (info == nullptr) {
            return false;
        }

        ObjectRegistry& registry = Packages().Registry();
        auto object = registry.FindChild(Packages().Access(), info->package, StringView());
        if (!object) {
            return false;
        }

        auto borrowed = registry.ResolveForWrite<T>(Packages().Access(), object.Value());
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        value.Value()->positiveBoundsExtension = size;
        return true;
    }

    bool SaveAndClose(uint64 id) noexcept {
        return Packages().Save(FixedId(id), batch.scene.lock, EditorSaveOptions{}).IsOk() &&
               Packages().Close(FixedId(id)).IsOk();
    }

    // 저장한 레벨에서 component를 가진 Actor의 행 상자를 읽는다.
    bool RowOf(LevelAuthor& author, ObjectHandle component, RowBox& out) noexcept {
        return RowOfEntity(author.asset, EntityOf(author, component), out);
    }

    static Guid EntityOf(LevelAuthor& author, ObjectHandle component) noexcept {
        return author.GetWorld().GetEntityId(author.OwnerOf(component));
    }

    // 배치 행은 entity가 배치의 인스턴스 Guid다.
    bool RowOfEntity(uint64 asset, Guid entity, RowBox& out) noexcept {
        const EditorPackageInfo* info = Packages().Find(FixedId(asset));
        if (entity == Guid{} || info == nullptr) {
            return false;
        }

        auto object =
            Packages().Registry().FindChild(Packages().Access(), info->package, StringView());
        const LevelAsset* level =
            object ? Pointer<LevelAsset>(Packages().Registry(), object.Value()) : nullptr;
        if (level == nullptr) {
            return false;
        }

        for (const StreamingActorDescriptor& row : level->streamingDescriptors) {
            if (row.entity == entity) {
                out = RowBox{row.boundsMin, row.boundsMax};
                return true;
            }
        }

        return false;
    }

    MeshBatchScene batch;
    AssetTypeHookRegistration staticToken;
    AssetTypeHookRegistration skeletalToken;
    bool ready = false;
};

bool LoadMesh(LevelAuthor& author, ObjectHandle component, uint64 mesh,
              const Vec3d& size) noexcept {
    SystemAllocator allocator;
    StaticMeshLoadInfo info(allocator);
    info.bounds.origin = size * 0.5;
    info.bounds.boxExtent = size * 0.5;
    info.bounds.sphereRadius = size.Length() * 0.5;
    return author.Edit<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
        return value.ApplyLoadedMeshInfo(FixedId(mesh), info);
    });
}

bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    return fabs(left.x - right.x) <= BoundsTolerance && fabs(left.y - right.y) <= BoundsTolerance &&
           fabs(left.z - right.z) <= BoundsTolerance;
}

// outer가 inner를 담는지다.
bool Contains(const RowBox& outer, const RowBox& inner) noexcept {
    return outer.min.x <= inner.min.x + BoundsTolerance &&
           outer.min.y <= inner.min.y + BoundsTolerance &&
           outer.min.z <= inner.min.z + BoundsTolerance &&
           outer.max.x >= inner.max.x - BoundsTolerance &&
           outer.max.y >= inner.max.y - BoundsTolerance &&
           outer.max.z >= inner.max.z - BoundsTolerance;
}

// 스킨 메시 Component 하나인 Actor를 놓는다. mesh가 0이면 메시를 고르지 않는다.
ObjectHandle Skinned(LevelAuthor& author, uint64 mesh, const Transform& at) noexcept {
    World& world = author.GetWorld();
    const ObjectHandle actor = author.Host(at);
    const ObjectHandle root = RootOf(world, actor);
    auto added = world.AddComponent<SkeletalMeshComponent>(actor);
    if (!added) {
        return ObjectHandle{};
    }

    const bool placed = author.Edit<SkeletalMeshComponent>(
        added.Value(), [&](SkeletalMeshComponent& value) noexcept -> Result<void> {
            if (auto attached = value.AttachTo(root); !attached || mesh == 0) {
                return attached;
            }

            SoftObjectRef<SkinnedAsset> asset(author.side.scene.env.allocator);
            if (auto assigned = asset.TryAssign(FixedId(mesh), StringView()); !assigned) {
                return assigned;
            }

            return value.SetSkinnedAsset(asset);
        });
    return placed ? added.Value() : ObjectHandle{};
}

bool LoadSkinned(LevelAuthor& author, ObjectHandle component, uint64 mesh,
                 const Vec3d& size) noexcept {
    Allocator& allocator = author.side.scene.env.allocator;
    auto made = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
    if (!made) {
        return false;
    }

    ComponentBounds& bounds = made.Value()->bounds;
    bounds.origin = size * 0.5;
    bounds.boxExtent = size * 0.5;
    bounds.sphereRadius = size.Length() * 0.5;
    SharedPtr<const SkinnedMeshShared> shared(Move(made.Value()));
    return author.Edit<SkeletalMeshComponent>(
        component, [&](SkeletalMeshComponent& value) noexcept {
            return value.ApplyLoadedSkinnedMesh(FixedId(mesh), shared);
        });
}

Transform Placed() noexcept {
    return Transform(Rotator<double>(0.0, YawDegrees, 0.0).ToQuaternion(),
                     Vec3d(1000.0, -500.0, 20.0), Vec3d(1.0, 2.0, 0.5));
}

} // namespace

// 메시 정보가 없이 저장한 행 = 같은 크기의 메시 정보를 넣고 저장한 행이다. 같은 메시를 쓰는 셋은
// 에셋을 한 번만 읽는다. 저장 뒤 메시 패키지는 열려 있다: 의존 테이블이 레벨이 쓰는 에셋을
// 객체 참조로 잡는다. 크기를 읽는 단계가 패키지를 닫는지는 LevelStreaming_OwnersReadMeshBounds가
// 본다.
TEST(LevelStreaming_UnloadedMeshBoundsMatchLoaded) {
    BoundsScene scene("streaming-mesh-bounds");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    const ObjectHandle plain = author.Mesh(CrateMesh, Placed());
    const ObjectHandle scaled = author.Mesh(CrateMesh, Placed());
    REQUIRE(author.Edit<StaticMeshComponent>(
        scaled, [](StaticMeshComponent& value) noexcept { return value.SetBoundsScale(2.0f); }));
    const Transform instances[] = {Transform{}, Placed()};
    const ObjectHandle instanced = author.Instanced(CrateMesh, Placed(), instances);
    REQUIRE(author.Save());
    CHECK(meshBoundsReads == 1);

    const ObjectHandle components[] = {plain, scaled, instanced};
    RowBox unloaded[3];
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(scene.RowOf(author, components[index], unloaded[index]));
        CHECK(!(unloaded[index].min == unloaded[index].max));
        REQUIRE(LoadMesh(author, components[index], CrateMesh, CrateSize));
    }

    REQUIRE(author.Save());
    CHECK(meshBoundsReads == 1);
    for (usize index = 0; index < 3; ++index) {
        RowBox loaded;
        REQUIRE(scene.RowOf(author, components[index], loaded));
        CHECK(loaded == unloaded[index]);
    }
}

// 고치는 중인 열린 메시는 고친 크기를 쓰고, 저장 뒤에도 열린 채다.
TEST(LevelStreaming_OpenMeshBoundsUseEditedValue) {
    constexpr Vec3d edited{40.0, 60.0, 80.0};
    BoundsScene scene("streaming-mesh-edited");
    REQUIRE(scene.ready);
    REQUIRE(scene.Packages().Open(FixedId(CrateMesh)));
    REQUIRE(scene.SetSize<StaticMesh>(CrateMesh, edited));
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    const ObjectHandle component = author.Mesh(CrateMesh, Transform{});
    REQUIRE(author.Save());
    RowBox row;
    REQUIRE(scene.RowOf(author, component, row));
    CHECK(row.min == Vec3d(0.0, 0.0, 0.0) && row.max == edited);
    CHECK(scene.Packages().Find(FixedId(CrateMesh)) != nullptr);
}

// 읽지 못한 메시(색인에 없음, 크기 없음, 손상)는 Component 위치의 점이고, 저장은 성공하며 한 줄로
// 알린다. 메시를 고르지 않은 Component는 알리지 않는다.
TEST(LevelStreaming_UnreadableMeshBoundsWarnOnce) {
    BoundsScene scene("streaming-mesh-missing");
    REQUIRE(scene.ready && scene.NewMesh<StaticMesh>(PlainMesh, "/Game/Meshes/Plain") &&
            scene.SaveAndClose(PlainMesh) &&
            scene.NewMesh<StaticMesh>(BrokenMesh, "/Game/Meshes/Broken") &&
            scene.SetSize<StaticMesh>(BrokenMesh, Vec3d(-1.0, 1.0, 1.0)) &&
            scene.SaveAndClose(BrokenMesh));
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    author.Spawn<StaticMeshActor>();
    {
        SaveLogs logs;
        REQUIRE(logs.ready && author.Save());
        CHECK(logs.Count() == 0);
    }

    const ObjectHandle lost = author.Mesh(LostMesh, Placed());
    const ObjectHandle plain = author.Mesh(PlainMesh, Placed());
    const ObjectHandle broken = author.Mesh(BrokenMesh, Placed());
    const ObjectHandle crate = author.Mesh(CrateMesh, Placed());
    SaveLogs logs;
    REQUIRE(logs.ready && author.Save());
    CHECK(logs.Count() == 1);
    for (const ObjectHandle component : {lost, plain, broken}) {
        RowBox row;
        REQUIRE(scene.RowOf(author, component, row));
        CHECK(row.min == Placed().translation && row.max == Placed().translation);
    }

    RowBox row;
    REQUIRE(scene.RowOf(author, crate, row));
    CHECK(!(row.min == row.max));
}

// 스킨 메시와, leader의 bounds나 고정 bounds를 쓰는 follower도 메시를 읽고 저장한 행과 같다.
TEST(LevelStreaming_UnloadedSkinnedMeshBoundsMatchLoaded) {
    BoundsScene scene("streaming-skinned-bounds");
    REQUIRE(scene.ready && scene.NewMesh<SkeletalMesh>(BodyMesh, "/Game/Meshes/Body") &&
            scene.SetSize<SkeletalMesh>(BodyMesh, BodySize) && scene.SaveAndClose(BodyMesh));
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    Transform uniform = Placed();
    uniform.scale = Vec3d(2.0, 2.0, 2.0);
    const ObjectHandle body = Skinned(author, BodyMesh, Placed());
    const ObjectHandle follower = Skinned(author, BodyMesh, uniform);
    const ObjectHandle fixedLeader = Skinned(author, BodyMesh, Transform{});
    // 자기 메시가 없는 follower다. leader의 고정 bounds를 쓴다.
    const ObjectHandle bare = Skinned(author, 0, Placed());
    REQUIRE(!body.IsNull() && !follower.IsNull() && !fixedLeader.IsNull() && !bare.IsNull());
    REQUIRE(author.Edit<SkeletalMeshComponent>(
        body, [](SkeletalMeshComponent& value) noexcept { return value.SetBoundsScale(1.5f); }));
    REQUIRE(
        author.Edit<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& value) noexcept {
            value.SetUseBoundsFromLeaderPoseComponent(true);
            return value.SetLeaderPoseComponent(body);
        }));
    REQUIRE(
        author.Edit<SkeletalMeshComponent>(fixedLeader, [](SkeletalMeshComponent& value) noexcept {
            value.SetComponentUseFixedSkeletonBounds(true);
            return Result<void>::Success();
        }));
    REQUIRE(author.Edit<SkeletalMeshComponent>(bare, [&](SkeletalMeshComponent& value) noexcept {
        return value.SetLeaderPoseComponent(fixedLeader);
    }));
    REQUIRE(author.Save());
    CHECK(meshBoundsReads == 1);

    const ObjectHandle components[] = {body, follower, fixedLeader, bare};
    constexpr usize Count = sizeof(components) / sizeof(components[0]);
    RowBox unloaded[Count];
    for (usize index = 0; index < Count; ++index) {
        REQUIRE(scene.RowOf(author, components[index], unloaded[index]));
        CHECK(!(unloaded[index].min == unloaded[index].max));
    }

    // follower만 메시가 왔고 leader는 아직 기다린다.
    REQUIRE(LoadSkinned(author, follower, BodyMesh, BodySize));
    REQUIRE(author.Save());
    CHECK(meshBoundsReads == 2);
    RowBox waiting;
    REQUIRE(scene.RowOf(author, follower, waiting));
    CHECK(waiting == unloaded[1]);

    REQUIRE(LoadSkinned(author, body, BodyMesh, BodySize) &&
            LoadSkinned(author, fixedLeader, BodyMesh, BodySize));
    REQUIRE(author.Save());
    CHECK(meshBoundsReads == 2);
    for (usize index = 0; index < Count; ++index) {
        RowBox loaded;
        REQUIRE(scene.RowOf(author, components[index], loaded));
        CHECK(loaded == unloaded[index]);
    }
}

// 펼친 prefab 배치의 메시도 읽어 배치 행에 넣는다.
TEST(LevelStreaming_UnloadedMeshBoundsInPlacement) {
    constexpr Vec3d meshAt{100.0, 0.0, 0.0};
    constexpr Vec3d batchAt{4000.0, 300.0, 0.0};
    BoundsScene scene("streaming-mesh-placement");
    REQUIRE(scene.ready);
    {
        LevelAuthor source(scene.batch.scene, SourceLevelId, SourceLevelPath, AuthorSalt);
        REQUIRE(source.ready);
        source.Mesh(CrateMesh, At(meshAt.x, meshAt.y, meshAt.z));
        REQUIRE(source.Save());
    }

    REQUIRE(scene.batch.Batch(SourceLevelId));
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready &&
            author.PlacePrefab(PlacedBatch, BatchPrefabId, At(batchAt.x, batchAt.y, batchAt.z)));
    REQUIRE(author.Save());
    RowBox row;
    REQUIRE(scene.RowOfEntity(LevelId, PlacedBatch, row));
    CHECK(Near(row.min, batchAt + meshAt));
    CHECK(Near(row.max, batchAt + meshAt + CrateSize));
}

// 옮겨서 편입한 레벨도 레벨 좌표의 행을 적는다. TRS로 나눌 수 없는 Component(shear)는 월드 상자를
// 옮기므로 옮기지 않은 레벨의 행보다 넓을 수 있다. 메시가 없는 데칼은 지역 bounds만 답한다.
TEST(LevelStreaming_UnloadedMeshBoundsInMovedLevel) {
    BoundsScene scene("streaming-mesh-moved");
    REQUIRE(scene.ready);
    Guid plain;
    Guid sheared;
    Guid decal;
    RowBox still;
    RowBox stillSheared;
    RowBox stillDecal;
    {
        LevelAuthor source(scene.batch.scene, SourceLevelId, SourceLevelPath, AuthorSalt);
        REQUIRE(source.ready);
        const ObjectHandle whole = source.Mesh(CrateMesh, Placed());
        plain = BoundsScene::EntityOf(source, whole);
        Transform stretched;
        stretched.scale = Vec3d(1.0, 3.0, 1.0);
        Transform turned;
        turned.rotation = Rotator<double>(0.0, YawDegrees, 0.0).ToQuaternion();
        const ObjectHandle component =
            source.AttachMesh<StaticMeshComponent>(source.Host(stretched), CrateMesh, turned);
        bool divisible = true;
        REQUIRE(
            source.Edit<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
                divisible = value.TryWorldTransform().IsOk();
            }));
        REQUIRE(!divisible);
        sheared = BoundsScene::EntityOf(source, component);
        const ObjectHandle marked = source.Host(Placed());
        const auto added = source.GetWorld().AddComponent<DecalComponent>(marked);
        REQUIRE(added);
        const ObjectHandle root = RootOf(source.GetWorld(), marked);
        REQUIRE(source.Edit<DecalComponent>(
            added.Value(), [&](DecalComponent& value) noexcept { return value.AttachTo(root); }));
        decal = source.GetWorld().GetEntityId(marked);
        REQUIRE(source.Save());
        REQUIRE(scene.RowOfEntity(SourceLevelId, plain, still) &&
                scene.RowOfEntity(SourceLevelId, sheared, stillSheared) &&
                scene.RowOfEntity(SourceLevelId, decal, stillDecal));
        CHECK(!(stillDecal.min == stillDecal.max));
        CHECK(!(still.min == still.max) && !(stillSheared.min == stillSheared.max));

        // 메시를 읽은 뒤의 행과 같다. shear도 회전과 크기를 잃지 않는다.
        REQUIRE(LoadMesh(source, whole, CrateMesh, CrateSize) &&
                LoadMesh(source, component, CrateMesh, CrateSize) && source.Save());
        RowBox loaded;
        REQUIRE(scene.RowOfEntity(SourceLevelId, plain, loaded));
        CHECK(loaded == still);
        REQUIRE(scene.RowOfEntity(SourceLevelId, sheared, loaded));
        CHECK(loaded == stillSheared);
    }

    LevelAuthor host(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(host.ready);
    LevelInstanceOpen instance;
    instance.transform.translation = Vec3d(700.0, -90.0, 15.0);
    instance.transform.rotation = Rotator<double>(0.0, YawDegrees, 0.0).ToQuaternion();
    instance.instance = MovedLevel;
    PlacementScene& owner = scene.batch.scene;
    AssetDiagnostic failure;
    auto opened = OpenLevelInstance(owner.env.allocator, *owner.set, host.GetWorld(),
                                    FixedId(SourceLevelId), instance, &failure);
    REQUIRE(opened && host.GetWorld().Settle());
    REQUIRE(SaveLevel(owner.env.allocator, *owner.set, owner.lock, host.GetWorld(),
                      opened.Value().level, FixedId(SourceLevelId)));
    RowBox moved;
    RowBox movedSheared;
    RowBox movedDecal;
    REQUIRE(scene.RowOfEntity(SourceLevelId, plain, moved) &&
            scene.RowOfEntity(SourceLevelId, sheared, movedSheared) &&
            scene.RowOfEntity(SourceLevelId, decal, movedDecal));
    CHECK(Near(movedDecal.min, stillDecal.min) && Near(movedDecal.max, stillDecal.max));
    CHECK(Near(moved.min, still.min) && Near(moved.max, still.max));
    CHECK(Contains(movedSheared, stillSheared));
}

// 회전 각이 달라도 읽기 전과 뒤의 행이 bit까지 같다(행렬을 나눴다 합치지 않는다).
TEST(LevelStreaming_UnloadedMeshBoundsMatchAtManyAngles) {
    constexpr uint32 Angles = 24;
    constexpr double AngleStep = 7.0;
    BoundsScene scene("streaming-mesh-angles");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    ObjectHandle components[Angles];
    for (uint32 index = 0; index < Angles; ++index) {
        Transform at = Placed();
        at.rotation =
            Rotator<double>(3.0, AngleStep * static_cast<double>(index + 1), 11.0).ToQuaternion();
        components[index] = author.Mesh(CrateMesh, at);
    }

    REQUIRE(author.Save());
    RowBox unloaded[Angles];
    for (uint32 index = 0; index < Angles; ++index) {
        REQUIRE(scene.RowOf(author, components[index], unloaded[index]));
        REQUIRE(LoadMesh(author, components[index], CrateMesh, CrateSize));
    }

    REQUIRE(author.Save());
    for (uint32 index = 0; index < Angles; ++index) {
        RowBox loaded;
        REQUIRE(scene.RowOf(author, components[index], loaded));
        CHECK(loaded == unloaded[index]);
    }
}

// Tryout은 스트리밍을 켠 레벨에서만 메시를 읽는다. 할당이 하나라도 실패하면 OutOfMemory이고,
// 읽으려고 연 패키지는 남지 않는다.
TEST(LevelStreaming_TryoutReadsMeshBounds) {
    BoundsScene scene("streaming-mesh-tryout");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    const ObjectHandle component = author.Mesh(CrateMesh, Transform{});
    REQUIRE(author.GetWorld().Settle());
    PlacementScene& owner = scene.batch.scene;
    TryoutLevelBody body(owner.env.allocator);
    REQUIRE(EncodeLevelForTryout(owner.env.allocator, author.GetWorld(), author.side.level, body,
                                 &owner.hooks));
    const auto encode = [&](Allocator& allocator) noexcept {
        return EncodeLevelStreamingForTryout(allocator, author.GetWorld(), author.side.level,
                                             owner.hooks, *owner.set, body);
    };
    REQUIRE(encode(owner.env.allocator));
    CHECK(!body.streaming.enabled && meshBoundsReads == 0);

    REQUIRE(author.Edit<WorldSettings>(
        author.GetWorld().LevelWorldSettings(author.side.level),
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; }));
    REQUIRE(encode(owner.env.allocator));
    CHECK(body.streaming.enabled && meshBoundsReads == 1);
    const Guid entity = BoundsScene::EntityOf(author, component);
    const auto hasCrateRow = [&]() noexcept {
        for (const StreamingActorDescriptor& row : body.streaming.descriptors) {
            if (row.entity == entity) {
                return row.boundsMin == Vec3d(0.0, 0.0, 0.0) && row.boundsMax == CrateSize;
            }
        }

        return false;
    };
    CHECK(hasCrateRow());

    test::NFailAllocator failing(owner.env.allocator);
    bool finished = false;
    for (usize fail = 1; fail <= MaxFailedAllocations && !finished; ++fail) {
        failing.FailOnAttempt(fail);
        auto encoded = encode(failing);
        finished = encoded.IsOk();
        CHECK(finished || encoded.Error() == ErrorCode::OutOfMemory);
        CHECK(finished || !body.streaming.enabled);
        CHECK(scene.Packages().Find(FixedId(CrateMesh)) == nullptr);
    }

    CHECK(finished && hasCrateRow());
}

// 굽기가 셀마다 atlas를 나눌 때 쓰는 셀 번호다. 메시를 아직 읽지 않은 World의 행도 저장된 행,
// 메시를 읽은 World의 행과 같은 셀이다. 상자를 셀 경계 앞에 놓아서, 크기를 모르고 점으로 보면 다른
// 셀이 된다.
TEST(LevelStreaming_OwnersReadMeshBounds) {
    BoundsScene scene("streaming-mesh-owners");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    REQUIRE(author.Edit<WorldSettings>(author.GetWorld().LevelWorldSettings(author.side.level),
                                       [](WorldSettings& settings) noexcept {
                                           settings.streaming.enabled = true;
                                           settings.streaming.mainGrid.cellSize = OwnerCellSize;
                                       }));
    Transform at;
    at.translation = Vec3d(100.0, 100.0, 0.0);
    const ObjectHandle inside = author.Mesh(CrateMesh, at);
    // 가운데가 x = 1050이라 둘째 셀이다. 점으로 보면 첫째 셀이다.
    at.translation = Vec3d(950.0, 100.0, 0.0);
    const ObjectHandle crossing = author.Mesh(CrateMesh, at);

    PlacementScene& owner = scene.batch.scene;
    const auto list = [&](LevelStreamingRowSource source, LevelStreamingOwners& out) noexcept {
        return ListLevelStreamingOwners(owner.env.allocator, author.GetWorld(), author.side.level,
                                        *owner.set, source, out);
    };
    const auto cellOf = [&](const LevelStreamingOwners& owners, ObjectHandle component) noexcept {
        const uint32* cell = owners.actors.Find(BoundsScene::EntityOf(author, component));
        CHECK(cell != nullptr);
        return cell != nullptr ? *cell : NumericLimits<uint32>::Max();
    };

    LevelStreamingOwners unloaded(owner.env.allocator);
    REQUIRE(list(LevelStreamingRowSource::World, unloaded));
    CHECK(meshBoundsReads == 1);
    CHECK(scene.Packages().Find(FixedId(CrateMesh)) == nullptr);
    CHECK(unloaded.actors.Count() == 2);
    CHECK(cellOf(unloaded, inside) != cellOf(unloaded, crossing));

    // 저장이 한 번 더 읽고, 저장된 행을 쓸 때는 읽지 않는다.
    REQUIRE(author.Save());
    CHECK(meshBoundsReads == 2);
    LevelStreamingOwners saved(owner.env.allocator);
    REQUIRE(list(LevelStreamingRowSource::SavedLevel, saved));
    CHECK(meshBoundsReads == 2);

    REQUIRE(LoadMesh(author, inside, CrateMesh, CrateSize));
    REQUIRE(LoadMesh(author, crossing, CrateMesh, CrateSize));
    LevelStreamingOwners loaded(owner.env.allocator);
    REQUIRE(list(LevelStreamingRowSource::World, loaded));
    CHECK(meshBoundsReads == 2);
    for (const ObjectHandle component : {inside, crossing}) {
        CHECK(cellOf(saved, component) == cellOf(unloaded, component));
        CHECK(cellOf(loaded, component) == cellOf(unloaded, component));
    }
}

// 자동 저장·Tryout이 쓰는 사본 저장도 크기를 읽는다.
TEST(LevelStreaming_SaveCopyReadsMeshBounds) {
    BoundsScene scene("streaming-mesh-copy");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.batch.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    author.Mesh(CrateMesh, Placed());
    REQUIRE(author.GetWorld().Settle());
    PlacementScene& owner = scene.batch.scene;
    String copy(owner.env.allocator);
    REQUIRE(copy.TryAssign(owner.project.layout.SavedDirectory()) &&
            copy.TryAppend("/Autosaves/Game/Maps/Bounds.rasset"));
    REQUIRE(SaveLevelCopy(owner.env.allocator, *owner.set, author.GetWorld(), author.side.level,
                          FixedId(LevelId), copy.View()));
    CHECK(meshBoundsReads == 1);
}

} // namespace level_streaming_mesh_bounds_tests_file
