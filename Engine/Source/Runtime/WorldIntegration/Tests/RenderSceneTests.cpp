#include <RenderBase/Tests/RecordingDevice.h>

#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 렌더 장면 송신 시험이다(Docs/Design/Renderer 23.7절 RS0b4b): 실제 월드·정적 메시 컴포넌트와 가짜
// 렌더 자원, Inline 렌더 lane(표지)으로 연결 규칙을 본다.
using namespace rocks;
using rocks::render::testing::RecordingDevice;

namespace render_scene_tests_file {

constexpr AssetId MeshAsset{Guid{0x52534d4553480000ull, 1}};
constexpr AssetId MaterialAsset{Guid{0x52534d4154000000ull, 2}};

class SceneActor final : public Actor {
    ROCKS_NATIVE_TYPE(SceneActor, Actor, 0x7a1e5c03b94d2f18ull, 0x93c4e8a17b2d6f50ull)

public:
    explicit SceneActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 가짜 렌더 자원이다: 메시 하나(section 하나 → slot 0), 머티리얼은 id마다 상태를 시험이 정한다.
struct FakeResources final : public RenderSceneResources {
    struct Entry {
        AssetId asset{};
        int32 users = 0;
        int32 releases = 0;
        MaterialRenderState state = MaterialRenderState::Loading;
    };

    Result<void> AcquireMesh(AssetId mesh) noexcept override {
        return Acquire(mesh);
    }

    void ReleaseMesh(AssetId mesh) noexcept override {
        Release(mesh);
    }

    bool FindMesh(AssetId mesh, StaticMeshRenderInfo& out) const noexcept override {
        const Entry* entry = Find(mesh);
        if (entry == nullptr || !meshReady) {
            return entry != nullptr;
        }

        out.state = StaticMeshRenderState::Ready;
        out.desc = &meshDesc;
        out.sectionMaterialIndices = Span<const uint32>(sectionSlots, 1);
        return true;
    }

    Result<void> AcquireMaterial(AssetId material) noexcept override {
        return Acquire(material);
    }

    void ReleaseMaterial(AssetId material) noexcept override {
        Release(material);
    }

    bool FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept override {
        const Entry* entry = Find(material);
        if (entry == nullptr) {
            return false;
        }

        out.state = entry->state;
        out.desc = entry->state == MaterialRenderState::Ready ? &materialDesc : nullptr;
        return true;
    }

    // 항목을 찾거나 만든다(요청 전에 상태를 정할 때도 쓴다).
    Entry& Ensure(AssetId asset) noexcept {
        Entry* entry = Find(asset);
        if (entry == nullptr) {
            entry = &entries[count++];
            entry->asset = asset;
            entry->state = asset == EngineDefaultSurfaceMaterialId ? MaterialRenderState::Ready
                                                                   : MaterialRenderState::Loading;
        }

        return *entry;
    }

    Result<void> Acquire(AssetId asset) noexcept {
        ++Ensure(asset).users;
        return Result<void>::Success();
    }

    void Release(AssetId asset) noexcept {
        if (Entry* entry = Find(asset)) {
            --entry->users;
            ++entry->releases;
        }
    }

    Entry* Find(AssetId asset) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (entries[index].asset == asset) {
                return &entries[index];
            }
        }

        return nullptr;
    }

    const Entry* Find(AssetId asset) const noexcept {
        return const_cast<FakeResources*>(this)->Find(asset);
    }

    Entry entries[8];
    usize count = 0;
    bool meshReady = true;
    uint32 sectionSlots[1] = {0};
    render::RenderMeshDesc meshDesc;
    render::RenderMaterialDesc materialDesc;
};

bool IsTrue(const Result<bool>& result) noexcept {
    return result && result.Value();
}

struct SceneRig {
    SceneRig() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldIntegrationTypes(modules).IsOk();
        if (registered) {
            auto token = RegisterNativeClass<SceneActor>(types);
            registered = token.IsOk();
            if (token) {
                actorToken = token.Value();
            }
        }

        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        laneStarted = lane.Start(config).IsOk();
        subsystems[0] = RenderSceneSubsystem::Type();
        WorldDesc desc;
        desc.name = "RenderScene";
        desc.context = {0x52534345ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SceneRig() {
        world.Reset();
        connection.Reset();
        if (laneStarted) {
            CHECK(lane.Shutdown());
        }

        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 월드를 시작하고 연결을 붙인다.
    bool Begin() noexcept {
        auto made =
            UniquePtr<RenderSceneConnection>::TryMake(allocator, allocator, resources, lane);
        if (!registered || !laneStarted || !world || !made || !made.Value()->Start()) {
            return false;
        }

        connection = Move(made.Value());
        if (!world->Initialize()) {
            return false;
        }

        scene = world->GetSubsystem<RenderSceneSubsystem>();
        return scene != nullptr && scene->AttachConnection(connection.Get()) && world->BeginPlay();
    }

    // 메시(slot 0 기본 머티리얼 MaterialAsset)를 가진 컴포넌트를 더한다.
    ObjectHandle AddMesh(ObjectHandle& actor) noexcept {
        auto spawned = world->SpawnActor<SceneActor>();
        if (!spawned) {
            return {};
        }

        actor = spawned.Value();
        auto added = world->AddComponent<StaticMeshComponent>(actor);
        if (!added) {
            return {};
        }

        const bool applied = IsTrue(world->With<StaticMeshComponent>(
            added.Value(), [&](StaticMeshComponent& component) noexcept {
                SoftObjectRef<StaticMesh> mesh(allocator);
                mesh.asset = MeshAsset;
                StaticMeshLoadInfo info(allocator);
                info.materialSlotCount = 1;
                return component.SetStaticMesh(mesh).IsOk() &&
                       info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                       component.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
            }));
        return applied ? added.Value() : ObjectHandle{};
    }

    // 한 프레임: Tick(시스템 상태 다시 만들기) → 연결 Update → BuildFrame.
    bool Frame(RenderSceneFrame& frame) noexcept {
        (void)arena.Reset();
        if (!world->Tick(1.0 / 60.0)) {
            return false;
        }

        connection->Update();
        return connection->BuildFrame(arena, nullptr, nullptr, frame).IsOk();
    }

    bool Settle() noexcept {
        auto marker = lane.PostMarker();
        return marker && lane.WaitMarker(marker.Value());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    bool registered = false;
    RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    bool laneStarted = false;
    FakeResources resources;
    FrameArena arena{allocator};
    WorldSubsystemType subsystems[1];
    UniquePtr<RenderSceneConnection> connection;
    UniquePtr<World> world;
    RenderSceneSubsystem* scene = nullptr;
};

// 머티리얼이 준비되기 전에는 인스턴스를 넣지 않고(기본 머티리얼은 첫 packet), 준비되면
// 메시·머티리얼 추가와 인스턴스 추가가 한 packet에 실린다. 한 프레임 여러 이동은 변환 항목 하나이고
// 다시 만들지 않는다. 받아들여지지 않은 packet의 변경은 다음 packet에 다시 실린다. 컴포넌트를
// 지우면 인스턴스· 메시·머티리얼 제거가 실리고, 자원은 lane 표지가 도달한 뒤에 놓인다.
TEST(WorldIntegration_RenderSceneSendsWhenReadyAndRetiresAfterMarker) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::SceneChangeList& first = frame.packets[0].changes;
    CHECK(first.adds.IsEmpty());
    CHECK(!first.engineDefaultMaterial.IsNull());
    REQUIRE(first.materialAdds.Size() == 1);
    CHECK(first.materialAdds[0].id == first.engineDefaultMaterial);
    // 메시는 준비돼 있어 첫 packet에 추가된다(인스턴스는 머티리얼을 기다린다).
    REQUIRE(first.meshAdds.Size() == 1);
    const render::RenderMeshId meshId = first.meshAdds[0].id;
    rig.connection->Commit(true);
    CHECK(rig.scene->PendingPrimitives() == 1 && rig.scene->LivePrimitives() == 0);

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& second = frame.packets[0].changes;
    CHECK(second.engineDefaultMaterial.IsNull());
    REQUIRE(second.adds.Size() == 1 && second.meshAdds.IsEmpty() &&
            second.materialAdds.Size() == 1);
    CHECK(second.adds[0].desc.mesh == meshId);
    REQUIRE(second.adds[0].desc.sectionMaterials.Size() == 1);
    CHECK(second.adds[0].desc.sectionMaterials[0] == second.materialAdds[0].id);
    const render::RenderInstanceId instance = second.adds[0].id;
    rig.connection->Commit(true);
    CHECK(rig.scene->LivePrimitives() == 1);

    // 한 프레임 두 번 이동 → 변환 하나(마지막 위치), 다시 만들기 없음(추가 없음).
    const auto move = [&](double x) noexcept {
        return IsTrue(rig.world->With<StaticMeshComponent>(
            component, [x](StaticMeshComponent& value) noexcept {
                return value.SetRelativeLocation(Vec3d(x, 0.0, 0.0)).IsOk();
            }));
    };
    REQUIRE(move(10.0));
    REQUIRE(move(20.0));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& moved = frame.packets[0].changes;
    CHECK(moved.adds.IsEmpty() && moved.removes.IsEmpty());
    REQUIRE(moved.transforms.Size() == 1);
    CHECK(moved.transforms[0].id == instance);
    CHECK(moved.transforms[0].localToWorld.GetTranslation().x == 20.0);
    // 받아들여지지 않으면 다음 packet에 다시 실린다.
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.transforms.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.transforms.IsEmpty());
    rig.connection->Commit(true);

    // 지우면 인스턴스·메시·머티리얼 제거가 한 packet에 실리고 자원은 표지 뒤에 놓인다.
    REQUIRE(rig.world->DestroyComponent(component));
    // 거부된 프레임의 제거는 다음 packet에 다시 실린다(slot은 받아들여진 뒤에만 다시 쓴다).
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.meshRemoves.Size() == 1);
    rig.connection->Commit(false);
    CHECK(rig.connection->PendingReleases() == 2);
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& removed = frame.packets[0].changes;
    REQUIRE(removed.removes.Size() == 1);
    CHECK(removed.removes[0] == instance);
    CHECK(removed.meshRemoves.Size() == 1 && removed.materialRemoves.Size() == 1);
    rig.connection->Commit(true);
    CHECK(rig.connection->PendingReleases() == 2);
    CHECK(rig.resources.Find(MeshAsset)->releases == 0);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.connection->PendingReleases() == 0);
    CHECK(rig.resources.Find(MeshAsset)->releases == 1);
    CHECK(rig.resources.Find(MaterialAsset)->releases == 1);
}

// 숨은 컴포넌트는 장면에 넣지 않는다(UE ShouldComponentAddToScene). 보이게 하면 Render 상태를 다시
// 만들어 들어간다.
TEST(WorldIntegration_RenderSceneSkipsHiddenComponents) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.world->With<StaticMeshComponent>(
        component, [](StaticMeshComponent& value) noexcept { value.SetVisibility(false); }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.adds.IsEmpty());
    CHECK(rig.scene->LivePrimitives() == 0 && rig.scene->PendingPrimitives() == 0);
    rig.connection->Commit(true);
    REQUIRE(rig.world->With<StaticMeshComponent>(
        component, [](StaticMeshComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Frame(frame));
    // 같은 프레임에 준비된 인스턴스의 메시·머티리얼 추가가 같은 packet에 함께 실린다(리뷰 — 전역
    // 추가는 모든 월드 Prepare 뒤에 정한다).
    const render::SceneChangeList& shown = frame.packets[0].changes;
    REQUIRE(shown.adds.Size() == 1);
    REQUIRE(shown.meshAdds.Size() == 1 && shown.materialAdds.Size() == 1);
    CHECK(shown.adds[0].desc.mesh == shown.meshAdds[0].id);
    CHECK(shown.adds[0].desc.sectionMaterials[0] == shown.materialAdds[0].id);
    rig.connection->Commit(true);
}

// 기본 머티리얼이 Ready 전에는 packet을 만들지 않는다(엔진 시작 gate 대용).
TEST(WorldIntegration_RenderSceneWaitsForEngineDefault) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).state = MaterialRenderState::Loading;
    CHECK(!rig.connection->IsReady());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets.IsEmpty());
    rig.connection->Commit(true);
    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(!frame.packets[0].changes.engineDefaultMaterial.IsNull());
    rig.connection->Commit(true);
}

} // namespace render_scene_tests_file
