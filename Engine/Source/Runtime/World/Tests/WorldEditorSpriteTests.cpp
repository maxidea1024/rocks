#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Environment/BoxReflectionCaptureComponent.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/LocalFogVolumeComponent.generated.h>
#include <World/Environment/LocalFogVolumeComponent.h>
#include <World/Environment/PlaneReflectionCaptureComponent.generated.h>
#include <World/Environment/PlaneReflectionCaptureComponent.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/RenderVisualizerScene.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/Primitives/TriggerBox.h>
#include <World/Primitives/TriggerCapsule.generated.h>
#include <World/Primitives/TriggerCapsule.h>
#include <World/Primitives/TriggerSphere.generated.h>
#include <World/Primitives/TriggerSphere.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 뷰포트 액터 아이콘의 World 쪽 시험이다(Docs/Design/RocksStrata 45.6절): 에디터 World에서만
// 항목이 생김, 대상마다의 그림, Actor가 준 아이콘은 루트에만 있고 루트를 따라감, 컴포넌트 아이콘이
// 먼저, 빈 Actor 규칙, 등록 실패 되돌림.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace world_editor_sprite_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// 항목을 세는 가짜 시각화 장면이다.
class CountingVisualizerScene final : public RenderVisualizerScene {
public:
    static constexpr uint32 MaxEntries = 32;

    struct Entry {
        ObjectHandle component;
        RenderVisualizerKind kind = RenderVisualizerKind::Arrow;
        bool live = false;
    };

    Result<SlotHandle> AddVisualizer(ObjectHandle component,
                                     RenderVisualizerKind kind) noexcept override {
        if (count == MaxEntries || (failSprites && kind == RenderVisualizerKind::EditorSprite)) {
            return Result<SlotHandle>::Failure(ErrorCode::OutOfMemory);
        }

        boxesAdded += kind == RenderVisualizerKind::Box ? 1u : 0u;
        entries[count] = {component, kind, true};
        return Result<SlotHandle>::Success(SlotHandle{count++, 1});
    }

    void RemoveVisualizer(SlotHandle visualizer) noexcept override {
        CHECK(visualizer.index < count && entries[visualizer.index].live);
        entries[visualizer.index].live = false;
    }

    void NotifyVisualizersChanged() noexcept override {
        ++notified;
    }

    uint32 Live(RenderVisualizerKind kind) const noexcept {
        uint32 live = 0;
        for (uint32 index = 0; index < count; ++index) {
            live += entries[index].live && entries[index].kind == kind ? 1u : 0u;
        }

        return live;
    }

    bool HasSprite(ObjectHandle component) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            const Entry& entry = entries[index];
            if (entry.live && entry.kind == RenderVisualizerKind::EditorSprite &&
                entry.component == component) {
                return true;
            }
        }

        return false;
    }

    Entry entries[MaxEntries];
    uint32 count = 0;
    // 지금까지 만든 상자 항목 수다(지운 것 포함).
    uint32 boxesAdded = 0;
    uint32 notified = 0;
    bool failSprites = false;
};

// Actor를 그대로 물려받은 사용자 액터다(빈 Actor 아이콘을 물려받지 않아야 한다).
class PlainActor final : public Actor {
    ROCKS_NATIVE_TYPE(PlainActor, Actor, 0x5d2c9b7e41f8a063ull, 0x8e13f6a0c47d52b9ull)

public:
    explicit PlainActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 아이콘 없이 고른 동안의 선만 있는 컴포넌트다.
class LineOnlyComponent final : public SceneComponent {
    ROCKS_NATIVE_TYPE(LineOnlyComponent, SceneComponent, 0x31f8a6d05c9b4e72ull,
                      0xa4d07b93e6185fc2ull)

public:
    explicit LineOnlyComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    bool HasEditorSelectionLines() const noexcept override {
        return true;
    }
};

struct SpriteFixture {
    explicit SpriteFixture(WorldKind kind = WorldKind::Editor) noexcept
        : types(allocator), modules(types, allocator) {
        if (!RegisterWorldTypes(modules).IsOk()) {
            return;
        }

        auto registered = RegisterNativeClass<PlainActor>(types);
        if (!registered) {
            return;
        }

        token = registered.Value();
        tokenRegistered = true;
        WorldDesc desc;
        desc.name = "EditorSprite";
        desc.context = {0x45535052ull, static_cast<uint32>(kind) + 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created && created.Value()->Initialize() &&
            created.Value()->SetRenderVisualizerScene(&scene)) {
            world = Move(created.Value());
        }
    }

    ~SpriteFixture() {
        world.Reset();
        if (tokenRegistered) {
            CHECK(types.Unregister(token).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle Root(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    AssetId Sprite(ObjectHandle component) noexcept {
        auto sprite = world->With<SceneComponent>(component, [](SceneComponent& value) noexcept {
            return value.DisplayedEditorSprite();
        });
        return sprite ? sprite.Value() : AssetId{};
    }

    Result<void> SetRoot(ObjectHandle actor, ObjectHandle component) noexcept {
        return world->With<Actor>(actor, [component](Actor& value) noexcept {
            return value.SetRootComponent(component);
        });
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken token;
    bool tokenRegistered = false;
    // World보다 오래 산다.
    CountingVisualizerScene scene;
    UniquePtr<World> world;
};

// T 컴포넌트 하나를 액터에 더하면 자기 그림의 항목이 생기고 파괴하면 없어진다.
template <class T>
bool ComponentShows(SpriteFixture& fixture, ObjectHandle actor, AssetId expected) noexcept {
    auto component = fixture.world->AddComponent<T>(actor);
    return component && fixture.Sprite(component.Value()) == expected &&
           fixture.scene.HasSprite(component.Value()) &&
           fixture.world->DestroyComponent(component.Value()).IsOk() &&
           fixture.world->Tick(FrameSeconds).IsOk() &&
           fixture.scene.Live(RenderVisualizerKind::EditorSprite) == 0;
}

// Trigger T를 놓으면 루트에 자기 그림의 항목이 생긴다.
template <class T>
bool TriggerShows(SpriteFixture& fixture, AssetId expected) noexcept {
    auto actor = fixture.world->SpawnActor<T>();
    if (!actor) {
        return false;
    }

    const ObjectHandle root = fixture.Root(actor.Value());
    return fixture.Sprite(root) == expected && fixture.scene.HasSprite(root);
}

} // namespace

// 선만 있는 컴포넌트도 에디터 World에서 항목이 생긴다. 그림은 없다. 게임 World에는 생기지 않는다.
TEST(EditorSprite_LinesNeedNoPicture) {
    for (const WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        SpriteFixture fixture(kind);
        REQUIRE(fixture.world);
        auto token = RegisterNativeClass<LineOnlyComponent>(fixture.types);
        REQUIRE(token);
        auto actor = fixture.world->SpawnActor<PlainActor>();
        REQUIRE(actor);
        const uint32 before = fixture.scene.Live(RenderVisualizerKind::EditorSprite);
        auto component = fixture.world->AddComponent<LineOnlyComponent>(actor.Value());
        REQUIRE(component);
        const bool isEditor = kind == WorldKind::Editor;
        CHECK(fixture.scene.HasSprite(component.Value()) == isEditor);
        CHECK(fixture.Sprite(component.Value()).IsNull());
        REQUIRE(fixture.world->DestroyComponent(component.Value()));
        REQUIRE(fixture.world->Tick(FrameSeconds));
        CHECK(fixture.scene.Live(RenderVisualizerKind::EditorSprite) == before);
        REQUIRE(fixture.world->Shutdown());
        fixture.world.Reset();
        CHECK(fixture.types.Unregister(token.Value()).IsOk());
    }
}

// 아이콘 항목은 에디터 World에만 있다. 등록에 생기고 파괴에 없어진다.
TEST(EditorSprite_OnlyInEditorWorld) {
    for (WorldKind kind :
         {WorldKind::Editor, WorldKind::Game, WorldKind::Tryout, WorldKind::Preview}) {
        SpriteFixture fixture(kind);
        REQUIRE(fixture.world);
        World& world = *fixture.world;
        auto light = world.SpawnActor<PointLight>();
        REQUIRE(light);
        const uint32 expected = kind == WorldKind::Editor ? 1u : 0u;
        CHECK(fixture.scene.Live(RenderVisualizerKind::EditorSprite) == expected);
        CHECK(fixture.scene.HasSprite(fixture.Root(light.Value())) == (expected == 1u));
        REQUIRE(world.DestroyActor(light.Value()));
        REQUIRE(world.Tick(FrameSeconds));
        CHECK(fixture.scene.Live(RenderVisualizerKind::EditorSprite) == 0);
        REQUIRE(world.Shutdown());
    }
}

// 첫 판 대상마다 자기 그림이다(Player Start는 Gameplay 시험이 본다).
TEST(EditorSprite_TargetsShowTheirPicture) {
    SpriteFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<PlainActor>();
    REQUIRE(actor);
    const ObjectHandle owner = actor.Value();
    CHECK(ComponentShows<DirectionalLightComponent>(fixture, owner,
                                                    editor_sprites::DirectionalLight));
    CHECK(ComponentShows<PointLightComponent>(fixture, owner, editor_sprites::PointLight));
    CHECK(ComponentShows<SpotLightComponent>(fixture, owner, editor_sprites::SpotLight));
    CHECK(ComponentShows<RectLightComponent>(fixture, owner, editor_sprites::RectLight));
    CHECK(ComponentShows<SkyLightComponent>(fixture, owner, editor_sprites::SkyLight));
    CHECK(ComponentShows<HeightFogComponent>(fixture, owner, editor_sprites::HeightFog));
    CHECK(ComponentShows<LocalFogVolumeComponent>(fixture, owner, editor_sprites::HeightFog));
    CHECK(ComponentShows<SkyAtmosphereComponent>(fixture, owner, editor_sprites::SkyAtmosphere));
    CHECK(
        ComponentShows<VolumetricCloudComponent>(fixture, owner, editor_sprites::VolumetricCloud));
    CHECK(ComponentShows<DecalComponent>(fixture, owner, editor_sprites::DecalActor));
    CHECK(ComponentShows<SphereReflectionCaptureComponent>(
        fixture, owner, editor_sprites::SphereReflectionCapture));
    CHECK(ComponentShows<BoxReflectionCaptureComponent>(fixture, owner,
                                                        editor_sprites::BoxReflectionCapture));
    CHECK(ComponentShows<PlaneReflectionCaptureComponent>(fixture, owner,
                                                          editor_sprites::PlaneReflectionCapture));
    CHECK(TriggerShows<TriggerBox>(fixture, editor_sprites::TriggerBox));
    CHECK(TriggerShows<TriggerSphere>(fixture, editor_sprites::TriggerSphere));
    CHECK(TriggerShows<TriggerCapsule>(fixture, editor_sprites::TriggerCapsule));
    REQUIRE(world.Shutdown());
}

// Actor가 준 아이콘은 루트에만 있고 루트를 따라간다. 루트가 자기 아이콘을 가지면 그것이 먼저다.
TEST(EditorSprite_ActorPictureFollowsRoot) {
    SpriteFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    auto trigger = world.SpawnActor<TriggerBox>();
    REQUIRE(trigger);
    const ObjectHandle box = fixture.Root(trigger.Value());
    auto child = world.AddComponent<SceneComponent>(trigger.Value());
    auto light = world.AddComponent<PointLightComponent>(trigger.Value());
    REQUIRE(child && light);
    CHECK(fixture.scene.HasSprite(box) && !fixture.scene.HasSprite(child.Value()));
    CHECK(fixture.scene.HasSprite(light.Value()));

    REQUIRE(fixture.SetRoot(trigger.Value(), child.Value()));
    CHECK(!fixture.scene.HasSprite(box) && fixture.scene.HasSprite(child.Value()));
    CHECK(fixture.Sprite(child.Value()) == editor_sprites::TriggerBox);
    // 상자 선(Render 상태)은 루트와 상관없다.
    CHECK(fixture.scene.Live(RenderVisualizerKind::Box) == 1);

    REQUIRE(fixture.SetRoot(trigger.Value(), light.Value()));
    CHECK(!fixture.scene.HasSprite(child.Value()) && fixture.scene.HasSprite(light.Value()));
    CHECK(fixture.Sprite(light.Value()) == editor_sprites::PointLight);
    CHECK(fixture.scene.Live(RenderVisualizerKind::EditorSprite) == 1);
    REQUIRE(world.Shutdown());
}

// 빈 Actor(타입 Actor, 루트 SceneComponent 그대로)만 Actor 그림을 갖는다. 파생 액터와 모양 루트는
// 갖지 않는다.
TEST(EditorSprite_EmptyActor) {
    SpriteFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    auto empty = world.SpawnActor<Actor>();
    auto derived = world.SpawnActor<PlainActor>();
    REQUIRE(empty && derived);
    auto scene = world.AddComponent<SceneComponent>(empty.Value());
    auto box = world.AddComponent<BoxComponent>(empty.Value());
    auto other = world.AddComponent<SceneComponent>(derived.Value());
    REQUIRE(scene && box && other);
    REQUIRE(fixture.SetRoot(empty.Value(), scene.Value()) &&
            fixture.SetRoot(derived.Value(), other.Value()));
    CHECK(fixture.Sprite(scene.Value()) == editor_sprites::Actor);
    CHECK(fixture.scene.HasSprite(scene.Value()) && !fixture.scene.HasSprite(other.Value()));

    REQUIRE(fixture.SetRoot(empty.Value(), box.Value()));
    CHECK(fixture.scene.Live(RenderVisualizerKind::EditorSprite) == 0);
    REQUIRE(world.Shutdown());
}

// 방향 화살표 색: 라이트는 라이트 색을 따르고, 데칼은 고정 색, 점 광원과 트리거는 없다.
TEST(EditorSprite_ArrowColors) {
    SpriteFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<PlainActor>();
    REQUIRE(actor);
    auto directional = world.AddComponent<DirectionalLightComponent>(actor.Value());
    auto spot = world.AddComponent<SpotLightComponent>(actor.Value());
    auto point = world.AddComponent<PointLightComponent>(actor.Value());
    auto decal = world.AddComponent<DecalComponent>(actor.Value());
    REQUIRE(directional && spot && point && decal);
    constexpr Color Orange(255, 140, 20, 255);
    REQUIRE(world.With<DirectionalLightComponent>(
        directional.Value(),
        [&](DirectionalLightComponent& value) noexcept { return value.SetLightColor(Orange); }));
    constexpr Color Sky(40, 160, 255, 255);
    REQUIRE(world.With<SpotLightComponent>(spot.Value(), [&](SpotLightComponent& value) noexcept {
        return value.SetLightColor(Sky);
    }));
    const auto color = [&world](ObjectHandle component) noexcept {
        return world
            .With<SceneComponent>(
                component,
                [](SceneComponent& value) noexcept { return value.DisplayedEditorArrowColor(); })
            .Value();
    };
    CHECK(color(directional.Value()).HasValue() && color(directional.Value()).Value() == Orange);
    CHECK(color(spot.Value()).HasValue() && color(spot.Value()).Value() == Sky);
    CHECK(!color(point.Value()).HasValue());
    CHECK(color(decal.Value()).HasValue() &&
          color(decal.Value()).Value() == DecalComponent::EditorArrowDefaultColor);
    auto trigger = world.SpawnActor<TriggerBox>();
    REQUIRE(trigger);
    CHECK(!color(fixture.Root(trigger.Value())).HasValue());
    REQUIRE(world.Shutdown());
}

// 그림자 채널을 받지 못한 광원은 X 그림이고 라이트 색을 띠지 않는다. 화살표와 항목은 그대로고,
// 값이 바뀔 때만 알린다. 끄면 종류의 그림과 라이트 색으로 돌아온다.
TEST(EditorSprite_LightWithoutShadowChannel) {
    SpriteFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<PlainActor>();
    REQUIRE(actor);
    auto spot = world.AddComponent<SpotLightComponent>(actor.Value());
    REQUIRE(spot);
    constexpr Color Sky(40, 160, 255, 255);
    REQUIRE(world.With<SpotLightComponent>(spot.Value(), [&](SpotLightComponent& value) noexcept {
        return value.SetLightColor(Sky);
    }));
    const auto mark = [&](bool missing) noexcept {
        return world
            .With<LightComponent>(spot.Value(),
                                  [missing](LightComponent& value) noexcept {
                                      value.SetEditorShadowChannelMissing(missing);
                                      return value.IsEditorShadowChannelMissing();
                                  })
            .Value();
    };
    const auto tint = [&]() noexcept {
        return world
            .With<SceneComponent>(
                spot.Value(),
                [](SceneComponent& value) noexcept { return value.EditorSpriteTint(); })
            .Value();
    };
    const auto arrow = [&]() noexcept {
        return world
            .With<SceneComponent>(
                spot.Value(),
                [](SceneComponent& value) noexcept { return value.DisplayedEditorArrowColor(); })
            .Value();
    };
    const Color lit = Sky.ReinterpretAsLinear().ToSRGB();
    const uint32 entries = fixture.scene.count;
    const uint32 before = fixture.scene.notified;
    CHECK(!mark(false) && fixture.scene.notified == before);
    CHECK((fixture.Sprite(spot.Value()) == editor_sprites::SpotLight && tint() == lit));

    CHECK(mark(true) && fixture.scene.notified == before + 1);
    CHECK(mark(true) && fixture.scene.notified == before + 1);
    CHECK((fixture.Sprite(spot.Value()) == editor_sprites::LightNoShadowChannel &&
           tint() == Color::White()));
    CHECK(arrow().HasValue() && arrow().Value() == Sky);

    CHECK(!mark(false) && fixture.scene.notified == before + 2);
    CHECK((fixture.Sprite(spot.Value()) == editor_sprites::SpotLight && tint() == lit));
    CHECK(fixture.scene.count == entries);
    REQUIRE(world.Shutdown());
}

// 아이콘 항목을 만들지 못하면 그 컴포넌트의 등록이 실패하고 먼저 만든 상태도 남지 않는다.
TEST(EditorSprite_FailureRollsBackRegistration) {
    SpriteFixture fixture;
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<PlainActor>();
    REQUIRE(actor);
    fixture.scene.failSprites = true;
    CHECK(world.AddComponent<PointLightComponent>(actor.Value()).Error() == ErrorCode::OutOfMemory);
    fixture.scene.failSprites = false;
    CHECK(fixture.scene.Live(RenderVisualizerKind::EditorSprite) == 0);
    REQUIRE(world.AddComponent<PointLightComponent>(actor.Value()));
    CHECK(fixture.scene.Live(RenderVisualizerKind::EditorSprite) == 1);

    // 트리거 루트는 Render 상태(상자 선)를 아이콘보다 먼저 만든다. 아이콘이 실패하면 그것도 지운다.
    // 등록에 실패한 컴포넌트만 정리되고 액터는 남는다(World::AwakenActor).
    fixture.scene.failSprites = true;
    CHECK(world.SpawnActor<TriggerBox>());
    CHECK(fixture.scene.boxesAdded == 1 && fixture.scene.Live(RenderVisualizerKind::Box) == 0);
    CHECK(fixture.scene.Live(RenderVisualizerKind::EditorSprite) == 1);
    REQUIRE(world.Shutdown());
}

} // namespace world_editor_sprite_tests_file

#endif
