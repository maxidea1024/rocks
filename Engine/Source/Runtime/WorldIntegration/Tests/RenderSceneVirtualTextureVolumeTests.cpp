#include "RenderSceneTestSupport.h"
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <AssetRuntime/Tests/SavedEntriesPreparer.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/PlatformMath.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <World/Primitives/ShapeLineList.h>
#include <WorldIntegration/Actors/VirtualTextureVolume.generated.h>
#include <WorldIntegration/Actors/VirtualTextureVolume.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

// 가상 텍스처 볼륨 컴포넌트 시험이다(Docs/Design/VirtualTexture 5.2–5.3절): 렌더러에 싣는 값, 등록
// 순서, World의 종류, 에셋 로드와 새 판.
using namespace rocks;
using namespace rocks::test::render_scene_test_support;
namespace render_scene_virtual_texture_volume_tests_file {

namespace {

constexpr AssetId VolumeTexture{Guid{0x5254565400000000ull, 1}};
constexpr AssetId OtherVolumeTexture{Guid{0x5254565400000000ull, 2}};

using Volume = VirtualTextureVolumeComponent;

struct VolumeRig {
    // 지연 Spawn한 Actor에 볼륨을 붙이고 에셋을 정한 뒤 등록한다. edit이 등록 앞의 값을 고친다.
    template <class Edit>
    ObjectHandle Spawn(World& world, AssetId asset, Edit&& edit) noexcept {
        auto actor = world.SpawnActorDeferred<SceneActor>();
        if (!actor) {
            return {};
        }

        lastActor = actor.Value();
        auto added = world.AddComponent<Volume>(lastActor);
        if (!added) {
            return {};
        }

        const bool ready = IsTrue(world.With<Volume>(added.Value(), [&](Volume& volume) noexcept {
            volume.SetMobility(ComponentMobility::Movable);
            edit(volume);
            return Assign(volume, asset);
        }));
        return ready && world.FinishSpawning(lastActor).IsOk() ? added.Value() : ObjectHandle{};
    }

    ObjectHandle Spawn(AssetId asset) noexcept {
        return Spawn(*scene.world, asset, [](Volume&) noexcept {});
    }

    bool Assign(Volume& volume, AssetId asset) noexcept {
        SoftObjectRef<RuntimeVirtualTexture> texture(scene.allocator);
        return (asset.IsNull() || texture.TryAssign(asset, StringView()).IsOk()) &&
               volume.SetVirtualTexture(texture).IsOk();
    }

    // 게임에서 만들지를 바꾼다.
    bool EnableInGame(Volume& volume, bool enabled) noexcept {
        PerPlatformBool value(scene.allocator);
        value.defaultValue = enabled;
        return volume.SetEnableInGame(value).IsOk();
    }

    // 로더가 읽은 것처럼 값을 넣는다.
    bool Load(ObjectHandle volume, AssetId asset, uint32 tileCountLog2 = 8) noexcept {
        RuntimeVirtualTextureValues values;
        values.tileCountLog2 = tileCountLog2;
        return IsTrue(scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
            return component.ApplyLoadedTexture(asset, values).IsOk();
        }));
    }

    // 한 프레임을 만들어 changes에 둔다. 렌더러의 대답은 accepted다.
    bool Frame(bool accepted = true) noexcept {
        if (!scene.Frame(frame) || frame.packets.IsEmpty()) {
            return false;
        }

        changes = &frame.packets[0].changes;
        scene.connection->Commit(accepted);
        return true;
    }

    bool HasNoVolumeChanges() const noexcept {
        return changes->virtualTextureVolumeAdds.IsEmpty() &&
               changes->virtualTextureVolumeUpdates.IsEmpty() &&
               changes->virtualTextureVolumeRemoves.IsEmpty();
    }

    SceneRig scene;
    RenderSceneFrame frame;
    const render::SceneChangeList* changes = nullptr;
    ObjectHandle lastActor;
};

} // namespace

TEST(VirtualTextureVolume_ReachesTheRenderer) {
    VolumeRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume =
        rig.Spawn(*rig.scene.world, VolumeTexture, [](Volume& component) noexcept {
            CHECK(component.SetRelativeLocation(Vec3d(100.0, 200.0, 300.0)));
            CHECK(component.SetRelativeScale(Vec3d(20000.0, 10000.0, 500.0)));
            CHECK(component.SetScalabilityGroup(2));
            CHECK(!component.SetScalabilityGroup(Volume::MaxScalabilityGroup + 1));
        });
    REQUIRE(!volume.IsNull());
    // 에셋의 값이 올 때까지 싣지 않는다.
    REQUIRE(rig.Frame());
    CHECK(rig.HasNoVolumeChanges());

    // 다른 에셋의 것은 버리고, 만들 수 없는 값은 받지 않는다.
    REQUIRE(rig.Load(volume, OtherVolumeTexture));
    CHECK(!rig.Load(volume, VolumeTexture, VirtualTextureMaxTileCountLog2 + 1));
    REQUIRE(rig.Frame());
    CHECK(rig.HasNoVolumeChanges());

    REQUIRE(rig.Load(volume, VolumeTexture, 10));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    const render::RenderVirtualTextureVolumeAdd added = rig.changes->virtualTextureVolumeAdds[0];
    CHECK(added.desc.texture.asset == VolumeTexture && added.desc.values.tileCountLog2 == 10);
    CHECK(added.desc.localToWorld.translation.y == 200.0);
    CHECK(added.desc.localToWorld.scale.x == 20000.0 && added.desc.localToWorld.scale.z == 500.0);
    CHECK(added.desc.order == 1);
    // 쓰지 않으면 번호를 정했어도 없음이다.
    CHECK(added.desc.scalabilityGroup == render::NoVirtualTextureScalabilityGroup);
    CHECK(!added.desc.hidePrimitives && !added.desc.polyteOnly);
    REQUIRE(rig.Frame());
    CHECK(rig.HasNoVolumeChanges());

    // 값과 변환은 갱신으로 간다.
    REQUIRE(rig.scene.world->With<Volume>(volume, [](Volume& component) noexcept {
        component.SetHidePrimitives(true);
        component.SetScalabilityEnabled(true);
        component.SetEnableForPolyteOnly(true);
        CHECK(component.SetRelativeScale(Vec3d(20000.0, -10000.0, 500.0)));
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.changes->virtualTextureVolumeAdds.IsEmpty());
    CHECK(rig.changes->virtualTextureVolumeRemoves.IsEmpty());
    REQUIRE(rig.changes->virtualTextureVolumeUpdates.Size() == 1);
    const render::RenderVirtualTextureVolumeUpdate update =
        rig.changes->virtualTextureVolumeUpdates[0];
    CHECK(update.id == added.id && update.desc.order == 1);
    CHECK(update.desc.hidePrimitives && update.desc.polyteOnly);
    CHECK(update.desc.scalabilityGroup == 2);
    // 음수 크기는 고치지 않고 보낸다(렌더러가 후보에서 뺀다).
    CHECK(update.desc.localToWorld.scale == Vec3d(20000.0, -10000.0, 500.0));
    // 두 축이 음수면 회전과 구별되지 않지만 그대로 보낸다.
    REQUIRE(rig.scene.world->With<Volume>(volume, [](Volume& component) noexcept {
        CHECK(component.SetRelativeScale(Vec3d(-20000.0, -10000.0, 500.0)));
    }));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeUpdates.Size() == 1);
    const Transform& turned = rig.changes->virtualTextureVolumeUpdates[0].desc.localToWorld;
    CHECK(turned.scale == Vec3d(-20000.0, -10000.0, 500.0));
    CHECK(turned.rotation == Quatd());

    // 숨겨도 렌더 상태만 다시 만든다. 볼륨은 그대로다.
    REQUIRE(rig.scene.world->With<Volume>(
        volume, [](Volume& component) noexcept { component.SetVisibility(false); }));
    REQUIRE(rig.Frame());
    CHECK(rig.changes->virtualTextureVolumeAdds.IsEmpty());
    CHECK(rig.changes->virtualTextureVolumeRemoves.IsEmpty());
    CHECK(rig.scene.scene->VirtualTextureVolumes().Count() == 1);

    REQUIRE(rig.scene.world->DestroyComponent(volume));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeRemoves.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeRemoves[0] == added.id);
    CHECK(rig.changes->virtualTextureVolumeUpdates.IsEmpty());
}

// 등록된 볼륨의 목록에는 에셋이 없거나 장면에 넣지 않은 것도 있고, 렌더 연결을 떼어도 남는다.
TEST(VirtualTextureVolume_ListsRegisteredComponents) {
    VolumeRig rig;
    REQUIRE(rig.scene.Begin());
    CHECK(rig.scene.scene->VirtualTextureVolumeComponents().IsEmpty());
    const ObjectHandle empty = rig.Spawn(AssetId{});
    const ObjectHandle waiting = rig.Spawn(VolumeTexture);
    const ObjectHandle last = rig.Spawn(OtherVolumeTexture);
    REQUIRE(!empty.IsNull() && !waiting.IsNull() && !last.IsNull());
    const auto lists = [&rig](std::initializer_list<ObjectHandle> expected) noexcept {
        const auto held = rig.scene.scene->VirtualTextureVolumeComponents();
        bool isSame = held.Size() == expected.size();
        usize index = 0;
        for (const ObjectHandle volume : expected) {
            isSame = isSame && held[index++] == volume;
        }

        return isSame;
    };
    CHECK(lists({empty, waiting, last}));

    REQUIRE(rig.scene.world->DestroyComponent(waiting));
    REQUIRE(rig.scene.world->Settle());
    CHECK(lists({empty, last}));
    CHECK(rig.scene.scene->VirtualTextureVolumes().Count() == 0);
    REQUIRE(rig.scene.scene->AttachConnection(nullptr));
    CHECK(lists({empty, last}));
}

// 게임이 부르는 다시 그리기와 미리 부르기는 장면에 들어간 볼륨에서만 렌더러로 간다.
TEST(VirtualTextureVolume_SendsRedrawsAndPreloads) {
    VolumeRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.Spawn(VolumeTexture);
    REQUIRE(!volume.IsNull());
    const Box<double> box(Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 100.0, 10.0));
    REQUIRE(rig.scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
        component.Invalidate(box);
        component.InvalidateAll();
        auto early = component.RequestPreload(box, 0);
        CHECK(!early && early.Error() == ErrorCode::NotReady);
    }));
    REQUIRE(rig.Load(volume, VolumeTexture));
    REQUIRE(rig.Frame());
    CHECK(rig.changes->virtualTextureInvalidates.IsEmpty());

    SharedPtr<render::VirtualTexturePreload> preload;
    REQUIRE(rig.scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
        component.Invalidate(box, render::VirtualTextureInvalidatePriority::High);
        component.InvalidateAll();
        auto requested = component.RequestPreload(box, 1);
        CHECK(requested);
        if (requested) {
            preload = requested.Value();
        }

        // 같은 프레임에 렌더 상태를 다시 만들어도 잃지 않는다.
        component.SetVisibility(false);
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.changes->virtualTextureInvalidates.Size() == 2);
    REQUIRE(rig.changes->virtualTexturePreloads.Size() == 1);
    CHECK(rig.changes->virtualTexturePreloads[0].level == 1);
    REQUIRE(preload);
    CHECK(preload->State() == render::VirtualTexturePreloadState::Waiting);
}

// 스크립트가 부르는 함수다. 번호로 묻고 그만두며, 모르는 번호는 끝난 것이다.
TEST(VirtualTextureVolume_ScriptCalls) {
    VolumeRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.Spawn(VolumeTexture);
    REQUIRE(!volume.IsNull());
    const Vec3d low(0.0, 0.0, 0.0);
    const Vec3d high(100.0, 100.0, 10.0);
    REQUIRE(rig.scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
        auto early = component.ScriptPreloadBounds(low, high, 0);
        CHECK(!early && early.Error() == ErrorCode::NotReady);
        CHECK(component.IsPreloadFinished(VirtualTexturePreloadHandle()));
    }));
    REQUIRE(rig.Load(volume, VolumeTexture));
    REQUIRE(rig.Frame());

    VirtualTexturePreloadHandle first;
    VirtualTexturePreloadHandle second;
    REQUIRE(rig.scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
        CHECK(component.ScriptInvalidateBounds(low, high, true));
        const double notNumber = platform::PlatformMath::QuietNaN<double>();
        for (const Vec3d& bad : {Vec3d(200.0, 0.0, 0.0), Vec3d(notNumber, 0.0, 0.0)}) {
            auto refused = component.ScriptInvalidateBounds(bad, high, false);
            CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
            auto unheld = component.ScriptPreloadBounds(bad, high, 0);
            CHECK(!unheld && unheld.Error() == ErrorCode::InvalidArgument);
        }

        auto negative = component.ScriptPreloadBounds(low, high, -1);
        CHECK(!negative && negative.Error() == ErrorCode::InvalidArgument);
        component.ScriptInvalidateAll(false);
        auto made = component.ScriptPreloadBounds(low, high, 1);
        auto other = component.ScriptPreloadBounds(low, high, 2);
        CHECK(made && other);
        if (made && other) {
            first = made.Value();
            second = other.Value();
        }

        CHECK(!first.IsNull() && !second.IsNull() && !(first == second));
        CHECK(!component.IsPreloadFinished(first) && !component.IsPreloadFinished(second));
    }));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureInvalidates.Size() == 2);
    // 전체를 다시 그리는 요청이 상자보다 먼저 실린다.
    CHECK(rig.changes->virtualTextureInvalidates[0].everything);
    CHECK(rig.changes->virtualTextureInvalidates[0].priority ==
          render::VirtualTextureInvalidatePriority::Normal);
    CHECK(!rig.changes->virtualTextureInvalidates[1].everything);
    CHECK(rig.changes->virtualTextureInvalidates[1].priority ==
          render::VirtualTextureInvalidatePriority::High);
    CHECK(rig.changes->virtualTexturePreloads.Size() == 2);

    REQUIRE(rig.scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
        component.CancelPreload(first);
        component.CancelPreload(first);
        CHECK(component.IsPreloadFinished(first) && !component.IsPreloadFinished(second));
        // 새로 부르면 끝난 것을 놓는다. 놓은 번호도 끝난 것이다.
        auto third = component.ScriptPreloadBounds(low, high, 0);
        CHECK(third);
        CHECK(component.IsPreloadFinished(first) && !component.IsPreloadFinished(second));
        CHECK(third && !component.IsPreloadFinished(third.Value()));
    }));
}

// 불러온 순서가 아니라 등록한 순서로 겨룬다. 다시 넣어도 순서를 지키고, 에셋을 바꾸거나 껐다가 켜면
// 새로 등록한 것이다.
TEST(VirtualTextureVolume_KeepsItsPlaceInTheOrder) {
    VolumeRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle first = rig.Spawn(VolumeTexture);
    const ObjectHandle second = rig.Spawn(VolumeTexture);
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(rig.Frame());
    REQUIRE(rig.Load(second, VolumeTexture));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.order == 2);
    REQUIRE(rig.Load(first, VolumeTexture));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.order == 1);

    // 렌더 연결을 떼었다가 붙여도 값과 순서가 남아 있다.
    REQUIRE(rig.scene.scene->AttachConnection(nullptr));
    REQUIRE(rig.scene.world->Tick(1.0 / 60.0));
    REQUIRE(rig.scene.scene->AttachConnection(rig.scene.connection.Get()));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 2);
    uint64 orders = 0;
    for (const render::RenderVirtualTextureVolumeAdd& add : rig.changes->virtualTextureVolumeAdds) {
        orders += add.desc.order * add.desc.order;
    }

    CHECK(orders == 1 + 4);

    // 껐다가 켠다.
    REQUIRE(IsTrue(rig.scene.world->With<Volume>(
        first, [&](Volume& component) noexcept { return rig.EnableInGame(component, false); })));
    REQUIRE(rig.Frame());
    CHECK(rig.changes->virtualTextureVolumeRemoves.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds.IsEmpty());
    REQUIRE(IsTrue(rig.scene.world->With<Volume>(
        first, [&](Volume& component) noexcept { return rig.EnableInGame(component, true); })));
    REQUIRE(rig.Frame());
    CHECK(rig.HasNoVolumeChanges());
    REQUIRE(rig.Load(first, VolumeTexture));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.order == 3);

    // 다른 에셋으로 바꾸면 옛 값을 쓰지 않는다.
    REQUIRE(IsTrue(rig.scene.world->With<Volume>(second, [&](Volume& component) noexcept {
        return rig.Assign(component, OtherVolumeTexture);
    })));
    REQUIRE(rig.Frame());
    CHECK(rig.changes->virtualTextureVolumeRemoves.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds.IsEmpty());
    REQUIRE(rig.Load(second, OtherVolumeTexture));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.order == 4);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.texture.asset == OtherVolumeTexture);
}

// 게임에서 끈 볼륨은 에디터에만 있다. 미리 보기 World에는 넣지 않는다. Inactive World에는 렌더
// 장면이 없다.
TEST(VirtualTextureVolume_FollowsTheWorldKind) {
    struct Case {
        WorldKind kind;
        bool enabledInGame;
        bool wanted;
    };
    const Case cases[] = {{WorldKind::Game, true, true},     {WorldKind::Game, false, false},
                          {WorldKind::Tryout, true, true},   {WorldKind::Tryout, false, false},
                          {WorldKind::Editor, false, true},  {WorldKind::Preview, true, false},
                          {WorldKind::Inactive, true, false}};
    for (const Case& test : cases) {
        VolumeRig rig;
        REQUIRE(rig.scene.StartConnection());
        WorldDesc desc;
        desc.name = "VirtualTextureVolumeKinds";
        desc.context = {0x52545654ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = test.kind;
        desc.subsystems =
            Span<const WorldSubsystemType>(rig.scene.subsystems, SceneRigSubsystemCount);
        auto created = UniquePtr<World>::TryMake(rig.scene.allocator, rig.scene.allocator,
                                                 rig.scene.types, desc);
        REQUIRE(created);
        World& world = *created.Value();
        REQUIRE(world.Initialize());
        auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
        REQUIRE((scene == nullptr) == (test.kind == WorldKind::Inactive));
        REQUIRE((scene == nullptr || scene->AttachConnection(rig.scene.connection.Get())));
        const ObjectHandle volume =
            rig.Spawn(world, VolumeTexture, [&](Volume& component) noexcept {
                CHECK(rig.EnableInGame(component, test.enabledInGame));
            });
        REQUIRE(!volume.IsNull());
        CHECK(world.With<Volume>(volume, [&](Volume& component) noexcept {
            CHECK(component.ApplyLoadedTexture(VolumeTexture, RuntimeVirtualTextureValues{}));
            CHECK(component.VolumeId().IsNull() == !test.wanted);
        }));
        CHECK((scene != nullptr ? scene->VirtualTextureVolumes().Count() : 0u) ==
              (test.wanted ? 1u : 0u));
        CHECK(world.Shutdown());
    }
}

// 두 장면이 같은 에셋을 쓰면 볼륨도 순서도 장면마다 따로다.
TEST(VirtualTextureVolume_ScenesShareATexture) {
    VolumeRig rig;
    REQUIRE(rig.scene.Begin() && rig.scene.AttachSecondWorld());
    const auto keep = [](Volume&) noexcept {};
    const ObjectHandle first = rig.Spawn(*rig.scene.world, VolumeTexture, keep);
    const ObjectHandle second = rig.Spawn(*rig.scene.secondWorld, VolumeTexture, keep);
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(rig.Frame());
    REQUIRE(rig.Load(first, VolumeTexture));
    REQUIRE(rig.scene.secondWorld->With<Volume>(second, [](Volume& component) noexcept {
        CHECK(component.ApplyLoadedTexture(VolumeTexture, RuntimeVirtualTextureValues{}));
    }));
    REQUIRE(rig.Frame());
    REQUIRE(rig.frame.packets.Size() == 2);
    for (const auto& packet : rig.frame.packets) {
        REQUIRE(packet.changes.virtualTextureVolumeAdds.Size() == 1);
        CHECK(packet.changes.virtualTextureVolumeAdds[0].desc.texture.asset == VolumeTexture);
        CHECK(packet.changes.virtualTextureVolumeAdds[0].desc.order == 1);
    }

    REQUIRE(rig.scene.world->DestroyComponent(first));
    REQUIRE(rig.Frame());
    CHECK(rig.scene.scene->VirtualTextureVolumes().Count() == 0);
    CHECK(rig.scene.secondScene->VirtualTextureVolumes().Count() == 1);
}

TEST(VirtualTextureVolume_ActorAndBounds) {
    VolumeRig rig;
    REQUIRE(rig.scene.Begin());
    auto actor = rig.scene.world->SpawnActor<VirtualTextureVolume>();
    REQUIRE(actor);
    ObjectHandle root;
    REQUIRE(rig.scene.world->With<VirtualTextureVolume>(
        actor.Value(), [&](VirtualTextureVolume& volume) noexcept {
            CHECK(!volume.IsSpatiallyLoaded());
            root = volume.VirtualTextureVolumeComponentHandle();
        }));
    REQUIRE(rig.scene.world->With<Volume>(root, [](Volume& component) noexcept {
        CHECK(component.Mobility() == ComponentMobility::Stationary);
        CHECK(component.IsEnabledInGame());
        // 시작한 게임에서 크기를 바꾸려면 Movable이어야 한다.
        CHECK(!component.SetRelativeScale(Vec3d(200.0, 100.0, 50.0)));
        component.SetMobility(ComponentMobility::Movable);
        // 원점이 상자의 구석이다.
        CHECK(component.SetRelativeScale(Vec3d(200.0, 100.0, 50.0)));
        const ComponentBounds bounds = component.Bounds();
        CHECK(bounds.origin == Vec3d(100.0, 50.0, 25.0));
        CHECK(bounds.boxExtent == Vec3d(100.0, 50.0, 25.0));
    }));
    // 에셋을 정하지 않은 볼륨은 아무것도 하지 않는다.
    REQUIRE(rig.Frame());
    CHECK(rig.HasNoVolumeChanges());
}

#if ROCKS_WITH_EDITOR_DATA

// 고르면 덮는 범위의 모서리 열둘을 그린다. 원점이 구석이고 회전과 배율을 따른다. 범위를 맞추는
// 필드는 기본이 비었다.
TEST(VirtualTextureVolume_EditorLinesAndDefaults) {
    constexpr double Near = 1.0e-6;
    VolumeRig rig;
    REQUIRE(rig.scene.Begin());
    const ObjectHandle volume = rig.Spawn(VolumeTexture);
    REQUIRE(!volume.IsNull());
    ShapeLineList lines(rig.scene.allocator);
    REQUIRE(rig.scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
        CHECK(component.BoundsAlignActor().IsNull() && !component.SnapsBoundsToTerrain());
        CHECK(component.ExpandBounds() == 0.0f);
        CHECK(component.HasEditorSelectionLines());
        // Yaw 90도: 로컬 +X가 world +Y로, 로컬 +Y가 world −X로 간다.
        const Quatd quarter = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::DegreesToRadians(90.0));
        CHECK(component.SetRelativeTransform(
            Transform(quarter, Vec3d(1000.0, 500.0, 30.0), Vec3d(200.0, 100.0, 50.0))));
        component.AppendEditorSelectionLines(lines);
    }));
    REQUIRE(!lines.HasFailed() && lines.Lines().Size() == 12);
    Vec3d low = lines.Lines()[0].start;
    Vec3d high = low;
    for (const ShapeLine& line : lines.Lines()) {
        low = ComponentMin(low, ComponentMin(line.start, line.end));
        high = ComponentMax(high, ComponentMax(line.start, line.end));
    }

    CHECK((low - Vec3d(900.0, 500.0, 30.0)).Length() < Near);
    CHECK((high - Vec3d(1000.0, 700.0, 80.0)).Length() < Near);
}

#endif // ROCKS_WITH_EDITOR_DATA

namespace {

// 시험 패키지 id다(FixedId 하위 값 — 매니페스트는 id 오름차순).
constexpr uint64 GoodTexture = 31;
constexpr uint64 BadTexture = 32;
constexpr uint64 LateTexture = 33;

// 쿠킹 패키지를 읽는 AssetManager와 렌더 장면이다. 읽기 순서는 시험이 정한다(Settle). 파괴 순서:
// World → AssetManager → source Registry → 장면.
struct VolumeLoadRig : VolumeRig {
    // 패키지 하나의 파일과 매니페스트 항목이다.
    struct Cooked {
        explicit Cooked(Allocator& allocator) noexcept
            : entry(allocator), file(allocator), path(allocator) {
        }

        CookedManifestEntry entry;
        Array<uint8> file;
        String path;
    };

    VolumeLoadRig() noexcept
        : names(scene.allocator), manifest(scene.allocator), good(scene.allocator),
          bad(scene.allocator), next(scene.allocator), broken(scene.allocator),
          repaired(scene.allocator), late(scene.allocator), preparer(scene.allocator),
          io(scene.allocator), worker(scene.allocator) {
    }

    ~VolumeLoadRig() {
        if (scene.world) {
            CHECK(scene.world->Shutdown());
            scene.world.Reset();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        manager.Reset();
        source.Reset();
    }

    bool Start() noexcept {
        if (!scene.registered || !names.Initialize()) {
            return false;
        }

        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(
            scene.allocator, scene.allocator, scene.types, ContextId{0x525456ull, 1}, options);
        if (!made) {
            return false;
        }

        source = Move(made.Value());
        return Cook(GoodTexture, 9, good) &&
               Cook(BadTexture, VirtualTextureMaxAdaptiveTileCountLog2 + 1, bad) &&
               Cook(GoodTexture, 11, next) &&
               Cook(GoodTexture, VirtualTextureMaxAdaptiveTileCountLog2 + 1, broken) &&
               Cook(BadTexture, 10, repaired) && Cook(LateTexture, 7, late) && StartManager() &&
               StartWorld();
    }

    bool Cook(uint64 id, uint32 tileCountLog2, Cooked& out) noexcept {
        ObjectRegistry& registry = *source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle asset = asset_test::Make<RuntimeVirtualTexture>(
            registry, GeneratedType<RuntimeVirtualTexture>::Id(), package.Value().Handle(), "");
        if (asset.IsNull() || !asset_test::WithBorrow<RuntimeVirtualTexture>(
                                  registry, asset, [&](RuntimeVirtualTexture& value) {
                                      value.tileCountLog2 = tileCountLog2;
                                      return true;
                                  })) {
            return false;
        }

        out.file = asset_test::Write(scene.allocator, registry, package.Value().Handle(),
                                     asset_test::CookedOptions());
        StringBuilder<128> path(scene.allocator);
        return !out.file.IsEmpty() &&
               asset_test::FillLoaderEntry(scene.allocator, out.entry, out.file, id) &&
               asset_test::LoaderPackagePath(path, Root, id, out.entry.packageHash) &&
               out.path.TryAssign(path.View()).IsOk();
    }

    // 디스크에 둔다. 다시 저장한 것이면 앞의 항목을 바꾼다.
    bool Store(const Cooked& cooked) noexcept {
        return io.Add(cooked.path.View(), cooked.file.View()) && preparer.Save(cooked.entry);
    }

    // 에셋을 다시 저장하고, 연결이 새 판을 요청해 읽을 때까지 돌린다.
    bool Resave(const Cooked& cooked) noexcept {
        const AssetId asset = cooked.entry.asset;
        return Store(cooked) && manager->RefreshAssets(Span<const AssetId>(&asset, 1)).IsOk() &&
               manager->Pump().IsOk() && Frame() && Settle() && Frame();
    }

    bool StartManager() noexcept {
        for (const Cooked* cooked : {&good, &bad}) {
            CookedManifestEntry entry(scene.allocator);
            if (!CopyCookedManifestEntry(cooked->entry, entry) ||
                !manifest.entries.TryPushBack(Move(entry)) || !Store(*cooked)) {
                return false;
            }
        }

        asset_test::FillManifestHeader(manifest);
        AssetManagerConfig config;
        config.loader.allocator = &scene.allocator;
        config.loader.types = &scene.types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = Root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{0x52544dull, 1};
        config.registryOptions.names = &names;
        config.preparer = &preparer;
        auto made = UniquePtr<AssetManager>::TryMake(scene.allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // 렌더 장면과 ComponentAssetLoader가 있는 World로 바꿔 시작한다.
    bool StartWorld() noexcept {
        loaderSubsystems[0] = RenderSceneSubsystem::Type();
        loaderSubsystems[1] = ComponentAssetLoader::Type();
        WorldDesc desc;
        desc.name = "VirtualTextureVolumeLoads";
        desc.context = {0x525457ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = loaderSubsystems;
        auto created =
            UniquePtr<World>::TryMake(scene.allocator, scene.allocator, scene.types, desc);
        if (!created) {
            return false;
        }

        scene.world = Move(created.Value());
        return scene.Begin() && Loader() != nullptr && Loader()->BindManager(*manager).IsOk();
    }

    ComponentAssetLoader* Loader() const noexcept {
        return scene.world->GetSubsystem<ComponentAssetLoader>();
    }

    // 로더 IO·worker를 내보내며 읽기가 끝날 때까지 Pump를 되풀이한다(횟수 상한).
    bool Settle() noexcept {
        constexpr uint32 MaxRounds = 1000;
        for (uint32 round = 0; round < MaxRounds; ++round) {
            io.Complete();
            worker.RunAll();
            AssetManagerSnapshot snapshot(scene.allocator);
            if (!manager->Pump() || !manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    static constexpr StringView Root = "cooked";
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    CookedManifest manifest;
    Cooked good;
    Cooked bad;
    // GoodTexture의 다음 판과 만들 수 없는 판이다.
    Cooked next;
    Cooked broken;
    // BadTexture를 고친 판이다.
    Cooked repaired;
    // 처음에는 디스크에 없는 에셋이다.
    Cooked late;
    asset_test::SavedEntriesPreparer preparer;
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType loaderSubsystems[2];
};

} // namespace

// 에셋을 읽은 뒤 싣고, 에셋이 다시 저장되면 순서를 지킨 채 값만 바꾼다. 볼륨이 사라지면 에셋을
// 놓는다.
TEST(VirtualTextureVolume_LoadsAndRefreshesItsTexture) {
    VolumeLoadRig rig;
    REQUIRE(rig.Start());
    const AssetId asset = asset_test::FixedId(GoodTexture);
    const ObjectHandle volume = rig.Spawn(asset);
    REQUIRE(!volume.IsNull());
    const ObjectHandle actor = rig.lastActor;
    REQUIRE(rig.Frame());
    CHECK(rig.HasNoVolumeChanges());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.values.tileCountLog2 == 9);
    CHECK(rig.Loader()->Stats().held == 1);

    // 만들 수 없는 판은 버리고 옛 값을 쓴다.
    REQUIRE(rig.Resave(rig.broken));
    CHECK(rig.HasNoVolumeChanges());
    CHECK(rig.scene.scene->VirtualTextureVolumes().Count() == 1);

    REQUIRE(rig.Resave(rig.next));
    CHECK(rig.changes->virtualTextureVolumeAdds.IsEmpty());
    REQUIRE(rig.changes->virtualTextureVolumeUpdates.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeUpdates[0].desc.values.tileCountLog2 == 11);
    CHECK(rig.changes->virtualTextureVolumeUpdates[0].desc.order == 1);

    REQUIRE(rig.scene.world->DestroyActor(actor));
    REQUIRE(rig.Frame());
    CHECK(rig.changes->virtualTextureVolumeRemoves.Size() == 1);
    CHECK(rig.Loader()->Stats().held == 0);
}

// 만들 수 없는 값의 에셋은 싣지 않는다. 다른 에셋으로 바꾸면 그것을 싣는다.
TEST(VirtualTextureVolume_SkipsAnUnusableTexture) {
    VolumeLoadRig rig;
    REQUIRE(rig.Start());
    const ObjectHandle volume = rig.Spawn(asset_test::FixedId(BadTexture));
    REQUIRE(!volume.IsNull());
    REQUIRE(rig.Frame());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame());
    CHECK(rig.HasNoVolumeChanges());
    CHECK(rig.scene.scene->VirtualTextureVolumes().Count() == 0);

    REQUIRE(IsTrue(rig.scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
        return rig.Assign(component, asset_test::FixedId(GoodTexture));
    })));
    REQUIRE(rig.Frame());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.values.tileCountLog2 == 9);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.order == 2);
}

// 읽지 못한 에셋이 고쳐져 다시 저장되면 볼륨을 건드리지 않아도 싣는다.
TEST(VirtualTextureVolume_AppearsWhenItsTextureIsRepaired) {
    VolumeLoadRig rig;
    REQUIRE(rig.Start());
    REQUIRE(!rig.Spawn(asset_test::FixedId(BadTexture)).IsNull());
    REQUIRE(rig.Frame() && rig.Settle() && rig.Frame());
    CHECK(rig.HasNoVolumeChanges());
    REQUIRE(rig.Resave(rig.repaired));
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.values.tileCountLog2 == 10);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.order == 1);
}

// 요청조차 받지 못한 에셋은 렌더 상태를 다시 만들 때 또 요청한다.
TEST(VirtualTextureVolume_AsksAgainAfterARefusedRequest) {
    VolumeLoadRig rig;
    REQUIRE(rig.Start());
    const ObjectHandle volume = rig.Spawn(asset_test::FixedId(LateTexture));
    REQUIRE(!volume.IsNull());
    REQUIRE(rig.Frame() && rig.Settle() && rig.Frame());
    CHECK(rig.HasNoVolumeChanges());
    CHECK(rig.Loader()->Stats().requests == 0);
    REQUIRE(rig.Store(rig.late));
    REQUIRE(rig.scene.world->With<Volume>(
        volume, [](Volume& component) noexcept { component.SetVisibility(false); }));
    REQUIRE(rig.Frame() && rig.Settle() && rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.values.tileCountLog2 == 7);
}

// 읽는 동안 렌더 연결이 떨어져도 값을 받아 두었다가 다시 붙을 때 싣는다.
TEST(VirtualTextureVolume_KeepsValuesThatArriveWhileDetached) {
    VolumeLoadRig rig;
    REQUIRE(rig.Start());
    REQUIRE(!rig.Spawn(asset_test::FixedId(GoodTexture)).IsNull());
    REQUIRE(rig.Frame());
    REQUIRE(rig.scene.scene->AttachConnection(nullptr));
    REQUIRE(rig.scene.world->Tick(1.0 / 60.0));
    REQUIRE(rig.Settle());
    CHECK(rig.scene.scene->VirtualTextureVolumes().Count() == 0);
    REQUIRE(rig.scene.scene->AttachConnection(rig.scene.connection.Get()));
    REQUIRE(rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.values.tileCountLog2 == 9);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.order == 1);
}

// 에셋은 그대로 두고 안의 객체 경로만 바꿔도 다시 본다. 경로가 있는 참조는 쓰지 않는다.
TEST(VirtualTextureVolume_RefusesSubObjectPaths) {
    VolumeLoadRig rig;
    REQUIRE(rig.Start());
    const AssetId asset = asset_test::FixedId(GoodTexture);
    const ObjectHandle volume = rig.Spawn(asset);
    REQUIRE(!volume.IsNull());
    REQUIRE(rig.Frame() && rig.Settle() && rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);

    REQUIRE(rig.scene.world->With<Volume>(volume, [&](Volume& component) noexcept {
        SoftObjectRef<RuntimeVirtualTexture> inner(rig.scene.allocator);
        CHECK(inner.TryAssign(asset, "Inner"));
        CHECK(component.SetVirtualTexture(inner));
    }));
    REQUIRE(rig.Frame());
    CHECK(rig.changes->virtualTextureVolumeRemoves.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds.IsEmpty());
    CHECK(rig.Loader()->Stats().held == 0);

    REQUIRE(IsTrue(rig.scene.world->With<Volume>(
        volume, [&](Volume& component) noexcept { return rig.Assign(component, asset); })));
    REQUIRE(rig.Frame() && rig.Settle() && rig.Frame());
    REQUIRE(rig.changes->virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes->virtualTextureVolumeAdds[0].desc.order == 2);
}

} // namespace render_scene_virtual_texture_volume_tests_file
