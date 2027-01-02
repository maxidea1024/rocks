#include "../../WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "../../WorldStreaming/Tests/StreamingWorldTestSupport.h"
#include "../Private/HlodConfig.h"

#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <Hlod/HlodModule.h>
#include <Hlod/HlodSubsystem.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

// 셀을 스트리밍하는 World에서 대신이 셀과 바뀌는 시험이다(Docs/Design/Hlod 6장). 렌더 자원만
// 흉내 낸다.
namespace rocks::hlod_subsystem_tests_file {

using namespace streaming_world_test;
using test::render_scene_test_support::FakeResources;
using test::render_scene_test_support::IsTrue;
using test::render_scene_test_support::MaterialAsset;
using test::render_scene_test_support::MeshLodCount;

namespace {

constexpr AssetId NearMesh{Guid{0x484c4f4453000000ull, 1}};
constexpr AssetId FarMesh{Guid{0x484c4f4453000000ull, 2}};
constexpr uint64 Second = 1'000'000'000;
// 가까운 셀과, 그것을 대신하는 셀이다.
constexpr uint32 NearCell = 0;
constexpr uint32 FarCell = 1;

// 장면과 HLOD의 CVar가 있는 설정이다. World보다 오래 살아야 한다.
struct HlodConsole {
    HlodConsole() noexcept
        : ready(RegisterWorldIntegrationSettings(settings.Context()) &&
                RegisterHlodConfig(settings.Context()) && settings.Context().Sync()) {
    }

    bool Set(StringView name, StringView value) noexcept {
        config::ConfigContext& context = settings.Context();
        return context.AddAssignment(config::ConfigLayer::Console, "test", name, value).IsOk() &&
               context.Sync().IsOk();
    }

    test::config::ConfigFixture settings;
    bool ready = false;
};

struct HlodSceneOptions {
    bool rendering = true;
    bool isDedicatedServer = false;
    // 참이면 셀 표가 아는 Actor와 셀에 든 Actor가 다르다.
    bool unknownActor = false;
    config::ConfigContext* settings = nullptr;
};

struct HlodScene {
    explicit HlodScene(const HlodSceneOptions& sceneOptions = {}) noexcept : options(sceneOptions) {
        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        laneStarted = lane.Start(config).IsOk();
        for (const AssetId asset : {NearMesh, FarMesh, MaterialAsset}) {
            resources.Ensure(asset).state = MaterialRenderState::Ready;
        }

        SceneOptions made;
        made.cells = 2;
        made.hlod = true;
        made.settings = options.settings;
        made.registerTypes = [](ModuleRegistration& modules) noexcept {
            return RegisterWorldIntegrationTypes(modules).IsOk() &&
                   RegisterHlodTypes(modules).IsOk();
        };
        made.writeCell = &WriteCell;
        made.prepareWorld = &PrepareWorld;
        made.prepareUser = this;
        auto built = UniquePtr<StreamingScene>::TryMake(allocator, made);
        if (!laneStarted || !built || !built.Value()->ready) {
            return;
        }

        streamed = Move(built.Value());
        hlod = streamed->world->GetSubsystem<HlodSubsystem>();
        render = streamed->world->GetSubsystem<RenderSceneSubsystem>();
        if (hlod == nullptr) {
            return;
        }

        hlod->SetClock([](void* context) noexcept { return *static_cast<uint64*>(context); },
                       &clock);
        // 먼 셀은 늘 바란다. 가까운 셀은 첫 소스가 정한다.
        streamed->provider.count = 2;
        streamed->provider.places[1] = Vec3d(CellSpacing, 0.0, 0.0);
        if (render == nullptr) {
            ready = true;
            return;
        }

        auto link =
            UniquePtr<RenderSceneConnection>::TryMake(allocator, allocator, resources, lane);
        ready = link && link.Value()->Start().IsOk();
        if (ready) {
            connection = Move(link.Value());
            ready = render->AttachConnection(connection.Get()).IsOk();
        }
    }

    ~HlodScene() {
        streamed.Reset();
        connection.Reset();
        if (laneStarted) {
            CHECK(lane.Shutdown());
        }
    }

    // 셀마다 메시 하나를 둔다. 먼 셀은 숨긴 HlodActor에 둔다.
    static bool WriteCell(StreamingScene& scene, World& source, ObjectHandle level,
                          uint32 cell) noexcept {
        HlodScene& self = *static_cast<HlodScene*>(scene.options.prepareUser);
        SpawnParams params;
        params.level = level;
        const bool isFar = cell == FarCell;
        auto actor =
            isFar ? source.SpawnActor<HlodActor>(params) : source.SpawnActor<Actor>(params);
        if (!actor) {
            return false;
        }

        auto mesh = source.AddComponent<StaticMeshComponent>(actor.Value());
        if (!mesh || !SetMesh(source, self.allocator, mesh.Value(), isFar ? FarMesh : NearMesh)) {
            return false;
        }

        return !isFar || IsTrue(source.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            scene.hlodActor = self.options.unknownActor ? Guid{9, 9} : value.GetEntityGuid();
            // 모르는 것은 보이는 채로 저장해, 숨기는 것이 subsystem인지 본다.
            return value.SetActorHiddenInGame(!self.options.unknownActor).IsOk();
        }));
    }

    static bool PrepareWorld(StreamingScene& scene, WorldDesc& desc, void* user) noexcept {
        HlodScene& self = *static_cast<HlodScene*>(user);
        usize count = 0;
        for (const WorldSubsystemType& type : desc.subsystems) {
            self.subsystems[count++] = type;
        }

        // 의존 순서는 World가 맞춘다.
        self.subsystems[count++] = HlodSubsystem::Type();
        if (self.options.rendering) {
            self.subsystems[count++] = RenderSceneSubsystem::Type();
        }

        desc.subsystems = Span<const WorldSubsystemType>(self.subsystems, count);
        desc.isDedicatedServer = self.options.isDedicatedServer;
        (void)scene;
        return true;
    }

    static bool SetMesh(World& world, Allocator& allocator, ObjectHandle mesh,
                        AssetId asset) noexcept {
        return IsTrue(
            world.With<StaticMeshComponent>(mesh, [&](StaticMeshComponent& component) noexcept {
                SoftObjectRef<StaticMesh> reference(allocator);
                reference.asset = asset;
                return component.SetStaticMesh(reference).IsOk();
            }));
    }

    // 셀에서 온 메시의 정보를 넣는다. 이 World에는 에셋을 읽어 주는 것이 없다.
    bool DeliverMeshes() noexcept {
        World& world = *streamed->world;
        bool delivered = true;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
                for (const ObjectHandle component : value.Components()) {
                    delivered = delivered && DeliverMesh(world, component);
                }
            });
        });
        return delivered;
    }

    // 메시 컴포넌트가 아니거나 이미 넣은 것은 그대로 둔다.
    bool DeliverMesh(World& world, ObjectHandle component) noexcept {
        for (const ObjectHandle done : deliveredMeshes) {
            if (done == component) {
                return true;
            }
        }

        const auto applied =
            world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
                StaticMeshLoadInfo info(allocator);
                info.materialSlotCount = 1;
                info.renderLodCount = MeshLodCount;
                return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                       mesh.ApplyLoadedMeshInfo(mesh.GetStaticMesh().asset, info).IsOk();
            });
        return !applied || (applied.Value() && deliveredMeshes.TryPushBack(component).IsOk());
    }

    // asset의 메시만 아직 올라오지 않은 것으로 한다. null이면 모두 왔다.
    void Delay(AssetId asset) noexcept {
        resources.waitingAsset = asset;
        resources.waitingLod = asset.IsNull() ? NumericLimits<uint32>::Max() : 0;
    }

    // 게임 프레임마다 장면도 한 번 보낸다.
    bool Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            if (!streamed->Frame() || !DeliverMeshes()) {
                return false;
            }

            if (connection) {
                (void)arena.Reset();
                RenderSceneFrame sent;
                connection->Update();
                if (!connection->BuildFrame(arena, nullptr, nullptr, sent)) {
                    return false;
                }

                if (!NoteRows(sent.packets[0].changes)) {
                    return false;
                }

                connection->Commit(true);
                auto marker = lane.PostMarker();
                if (!marker || !lane.WaitMarker(marker.Value())) {
                    return false;
                }
            }
        }

        return true;
    }

    // 그리는 행을 센다. 한 번 그린 뒤 아무것도 그리지 않는 프레임이 구멍이다.
    bool NoteRows(const render::SceneChangeList& changes) noexcept {
        for (const render::RenderInstanceId& removed : changes.removes) {
            for (usize index = 0; index < drawnRows.Size(); ++index) {
                if (drawnRows[index] == removed) {
                    (void)drawnRows.TryRemoveAtSwap(index);
                    break;
                }
            }
        }

        for (const render::RenderInstanceAdd& added : changes.adds) {
            if ((added.desc.flags & render::RenderInstanceVisible) != 0 &&
                !drawnRows.TryPushBack(added.id)) {
                return false;
            }
        }

        hasDrawn = hasDrawn || !drawnRows.IsEmpty();
        emptyFrames += hasDrawn && drawnRows.IsEmpty() ? 1 : 0;
        return true;
    }

    // 먼 셀의 HlodActor다.
    ObjectHandle Far() noexcept {
        ObjectHandle found;
        streamed->world->ForEachActor([&](ObjectHandle actor) noexcept {
            if (streamed->world->With<HlodActor>(actor, [](HlodActor&) noexcept {})) {
                found = actor;
            }
        });
        return found;
    }

    bool IsFarHidden() noexcept {
        return IsTrue(streamed->world->With<Actor>(
            Far(), [](Actor& actor) noexcept { return actor.IsHidden(); }));
    }

    // 먼 모습이 장면에 있지만 그리지 않는 상태인가다.
    bool IsFarStandby() noexcept {
        bool standby = false;
        (void)streamed->world->With<Actor>(Far(), [&](Actor& actor) noexcept {
            for (const ObjectHandle component : actor.Components()) {
                (void)streamed->world->With<PrimitiveComponent>(
                    component, [&](PrimitiveComponent& value) noexcept {
                        standby = standby || value.IsRenderStandby();
                    });
            }
        });
        return standby;
    }

    // 그리지 않게 한 Component의 수다.
    uint32 StandbyCount() noexcept {
        uint32 count = 0;
        World& world = *streamed->world;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
                for (const ObjectHandle component : value.Components()) {
                    (void)world.With<PrimitiveComponent>(
                        component, [&](PrimitiveComponent& primitive) noexcept {
                            count += primitive.IsRenderStandby() ? 1u : 0u;
                        });
                }
            });
        });
        return count;
    }

    bool CastsFarShadow() noexcept {
        bool casts = false;
        (void)streamed->world->With<Actor>(Far(), [&](Actor& actor) noexcept {
            for (const ObjectHandle component : actor.Components()) {
                (void)streamed->world->With<PrimitiveComponent>(
                    component, [&](PrimitiveComponent& value) noexcept {
                        casts = casts || value.CastsShadow();
                    });
            }
        });
        return casts;
    }

    bool IsUp(uint32 cell) const noexcept {
        return streamed->StateOf(cell) == StreamingCellState::Activated;
    }

    HlodSceneOptions options;
    SystemAllocator allocator;
    render::testing::RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    FakeResources resources;
    FrameArena arena{allocator};
    WorldSubsystemType subsystems[MaxSubsystems + 2];
    UniquePtr<RenderSceneConnection> connection;
    UniquePtr<StreamingScene> streamed;
    HlodSubsystem* hlod = nullptr;
    RenderSceneSubsystem* render = nullptr;
    Array<ObjectHandle> deliveredMeshes{allocator};
    Array<render::RenderInstanceId> drawnRows{allocator};
    uint32 emptyFrames = 0;
    bool hasDrawn = false;
    uint64 clock = Second;
    bool laneStarted = false;
    bool ready = false;
};

} // namespace

// 셀이 올라와도 그릴 수 있을 때까지 먼 모습이 보인다. 내려갈 때는 먼 모습이 준비될 때까지 셀이
// 남고, 그동안 먼 모습은 그려지지 않는다.
TEST(HlodSubsystem_SwapsWithoutAGap) {
    HlodScene scene;
    REQUIRE(scene.ready);
    scene.Delay(NearMesh);
    REQUIRE(scene.Frames(4));
    CHECK((scene.IsUp(NearCell) && scene.IsUp(FarCell)));
    CHECK((!scene.IsFarHidden() && !scene.IsFarStandby()));
    CHECK(scene.hlod->Stats().shownActors == 1);

    scene.Delay({});
    REQUIRE(scene.Frames(4));
    CHECK(scene.IsFarHidden());
    CHECK((scene.hlod->Stats().hiddenActors == 1 && scene.hlod->Stats().shownActors == 0));

    scene.Delay(FarMesh);
    scene.streamed->MoveTo(FarCell);
    REQUIRE(scene.Frames(4));
    CHECK((scene.IsUp(NearCell) && scene.streamed->streaming->IsCellHeld(NearCell)));
    CHECK((!scene.IsFarHidden() && scene.IsFarStandby()));
    HlodStats stats = scene.hlod->Stats();
    CHECK((stats.preparingActors == 1 && stats.heldCells == 1));

    scene.Delay({});
    REQUIRE(scene.Frames(4));
    CHECK(!scene.IsUp(NearCell));
    CHECK((!scene.IsFarHidden() && !scene.IsFarStandby()));
    stats = scene.hlod->Stats();
    CHECK((stats.shownActors == 1 && stats.heldCells == 0));
    CHECK((stats.arrivalTimeouts == 0 && stats.holdTimeouts == 0 && stats.unknownActors == 0));

    // 다시 올라와도 같다. 그동안 아무것도 그리지 않은 프레임이 없고, 끝나면 하나만 남는다.
    scene.streamed->MoveTo(NearCell);
    REQUIRE(scene.Frames(6));
    CHECK((scene.IsUp(NearCell) && scene.IsFarHidden()));
    CHECK((scene.hasDrawn && scene.emptyFrames == 0 && scene.drawnRows.Size() == 1));
}

// 끝내 준비되지 않으면 상한까지만 기다린다.
TEST(HlodSubsystem_StopsWaitingAtTheLimit) {
    HlodScene scene;
    REQUIRE(scene.ready);
    scene.Delay(NearMesh);
    REQUIRE(scene.Frames(2));
    scene.clock += Second;
    REQUIRE(scene.Frames(1));
    CHECK(!scene.IsFarHidden());
    scene.clock += Second;
    REQUIRE(scene.Frames(1));
    CHECK((scene.IsFarHidden() && scene.hlod->Stats().arrivalTimeouts == 1));

    scene.Delay(FarMesh);
    scene.streamed->MoveTo(FarCell);
    REQUIRE(scene.Frames(2));
    CHECK(scene.IsUp(NearCell));
    scene.clock += 2 * Second;
    REQUIRE(scene.Frames(2));
    CHECK((!scene.IsUp(NearCell) && !scene.IsFarHidden()));
    CHECK(scene.hlod->Stats().holdTimeouts == 1);
}

// 로딩이 끝났는지는 보이기로 한 먼 모습까지 본다. 읽지 못하는 것을 상한 넘게 기다리지 않는다.
TEST(HlodSubsystem_LoadingWaitsForTheStandIns) {
    HlodScene scene;
    REQUIRE(scene.ready);
    scene.streamed->MoveTo(FarCell);
    scene.Delay(FarMesh);
    REQUIRE(scene.Frames(3));
    World& world = *scene.streamed->world;
    CHECK((scene.IsUp(FarCell) && !scene.IsFarHidden()));
    CHECK(!world.IsLoadSettled());
    scene.Delay({});
    REQUIRE(scene.Frames(2));
    CHECK(world.IsLoadSettled());

    scene.Delay(FarMesh);
    REQUIRE(scene.Frames(2));
    CHECK(!world.IsLoadSettled());
    scene.clock += 2 * Second;
    CHECK(world.IsLoadSettled());
}

// 끄면 먼 셀이 내려가고, 켜면 다시 온다. 그림자를 끄고 켜면 본디 드리우던 것이 돌아온다.
TEST(HlodSubsystem_FollowsTheConsole) {
    HlodConsole console;
    HlodSceneOptions options;
    options.settings = &console.settings.Context();
    HlodScene scene(options);
    REQUIRE((console.ready && scene.ready));
    const auto set = [&](StringView name, StringView value) noexcept {
        return console.Set(name, value) && scene.Frames(4);
    };
    scene.streamed->MoveTo(FarCell);
    REQUIRE(scene.Frames(4));
    CHECK((scene.IsUp(FarCell) && !scene.IsFarHidden() && scene.CastsFarShadow()));
    REQUIRE(set("hlod.shadows", "false"));
    CHECK(!scene.CastsFarShadow());

    // 끈 동안 다시 올라온 셀도 드리우지 않고, 켜면 돌아온다.
    REQUIRE(set("hlod.enabled", "false"));
    CHECK(!scene.IsUp(FarCell));
    REQUIRE(set("hlod.enabled", "true"));
    CHECK((scene.IsUp(FarCell) && !scene.IsFarHidden() && !scene.CastsFarShadow()));
    REQUIRE(set("hlod.shadows", "true"));
    CHECK(scene.CastsFarShadow());
}

// 기다리는 상한과 기다릴지를 콘솔이 정한다.
TEST(HlodSubsystem_WaitsAsTheConsoleSays) {
    for (const bool waits : {false, true}) {
        HlodConsole console;
        HlodSceneOptions options;
        options.settings = &console.settings.Context();
        HlodScene scene(options);
        REQUIRE((console.ready && scene.ready));
        REQUIRE(console.Set("hlod.transition.enabled", waits ? "true" : "false"));
        REQUIRE(console.Set("hlod.transition.max_wait_ms", "500"));
        scene.Delay(NearMesh);
        REQUIRE(scene.Frames(4));
        CHECK(scene.IsFarHidden() == !waits);
        scene.clock += Second / 4;
        REQUIRE(scene.Frames(1));
        CHECK(scene.IsFarHidden() == !waits);
        scene.clock += Second / 4;
        REQUIRE(scene.Frames(1));
        CHECK(scene.IsFarHidden());
        CHECK(scene.hlod->Stats().arrivalTimeouts == (waits ? 1u : 0u));
    }
}

// 맵을 닫으면 앞 맵의 대신을 잊고, 다시 연 맵에서 처음부터 바꾼다.
TEST(HlodSubsystem_StartsOverWithTheNextMap) {
    HlodScene scene;
    REQUIRE((scene.ready && scene.Frames(4)));
    CHECK(scene.hlod->Stats().hiddenActors == 1);
    REQUIRE(scene.streamed->world->DestroyLevel(scene.streamed->world->MainLevel()));
    REQUIRE(scene.Frames(2));
    const HlodStats closed = scene.hlod->Stats();
    CHECK((closed.hiddenActors == 0 && closed.shownActors == 0 && closed.heldCells == 0));

    REQUIRE(scene.streamed->OpenMap());
    scene.Delay(NearMesh);
    REQUIRE(scene.Frames(4));
    CHECK((scene.IsUp(NearCell) && scene.IsUp(FarCell) && !scene.IsFarHidden()));
    scene.Delay({});
    REQUIRE(scene.Frames(4));
    CHECK((scene.IsFarHidden() && scene.hlod->Stats().unknownActors == 0));
}

// 디버그 보기다: 대신만 보면 올라온 셀의 물체를 그리지 않고, 셀만 보면 대신을 숨긴다. 끄면
// 본디대로다.
TEST(HlodSubsystem_DebugModesIsolateEachSide) {
    HlodConsole console;
    HlodSceneOptions options;
    options.settings = &console.settings.Context();
    HlodScene scene(options);
    REQUIRE((console.ready && scene.ready));
    const auto debug = [&](StringView value) noexcept {
        return console.Set("hlod.debug", value) && scene.Frames(4);
    };
    REQUIRE(scene.Frames(4));
    CHECK((scene.IsFarHidden() && scene.StandbyCount() == 0));
    REQUIRE(debug("2"));
    CHECK((!scene.IsFarHidden() && !scene.IsFarStandby() && scene.StandbyCount() == 1));
    REQUIRE(debug("0"));
    CHECK((scene.IsFarHidden() && scene.StandbyCount() == 0));

    scene.streamed->MoveTo(FarCell);
    REQUIRE(scene.Frames(4));
    CHECK(!scene.IsFarHidden());
    REQUIRE(debug("3"));
    CHECK((scene.IsUp(FarCell) && scene.IsFarHidden()));
    REQUIRE(debug("1"));
    CHECK(!scene.IsFarHidden());
}

// 셀 표가 모르는 대신은 셀이 내려가도 보이지 않는다. 언제 숨길지 알 수 없기 때문이다.
TEST(HlodSubsystem_HidesUnknownActors) {
    HlodSceneOptions options;
    options.unknownActor = true;
    HlodScene scene(options);
    REQUIRE(scene.ready);
    scene.streamed->MoveTo(FarCell);
    REQUIRE(scene.Frames(4));
    CHECK((scene.IsUp(FarCell) && !scene.Far().IsNull() && scene.IsFarHidden()));
    CHECK(scene.hlod->Stats().unknownActors == 1);
}

// 그리지 않는 World는 먼 셀을 읽지 않고, 보통 셀은 그대로 읽는다.
TEST(HlodSubsystem_StaysOutWithoutRendering) {
    for (const bool isDedicatedServer : {false, true}) {
        HlodSceneOptions options;
        options.rendering = isDedicatedServer;
        options.isDedicatedServer = isDedicatedServer;
        HlodScene scene(options);
        REQUIRE(scene.ready);
        REQUIRE(scene.Frames(3));
        CHECK((scene.IsUp(NearCell) && !scene.IsUp(FarCell)));
        CHECK(scene.hlod->Stats().shownActors == 0);
    }
}

} // namespace rocks::hlod_subsystem_tests_file
