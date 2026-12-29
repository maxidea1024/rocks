// 가상 텍스처의 상태 행 시험이다(Docs/Design/VirtualTexture 9.1.3절): 볼륨, 물체, 지형의 문제마다
// 뜨는 때와 뜨지 않는 때, 그리는 물체를 나눠 찾기, 속성 창의 행.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/VirtualTextureStatus.h"
#include "../Private/VirtualTextureStatusRow.h"
#include "../Private/VirtualTextureStatusTexts.h"
#include "../Private/VolumePainterQuery.h"
#include "../Private/VolumePainterSearch.h"
#include "../Private/VolumePainterSearches.h"
#include "BoundsDetailsScene.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

namespace rocks::editor::virtual_texture_status_tests_file {

using namespace bounds_test;

namespace {

using Issue = VirtualTextureStatusIssue;
using Problem = VirtualTextureStatusProblem;
using material::MaterialVirtualTextureOutput;
using material::VirtualTextureOutputBit;

constexpr AssetId RockMesh{Guid{0x626f756e64737674ull, 3}};
// 아직 컴파일하는 중인 머티리얼이다.
constexpr AssetId UnknownMaterial{Guid{0x626f756e64737674ull, 0x11}};
constexpr double MeshExtent = 50.0;

// 원점 둘레의 한 변 2000 cm다.
Transform AroundOrigin() noexcept {
    return Transform(Quatd::Identity(), Vec3d::Splat(-1000.0), Vec3d::Splat(2000.0));
}

struct StatusScene : DetailsScene {
    explicit StatusScene(AssetEnv& env) noexcept
        : DetailsScene(env), issues(env.allocator), queries(MakeQueries()) {
    }

    // target의 문제를 issues에 찾는다.
    bool Check(ObjectHandle target) noexcept {
        VirtualTextureStatus status(GetWorld(), setup.Packages(), painters, queries);
        issues.Clear();
        return status.Begin() && status.Check(target, issues);
    }

    // target의 문제가 expected와 차례까지 같은지다.
    template <usize Count>
    bool Shows(ObjectHandle target, const Issue (&expected)[Count]) noexcept {
        if (!Check(target) || issues.Size() != Count) {
            return false;
        }

        for (usize index = 0; index < Count; ++index) {
            if (issues[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }

    bool ShowsNothing(ObjectHandle target) noexcept {
        return Check(target) && issues.IsEmpty();
    }

    // 한 변이 2 * MeshExtent인 메시를 읽은 것으로 놓는다. material이 null이면 엔진 기본
    // 머티리얼이다.
    ObjectHandle AddMesh(const Vec3d& location, AssetId texture, AssetId material = {},
                         bool isLoaded = true) noexcept {
        const ObjectHandle mesh =
            Add<StaticMeshComponent>(Transform(Quatd::Identity(), location, Vec3d::One()));
        auto set = GetWorld().With<StaticMeshComponent>(
            mesh, [&](StaticMeshComponent& component) noexcept -> Result<void> {
                SoftObjectRef<StaticMesh> rock(allocator);
                if (auto assigned = rock.TryAssign(RockMesh, StringView()); !assigned) {
                    return assigned;
                }

                if (auto used = component.SetStaticMesh(rock); !used) {
                    return used;
                }

                if (auto listed = List(component, {texture}); !listed || !isLoaded) {
                    return listed;
                }

                StaticMeshLoadInfo info(allocator);
                info.bounds.boxExtent = Vec3d::Splat(MeshExtent);
                info.bounds.sphereRadius = MeshExtent * 2.0;
                info.materialSlotCount = 1;
                auto pushed = info.renderSlotMaterials.TryPushBack(material);
                return pushed ? component.ApplyLoadedMeshInfo(RockMesh, info) : Move(pushed);
            });
        return set ? mesh : ObjectHandle{};
    }

    template <usize Count>
    Result<void> List(PrimitiveComponent& component, const AssetId (&textures)[Count]) noexcept {
        Array<SoftObjectRef<Object>> list(allocator);
        for (const AssetId& texture : textures) {
            SoftObjectRef<Object> held(allocator);
            if (!texture.IsNull()) {
                if (auto assigned = held.TryAssign(texture, StringView()); !assigned) {
                    return assigned;
                }
            }

            if (auto pushed = list.TryPushBack(Move(held)); !pushed) {
                return pushed;
            }
        }

        return component.SetVirtualTextures(list.View());
    }

    template <usize Count>
    bool Relist(ObjectHandle primitive, const AssetId (&textures)[Count]) noexcept {
        return GetWorld()
            .With<PrimitiveComponent>(
                primitive,
                [&](PrimitiveComponent& component) noexcept { return List(component, textures); })
            .IsOk();
    }

    bool SetMainPass(ObjectHandle primitive, VirtualTextureMainPass pass) noexcept {
        return GetWorld()
            .With<PrimitiveComponent>(primitive,
                                      [&](PrimitiveComponent& component) noexcept {
                                          return component.SetVirtualTextureMainPass(pass);
                                      })
            .IsOk();
    }

    // 볼륨이 content를 담는 에셋을 읽은 것으로 한다. 볼륨의 차례는 프레임이 정하므로 하나를
    // 돌린다.
    bool
    Load(ObjectHandle volume,
         VirtualTextureContent content = VirtualTextureContent::BaseColorNormalSpecular) noexcept {
        RuntimeVirtualTextureValues values;
        values.content = content;
        bool isLoaded = false;
        return GetWorld().UpdateEditorFrame(0.0) &&
               GetWorld().With<Volume>(volume,
                                       [&](Volume& component) noexcept {
                                           auto applied = component.ApplyLoadedTexture(
                                               component.VirtualTexture().asset, values);
                                           isLoaded = component.LoadedValues().HasValue();
                                           return applied;
                                       }) &&
               isLoaded;
    }

    bool SetTexture(ObjectHandle volume, AssetId texture) noexcept {
        return GetWorld()
            .With<Volume>(volume,
                          [&](Volume& component) noexcept -> Result<void> {
                              SoftObjectRef<RuntimeVirtualTexture> held(allocator);
                              auto assigned = held.TryAssign(texture, StringView());
                              return assigned ? component.SetVirtualTexture(held) : Move(assigned);
                          })
            .IsOk();
    }

    Array<ObjectHandle> Actors() noexcept {
        Array<ObjectHandle> actors(allocator);
        GetWorld().ForEachActor(
            [&](ObjectHandle actor) noexcept { CHECK(actors.TryPushBack(actor)); });
        return actors;
    }

    template <typename Edit>
    void Change(ObjectHandle volume, Edit&& edit) noexcept {
        CHECK(
            GetWorld().With<Volume>(volume, [&](Volume& component) noexcept { edit(component); }));
    }

    Array<Issue> issues;
    VirtualTextureStatusQueries queries;
    VolumePainterSearches painters;
};

} // namespace

// 에셋이 없거나, 한 번도 저장하지 않았거나, 배율이 0 이하이거나, 범위에 그리는 물체가 없으면
// 알린다.
TEST(VirtualTextureStatus_Volume) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle empty = scene.AddVolume(AroundOrigin(), AssetId{});
    const ObjectHandle volume = scene.AddVolume(AroundOrigin());
    REQUIRE(!empty.IsNull() && !volume.IsNull());
    CHECK(scene.Shows(empty, {Issue{Problem::VolumeHasNoTexture}}));
    CHECK(scene.Shows(volume, {Issue{Problem::NothingDrawsToVolume}}));

    // 그릴 수 없는 종류와 범위 밖의 것은 세지 않는다.
    REQUIRE(!scene.AddBox(Vec3d::Zero(), Vec3d::Splat(10.0), GroundTexture).IsNull());
    REQUIRE(!scene.AddMesh(Vec3d(5000.0, 0.0, 0.0), GroundTexture).IsNull());
    REQUIRE(!scene.AddMesh(Vec3d::Zero(), OtherTexture).IsNull());
    CHECK(scene.Shows(volume, {Issue{Problem::NothingDrawsToVolume}}));
    REQUIRE(!scene.AddMesh(Vec3d::Zero(), GroundTexture).IsNull());
    CHECK(scene.ShowsNothing(volume));

    for (const double scale : {0.0, -10.0}) {
        Transform flat = AroundOrigin();
        flat.scale.y = scale;
        REQUIRE(scene.Place(volume, flat));
        CHECK(scene.Shows(volume, {Issue{Problem::VolumeScale}}));
    }

    REQUIRE(scene.Place(volume, AroundOrigin()));
    REQUIRE(
        scene.MakeTexture(GroundTexture, GroundTexturePath, 1, VirtualTextureTileSize::Texels256));
    CHECK(scene.Shows(volume, {Issue{Problem::VolumeTextureUnsaved}}));
}

// 같은 에셋이면 늦은 볼륨을 쓴다. 쓸 수 없거나 쓰는지 모르는 볼륨은 앞의 것을 밀어내지 않는다.
TEST(VirtualTextureStatus_ReplacedVolume) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready && !scene.AddMesh(Vec3d::Zero(), GroundTexture).IsNull());
    const ObjectHandle first = scene.AddVolume(AroundOrigin());
    REQUIRE(!first.IsNull() && scene.Load(first));
    const ObjectHandle second = scene.AddVolume(AroundOrigin());
    REQUIRE(!second.IsNull());
    // 늦은 볼륨의 에셋을 읽지 못하면 렌더러는 앞의 것을 쓴다.
    CHECK(scene.ShowsNothing(first));
    CHECK(scene.ShowsNothing(second));
    REQUIRE(scene.Load(second));
    CHECK(scene.Shows(first, {Issue{Problem::VolumeReplaced}}));
    CHECK(scene.ShowsNothing(second));

    // Polyte를 그리지 못하는 장면에서는 앞의 것을 쓴다.
    scene.Change(second,
                 [](Volume& component) noexcept { component.SetEnableForPolyteOnly(true); });
    CHECK(scene.ShowsNothing(first));
    CHECK(scene.ShowsNothing(second));
    scene.Change(second,
                 [](Volume& component) noexcept { component.SetEnableForPolyteOnly(false); });

    Transform flat = AroundOrigin();
    flat.scale.z = 0.0;
    REQUIRE(scene.Place(second, flat));
    CHECK(scene.ShowsNothing(first));
    CHECK(scene.Shows(second, {Issue{Problem::VolumeScale}}));
}

// 어느 볼륨을 쓰는지 모르면 어느 것에도 그려지지 않을 때만 알린다. 에셋을 막 바꾼 볼륨은 앞 에셋의
// 값으로 따지지 않는다.
TEST(VirtualTextureStatus_UncertainVolume) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.AddMesh(Vec3d::Zero(), GroundTexture, PaintMaterial);
    const ObjectHandle first = scene.AddVolume(AroundOrigin());
    REQUIRE(!mesh.IsNull() && !first.IsNull());
    scene.paintOutputs = VirtualTextureOutputBit(MaterialVirtualTextureOutput::BaseColor);
    REQUIRE(scene.Load(first));
    CHECK(scene.ShowsNothing(mesh));

    Transform away = AroundOrigin();
    away.translation.x = 9000.0;
    const ObjectHandle later = scene.AddVolume(away);
    REQUIRE(!later.IsNull());
    CHECK(scene.ShowsNothing(mesh));
    REQUIRE(scene.Place(first, away));
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryOutsideVolume, 0}}));
    REQUIRE(scene.Place(first, AroundOrigin()) && scene.Load(later));
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryOutsideVolume, 0}}));

    // 높이를 담던 볼륨이 이 에셋을 가리키게 된다. 담는 것은 다시 읽을 때까지 모른다.
    const ObjectHandle swapped = scene.AddVolume(AroundOrigin(), OtherTexture);
    REQUIRE(!swapped.IsNull() && scene.Load(swapped, VirtualTextureContent::WorldHeight));
    REQUIRE(scene.SetTexture(swapped, GroundTexture));
    CHECK(scene.ShowsNothing(mesh));
    CHECK(scene.ShowsNothing(swapped));
    REQUIRE(scene.Load(swapped, VirtualTextureContent::WorldHeight));
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryHasNoOutput, 0}}));
}

// 지형에 맞춘 볼륨이 지형을 다 덮지 못하거나 타일 수가 줄 수 있으면 알린다. 맞추지 않은 볼륨에는
// 아니다.
TEST(VirtualTextureStatus_TerrainFit) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready && scene.AddTerrain(GroundTexture));
    const Optional<Transform> frame = scene.setup.Subsystem().TerrainToWorld(OpsTerrainGuid());
    REQUIRE(frame.HasValue());
    // 지형과 X, Y가 똑같은 상자다.
    const Vec3d size(frame->scale.x * OpsQuads, frame->scale.y * OpsQuads, 200000.0);
    const Transform exact(frame->rotation,
                          frame->TransformPoint(Vec3d::Zero()) - Vec3d(0.0, 0.0, size.z * 0.5),
                          size);
    const ObjectHandle volume = scene.AddVolume(exact);
    REQUIRE(!volume.IsNull() && scene.Align(volume, scene.setup.spawned.component));
    Transform narrow = exact;
    narrow.scale.x -= frame->scale.x;
    REQUIRE(scene.Place(volume, narrow));
    scene.Change(volume, [](Volume& component) noexcept { component.SetScalabilityEnabled(true); });
    CHECK(scene.ShowsNothing(volume));

    scene.Change(volume,
                 [](Volume& component) noexcept { component.SetSnapsBoundsToTerrain(true); });
    CHECK(scene.Shows(volume,
                      {Issue{Problem::VolumeMissesTerrain}, Issue{Problem::VolumeScalability}}));
    REQUIRE(scene.Place(volume, exact));
    CHECK(scene.Shows(volume, {Issue{Problem::VolumeScalability}}));
    scene.Change(volume,
                 [](Volume& component) noexcept { component.SetScalabilityEnabled(false); });
    CHECK(scene.ShowsNothing(volume));

    // 지형이 아닌 것에 맞추면 볼 것이 없다.
    const ObjectHandle box = scene.AddBox(Vec3d::Zero(), Vec3d::Splat(10.0));
    REQUIRE(scene.Align(volume, box) && scene.Place(volume, narrow));
    CHECK(scene.ShowsNothing(volume));
}

// Actor를 나눠 본다. 모두 본 뒤에야 없다고 하고, 레벨이나 볼륨이 바뀌면 처음부터 다시 본다.
TEST(VirtualTextureStatus_PainterSearchSteps) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle painter = scene.AddMesh(Vec3d::Zero(), OtherTexture);
    REQUIRE(!painter.IsNull());
    Array<ObjectHandle> actors = scene.Actors();

    VolumePainterSearch search;
    VolumePainterQuery query{GroundTexture, AroundOrigin(), 1};
    const auto step = [&]() noexcept {
        usize budget = 1;
        auto state = search.Step(world, query, actors.View(), budget);
        CHECK(state);
        return state ? state.Value() : VolumePainterState::Found;
    };
    const auto finds = [&](VolumePainterState last) noexcept {
        for (usize index = 0; index + 1 < actors.Size(); ++index) {
            CHECK(step() == VolumePainterState::Unknown);
        }

        CHECK(step() == last);
    };
    finds(VolumePainterState::None);
    CHECK(search.Passes() == 1);

    // 몫이 없으면 앞의 답이다.
    usize none = 0;
    auto kept = search.Step(world, query, actors.View(), none);
    REQUIRE(kept);
    CHECK(kept.Value() == VolumePainterState::None);

    // 볼륨을 옮기거나 레벨을 고치면 없다는 답을 버린다.
    query.localToWorld.translation.x -= 1.0;
    finds(VolumePainterState::None);
    REQUIRE(scene.Relist(painter, {GroundTexture}));
    ++query.levelRevision;
    finds(VolumePainterState::Found);
    // 찾은 것이 그리는 동안에는 레벨을 고쳐도 다시 찾지 않는다.
    ++query.levelRevision;
    CHECK(step() == VolumePainterState::Found);

    // 편집이 아닌 변화는 다음 바퀴가 따라간다. 그동안은 앞의 답이다.
    REQUIRE(scene.Relist(painter, {OtherTexture}));
    finds(VolumePainterState::None);
    REQUIRE(scene.Relist(painter, {GroundTexture}));
    for (usize index = 0; index + 1 < actors.Size(); ++index) {
        CHECK(step() == VolumePainterState::None);
    }

    CHECK(step() == VolumePainterState::Found);

    // 지워진 Actor가 목록에 남아 있어도 나머지를 본다. 수가 바뀌면 처음부터 찾는다.
    REQUIRE(world.DestroyActor(world.GetOwningActor(painter)));
    REQUIRE(world.Settle());
    finds(VolumePainterState::None);
    actors = scene.Actors();
    finds(VolumePainterState::None);
}

// 볼륨이 여럿이어도 한 차례에 보는 Actor의 수는 같다. 아직 답을 모르는 볼륨부터 몫을 받고, 모두
// 안 뒤에도 하나가 몫을 독차지하지 않는다.
TEST(VirtualTextureStatus_PainterSearchesShareTheBudget) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle volumes[] = {scene.AddVolume(AroundOrigin()),
                                    scene.AddVolume(AroundOrigin(), OtherTexture)};
    const ObjectHandle painter = scene.AddMesh(Vec3d::Zero(), AssetId{});
    REQUIRE(!volumes[0].IsNull() && !volumes[1].IsNull() && !painter.IsNull());
    const VolumePainterQuery queries[] = {{GroundTexture, AroundOrigin(), 1},
                                          {OtherTexture, AroundOrigin(), 1}};
    const usize count = scene.Actors().Size();
    VolumePainterState states[2] = {};
    const auto round = [&]() noexcept {
        scene.painters.BeginRound(count);
        for (usize index = 0; index < 2; ++index) {
            auto state = scene.painters.Step(world, volumes[index], queries[index]);
            CHECK(state);
            states[index] = state ? state.Value() : VolumePainterState::Found;
        }
    };
    round();
    CHECK(states[0] == VolumePainterState::None && states[1] == VolumePainterState::Unknown);
    round();
    CHECK(states[0] == VolumePainterState::None && states[1] == VolumePainterState::None);

    // 둘째 볼륨의 물체도 두 차례 안에 찾는다.
    REQUIRE(scene.Relist(painter, {OtherTexture}));
    round();
    round();
    CHECK(states[0] == VolumePainterState::None && states[1] == VolumePainterState::Found);
}

// 칸마다 볼륨이 없는지, 쓰이지 않는지, 범위 밖인지, 저장하지 않은 에셋인지를 알린다. 빈 칸과
// 되풀이된 칸은 건너뛴다.
TEST(VirtualTextureStatus_PrimitiveEntries) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.AddMesh(Vec3d::Zero(), AssetId{});
    REQUIRE(!mesh.IsNull());
    CHECK(scene.ShowsNothing(mesh));
    REQUIRE(scene.Relist(mesh, {AssetId{}, GroundTexture, GroundTexture, OtherTexture}));
    CHECK(scene.Shows(mesh,
                      {Issue{Problem::EntryHasNoVolume, 1}, Issue{Problem::EntryHasNoVolume, 3}}));

    const ObjectHandle volume = scene.AddVolume(AroundOrigin());
    const ObjectHandle other = scene.AddVolume(AroundOrigin(), OtherTexture);
    REQUIRE(!volume.IsNull() && !other.IsNull());
    CHECK(scene.ShowsNothing(mesh));

    Transform moved = AroundOrigin();
    moved.scale.x = 0.0;
    REQUIRE(scene.Place(volume, moved));
    moved = AroundOrigin();
    moved.translation.x = MeshExtent + 1.0;
    REQUIRE(scene.Place(other, moved));
    CHECK(scene.Shows(
        mesh, {Issue{Problem::EntryVolumeNotUsed, 1}, Issue{Problem::EntryOutsideVolume, 3}}));
    // 닿기만 해도 그린다.
    moved.translation.x = MeshExtent;
    REQUIRE(scene.Place(volume, AroundOrigin()) && scene.Place(other, moved));
    CHECK(scene.ShowsNothing(mesh));

    // 읽지 않은 메시는 어디에 있는지 모른다.
    moved.translation.x = 9000.0;
    REQUIRE(scene.Place(volume, moved));
    const ObjectHandle unread = scene.AddMesh(Vec3d::Zero(), GroundTexture, {}, false);
    REQUIRE(!unread.IsNull());
    CHECK(scene.ShowsNothing(unread));

    REQUIRE(
        scene.MakeTexture(GroundTexture, GroundTexturePath, 1, VirtualTextureTileSize::Texels256));
    CHECK(scene.Shows(unread, {Issue{Problem::EntryUnsaved, 0}}));
}

// 그릴 수 없는 종류는 칸을 따지지 않는다. 볼륨이 숨기지 않으므로 Never인 메시만 보이지 않는다.
// 메시가 아닌 것은 장면이 주 pass의 설정을 읽지 않는다.
TEST(VirtualTextureStatus_UndrawableKind) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle volume = scene.AddVolume(AroundOrigin());
    const ObjectHandle box = scene.AddBox(Vec3d::Zero(), Vec3d::Splat(10.0), GroundTexture);
    const ObjectHandle skinned = scene.Add<SkeletalMeshComponent>(Transform());
    const ObjectHandle plain = scene.Add<SkeletalMeshComponent>(Transform());
    REQUIRE(!volume.IsNull() && !box.IsNull() && !skinned.IsNull() && !plain.IsNull());
    REQUIRE(scene.Relist(skinned, {GroundTexture}) && scene.Load(volume));
    scene.Change(volume, [](Volume& component) noexcept { component.SetHidePrimitives(true); });
    for (const ObjectHandle target : {box, skinned}) {
        CHECK(scene.Shows(target, {Issue{Problem::UndrawableKind}}));
        REQUIRE(scene.SetMainPass(target, VirtualTextureMainPass::Never));
    }

    CHECK(scene.Shows(box, {Issue{Problem::UndrawableKind}}));
    CHECK(scene.Shows(skinned, {Issue{Problem::UndrawableKind}, Issue{Problem::NotVisible}}));
    // 목록이 비었으면 주 pass의 설정을 쓰지 않는다.
    REQUIRE(scene.SetMainPass(plain, VirtualTextureMainPass::Never));
    CHECK(scene.ShowsNothing(plain));
}

// 머티리얼이 그 종류의 값을 하나도 내지 않으면 알린다. 머티리얼이나 담는 종류를 모르면 알리지
// 않는다.
TEST(VirtualTextureStatus_MaterialOutput) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle volume = scene.AddVolume(AroundOrigin());
    const ObjectHandle mesh = scene.AddMesh(Vec3d::Zero(), GroundTexture, PaintMaterial);
    const ObjectHandle plain = scene.AddMesh(Vec3d::Zero(), GroundTexture);
    const ObjectHandle waiting = scene.AddMesh(Vec3d::Zero(), GroundTexture, UnknownMaterial);
    REQUIRE(!volume.IsNull() && !mesh.IsNull() && !plain.IsNull() && !waiting.IsNull());
    CHECK(scene.ShowsNothing(mesh));

    REQUIRE(scene.Load(volume, VirtualTextureContent::WorldHeight));
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryHasNoOutput, 0}}));
    CHECK(scene.ShowsNothing(plain));
    CHECK(scene.ShowsNothing(waiting));
    // 다른 종류의 값만 내는 것도 같다.
    scene.paintOutputs = VirtualTextureOutputBit(MaterialVirtualTextureOutput::BaseColor);
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryHasNoOutput, 0}}));
    scene.paintOutputs = VirtualTextureOutputBit(MaterialVirtualTextureOutput::WorldHeight);
    CHECK(scene.ShowsNothing(mesh));
}

// 주 pass에서 빠졌는데 페이지에도 그려지지 않으면 알린다.
TEST(VirtualTextureStatus_NotVisible) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.AddMesh(Vec3d(9000.0, 0.0, 0.0), GroundTexture);
    REQUIRE(!mesh.IsNull());
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryHasNoVolume, 0}}));
    REQUIRE(scene.SetMainPass(mesh, VirtualTextureMainPass::Never));
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryHasNoVolume, 0}, Issue{Problem::NotVisible}}));

    // 기본은 볼륨이 숨길 때만 빠진다.
    const ObjectHandle volume = scene.AddVolume(AroundOrigin());
    REQUIRE(!volume.IsNull());
    REQUIRE(scene.SetMainPass(mesh, VirtualTextureMainPass::FromVirtualTexture));
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryOutsideVolume, 0}}));
    scene.Change(volume, [](Volume& component) noexcept { component.SetHidePrimitives(true); });
    // 아직 읽지 않은 볼륨은 장면에 없어 숨기지 않는다. 가상 텍스처를 꺼도 그렇다.
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryOutsideVolume, 0}}));
    REQUIRE(scene.Load(volume));
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryOutsideVolume, 0}, Issue{Problem::NotVisible}}));
    scene.drawsVirtualTextures = false;
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryOutsideVolume, 0}}));
    scene.drawsVirtualTextures = true;
    REQUIRE(scene.SetMainPass(mesh, VirtualTextureMainPass::Always));
    CHECK(scene.Shows(mesh, {Issue{Problem::EntryOutsideVolume, 0}}));
    REQUIRE(scene.SetMainPass(mesh, VirtualTextureMainPass::Never));
    REQUIRE(scene.Place(mesh, Transform()));
    CHECK(scene.ShowsNothing(mesh));
}

// 지형은 Actor를 골라도 component를 골라도 proxy의 목록으로 본다.
TEST(VirtualTextureStatus_Terrain) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready && scene.AddTerrain(GroundTexture));
    const ObjectHandle targets[] = {scene.setup.spawned.owner, scene.setup.spawned.component};
    for (const ObjectHandle target : targets) {
        CHECK(scene.Shows(target, {Issue{Problem::EntryHasNoVolume, 0}}));
    }

    Transform away = AroundOrigin();
    away.translation.x = 1.0e7;
    const ObjectHandle volume = scene.AddVolume(away);
    REQUIRE(!volume.IsNull());
    for (const ObjectHandle target : targets) {
        CHECK(scene.Shows(target, {Issue{Problem::EntryOutsideVolume, 0}}));
    }

    CHECK(scene.Shows(volume, {Issue{Problem::NothingDrawsToVolume}}));
    REQUIRE(scene.Place(volume,
                        Transform(Quatd::Identity(), Vec3d::Splat(-5.0e5), Vec3d::Splat(1.0e6))));
    for (const ObjectHandle target : targets) {
        CHECK(scene.ShowsNothing(target));
    }

    CHECK(scene.ShowsNothing(volume));
}

// 문제마다 한 줄이다. 칸의 문제에는 번호가 있다.
TEST(VirtualTextureStatus_Texts) {
    CHECK(!VirtualTextureStatusText({}).IsValid());
    for (usize index = 0; index < VirtualTextureStatusProblemCount; ++index) {
        const auto problem = static_cast<Problem>(index);
        const bool isEntry = problem >= Problem::EntryUnsaved && problem < Problem::NotVisible;
        const Issue issues[] = {Issue{problem, isEntry ? 5u : Issue::NoElement},
                                Issue{Problem::NotVisible}};
        const Text message = VirtualTextureStatusText(issues);
        CHECK(Says(message, "Draw In Virtual Textures [5]: ") == isEntry);
        CHECK(Says(message, ".\nThis is not drawn anywhere."));
    }
}

// 문제가 있을 때만 행이 있고, 편집이 아닌 변화는 Tick이 따라간다.
TEST(VirtualTextureStatusDetails_Row) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready && scene.OpenInspector());
    const ObjectHandle volume = scene.AddVolume(AroundOrigin());
    const ObjectHandle mesh = scene.AddMesh(Vec3d::Zero(), GroundTexture, PaintMaterial);
    REQUIRE(!volume.IsNull() && !mesh.IsNull());
    const auto notice = [&]() noexcept {
        ui::PropertyGridItem item;
        const uint64 key = scene.FindRow(VirtualTextureStatusRow::Tag);
        if (key == 0 || !scene.Rows().Describe(key, item)) {
            return SharedPtr<ui::Element>{};
        }

        auto made = scene.Rows().MakeWholeRowElement(item, scene.allocator);
        CHECK(made);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    };
    const auto refresh = [&]() noexcept {
        for (uint32 tick = 0; tick < VirtualTextureStatusDetails::TicksPerRefresh; ++tick) {
            scene.statusDetails->Tick();
        }

        scene.inspector->FlushPending();
    };

    REQUIRE(scene.Inspect({&mesh, 1}));
    CHECK(!notice());
    // 에셋을 읽는 일은 레벨의 편집이 아니다.
    REQUIRE(scene.Load(volume, VirtualTextureContent::WorldHeight));
    CHECK(!notice());
    refresh();
    SharedPtr<ui::Element> shown = notice();
    auto* const box = PartAt<ui::NoticeBox>(shown, 0);
    REQUIRE(box != nullptr);
    CHECK(box->Message().Contains("Add a Runtime Virtual Texture Output node"));

    // 문제가 바뀌면 보이는 글만 바뀐다.
    Transform moved = AroundOrigin();
    moved.translation.x = 9000.0;
    REQUIRE(scene.Place(volume, moved));
    refresh();
    CHECK(box->Message().Contains("outside the volume"));
    CHECK(!box->Message().Contains("Runtime Virtual Texture Output node"));

    REQUIRE(scene.Place(volume, AroundOrigin()));
    scene.paintOutputs = VirtualTextureOutputBit(MaterialVirtualTextureOutput::WorldHeight);
    refresh();
    CHECK(!notice());
    CHECK(!scene.statusDetails->NeedsFrames());
}

// 여럿을 고르면 되풀이된 문제는 한 번만 적는다. 등록을 풀면 남은 행이 숨는다.
TEST(VirtualTextureStatusDetails_ManyTargets) {
    AssetEnv env;
    StatusScene scene(env);
    REQUIRE(scene.ready && scene.OpenInspector());
    const ObjectHandle meshes[] = {scene.AddMesh(Vec3d::Zero(), GroundTexture),
                                   scene.AddMesh(Vec3d::Zero(), GroundTexture)};
    REQUIRE(!meshes[0].IsNull() && !meshes[1].IsNull());
    const ObjectRegistry& registry = scene.GetWorld().Objects();
    auto complete = scene.statusDetails->Collect(registry, meshes, scene.issues);
    REQUIRE(complete);
    CHECK(complete.Value());
    REQUIRE(scene.issues.Size() == 1);
    CHECK(scene.issues[0] == (Issue{Problem::EntryHasNoVolume, 0}));

    // 지워진 것은 건너뛴다.
    World& world = scene.GetWorld();
    REQUIRE(world.DestroyActor(world.GetOwningActor(meshes[0])));
    REQUIRE(world.Settle());
    scene.issues.Clear();
    REQUIRE(scene.statusDetails->Collect(registry, meshes, scene.issues));
    CHECK(scene.issues.Size() == 1);

    // 다른 등록부의 객체(prefab 원형 등)는 보지 않는다.
    scene.issues.Clear();
    REQUIRE(scene.statusDetails->Collect(scene.setup.Packages().Registry(), meshes, scene.issues));
    CHECK(scene.issues.IsEmpty());

    scene.statusDetails->Unregister();
    auto after = scene.statusDetails->Collect(registry, meshes, scene.issues);
    CHECK(!after && after.Error() == ErrorCode::NotReady);
}

} // namespace rocks::editor::virtual_texture_status_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
