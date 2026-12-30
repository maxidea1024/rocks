#include "MeshLodTestSupport.h"
#include "RuntimeMaterialTestSupport.h"
#include "TextureStreamerTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 그리던 모습을 새 모습으로 바꾸기 전에 새 텍스처를 기다리는 규칙의 시험이다(Docs/Design/
// TextureStreaming 5.7.4절): 머티리얼 교체, 정적 메시와 스킨 메시의 LOD, 기다림의 상한, 실제
// TextureStreamer와 이은 장면.
namespace rocks::test {

namespace render_scene_texture_wait_tests_file {

using namespace rocks::test::mesh_lod_test_support;
using namespace rocks::test::texture_use_test_support;
using rocks::test::runtime_material_test_support::FirstTexture;
using rocks::test::runtime_material_test_support::ParentAsset;
using rocks::test::runtime_material_test_support::ParentMaterial;
using rocks::test::runtime_material_test_support::SecondTexture;

constexpr AssetId WaitOtherMaterial{Guid{0x5254575400000000ull, 1}};
constexpr AssetId OldTexture{Guid{0x5254575400000000ull, 2}};
constexpr AssetId NewTexture{Guid{0x5254575400000000ull, 3}};
constexpr AssetId WaitNextTexture{Guid{0x5254575400000000ull, 4}};
// 장면이 새 텍스처를 기다리는 프레임 수다(RenderSceneTextureUses.cpp의 MaxTextureWaitFrames).
constexpr uint32 WaitFrames = 120;

// 정적 메시 하나를 그리는 장면이다. MaterialAsset은 OldTexture를, WaitOtherMaterial은 NewTexture를
// 쓴다.
struct StaticWaitRig : TextureUseRig {
    bool Open() noexcept {
        density = DensityOf(10.0f);
        resources.sectionUvDensities = Span<const MeshUvDensity>(&density, 1);
        SetTextures(MaterialAsset, oldTextures);
        SetTextures(WaitOtherMaterial, newTextures);
        ObjectHandle actor;
        if (!Begin() || (component = AddMesh(actor)).IsNull() || !Step()) {
            return false;
        }

        first = Drawn();
        return !first.IsNull();
    }

    void SetTextures(AssetId material, Span<const AssetId> textures) noexcept {
        FakeResources::Entry& entry = resources.Ensure(material);
        entry.state = MaterialRenderState::Ready;
        entry.textures = textures;
    }

    // 메시를 다시 읽은 것처럼 렌더 상태를 다시 만든다.
    bool Reload(AssetId material) noexcept {
        return IsTrue(
            world->With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
                StaticMeshLoadInfo info(allocator);
                info.materialSlotCount = 1;
                info.renderLodCount = MeshLodCount;
                return info.renderSlotMaterials.TryPushBack(material).IsOk() &&
                       mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
            }));
    }

    bool ForceLod(int32 lod) noexcept {
        return IsTrue(
            world->With<StaticMeshComponent>(component, [lod](StaticMeshComponent& mesh) noexcept {
                return mesh.SetForcedLodModel(lod + 1).IsOk();
            }));
    }

    // 마지막으로 보낸 프레임이 그리는 인스턴스다.
    render::RenderInstanceId Drawn() const noexcept {
        return drawn;
    }

    // 한 프레임을 보낸다. 새 인스턴스를 넣었으면 그것을 그린다.
    bool Step() noexcept {
        RenderSceneFrame frame;
        if (!Frame(frame)) {
            return false;
        }

        const render::SceneChangeList& changes = Changes(frame);
        if (!changes.adds.IsEmpty()) {
            drawn = changes.adds[0].id;
        }

        connection->Commit(true);
        return Settle();
    }

    // 옛 모습을 그리는 채로 지나간 프레임 수다. 끝내 바뀌지 않으면 상한이다. edit은 프레임마다
    // 부른다.
    template <class Edit>
    uint32 FramesUntilSwitch(Edit&& edit) noexcept {
        const render::RenderInstanceId before = drawn;
        for (uint32 frame = 0; frame < WaitFrames * 2; ++frame) {
            edit();
            if (!Step() || !(drawn == before)) {
                return frame;
            }
        }

        return WaitFrames * 2;
    }

    MeshUvDensity density;
    AssetId oldTextures[1] = {OldTexture};
    AssetId newTextures[1] = {NewTexture};
    ObjectHandle component{};
    render::RenderInstanceId first;
    render::RenderInstanceId drawn;
};

constexpr auto NoEdit = []() noexcept {};

// 스킨 메시의 LOD 2만 slot 1의 WaitOtherMaterial(NewTexture)도 쓰는 장면이다.
struct SkinnedWaitRig : SkinnedLodRig {
    SkinnedWaitRig() noexcept : recorded(allocator) {
        density = DensityOf(10.0f);
        resources.sectionUvDensities = Span<const MeshUvDensity>(&density, 1);
        resources.textureUses = &recorded;
        resources.lodSectionSlots[2] = Span<const uint32>(slots, 2);
        resources.Ensure(MaterialAsset).textures = Span<const AssetId>(&OldTexture, 1);
        FakeResources::Entry& other = resources.Ensure(WaitOtherMaterial);
        other.state = MaterialRenderState::Ready;
        other.textures = Span<const AssetId>(&NewTexture, 1);
    }

    // 장면이 사라지면서 기록을 뺀다. 기록자보다 먼저 없앤다.
    ~SkinnedWaitRig() {
        world.Reset();
        connection.Reset();
        CHECK(recorded.LiveCount() == 0);
    }

    bool Open() noexcept {
        return ShowSkinned() && SetMaterial(1, WaitOtherMaterial) && Run(2);
    }

    bool SetMaterial(int32 slot, AssetId asset) noexcept {
        return Skinned(component, [&](SkeletalMeshComponent& mesh) noexcept {
            SoftObjectRef<MaterialBase> material(allocator);
            return material.TryAssign(asset, {}).IsOk() && mesh.SetMaterial(slot, material).IsOk();
        });
    }

    MeshUvDensity density;
    uint32 slots[2] = {0, 1};
    RecordedTextureUses recorded;
};

} // namespace render_scene_texture_wait_tests_file

using namespace render_scene_texture_wait_tests_file;

// 새 머티리얼의 텍스처가 올라올 때까지 옛 모습을 그린다. 그동안 둘 다 적혀 있어 어느 쪽도 내려가지
// 않는다. 처음 나타나는 물체와, 이미 그리던 텍스처만 쓰는 새 모습은 기다리지 않는다.
TEST(WorldIntegration_TextureWaitKeepsOldMaterial) {
    StaticWaitRig rig;
    rig.recorded.settled = false;
    REQUIRE(rig.Open());
    CHECK(rig.recorded.asks == 0);

    REQUIRE(rig.Reload(WaitOtherMaterial) && rig.Step() && rig.Step());
    CHECK(rig.Drawn() == rig.first && rig.scene->PendingPrimitives() == 1);
    REQUIRE(rig.recorded.LiveCount() == 2);
    CHECK(rig.recorded.UseOf(OldTexture, 0) != nullptr &&
          rig.recorded.UseOf(NewTexture, 1) != nullptr);

    // 기다리는 동안 머티리얼의 새 판이 텍스처를 바꾸면 그것을 기다린다.
    const AssetId edited[] = {WaitNextTexture};
    rig.SetTextures(WaitOtherMaterial, edited);
    rig.resources.listedMaterials[0] = WaitOtherMaterial;
    REQUIRE(rig.Step());
    CHECK(rig.Drawn() == rig.first && rig.recorded.UseOf(WaitNextTexture, 1) != nullptr);

    rig.recorded.settled = true;
    REQUIRE(rig.Step());
    CHECK(!(rig.Drawn() == rig.first));
    // 옛 모습의 기록은 놓을 때 사라진다.
    REQUIRE(rig.Step());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.UseOf(WaitNextTexture) != nullptr);

    rig.recorded.settled = false;
    const render::RenderInstanceId second = rig.Drawn();
    REQUIRE(rig.Reload(WaitOtherMaterial) && rig.Step());
    CHECK(!(rig.Drawn() == second));
}

// 정적 메시의 LOD가 다른 머티리얼을 쓰면 그 텍스처를 기다린 뒤 바꾼다. 되돌아오면 기다린 것을 놓고,
// 다음에는 처음부터 다시 센다.
TEST(WorldIntegration_TextureWaitBeforeStaticLod) {
    StaticWaitRig rig;
    rig.resources.twoSectionLod = 1;
    REQUIRE(rig.Open());
    REQUIRE(IsTrue(rig.world->With<StaticMeshComponent>(
        rig.component, [&rig](StaticMeshComponent& mesh) noexcept {
            StaticMeshLoadInfo info(rig.allocator);
            info.materialSlotCount = 2;
            info.renderLodCount = MeshLodCount;
            return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                   info.renderSlotMaterials.TryPushBack(WaitOtherMaterial).IsOk() &&
                   mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        })));
    REQUIRE(rig.Step());
    const render::RenderInstanceId near = rig.Drawn();
    rig.recorded.settled = false;
    REQUIRE(rig.ForceLod(1));
    for (uint32 frame = 0; frame < WaitFrames - 10; ++frame) {
        REQUIRE(rig.Step() && rig.Drawn() == near);
    }

    CHECK(rig.recorded.LiveCount() == 2);
    REQUIRE(rig.ForceLod(0) && rig.Step());
    CHECK(rig.Drawn() == near && rig.recorded.LiveCount() == 1);
    REQUIRE(rig.ForceLod(1));
    CHECK(rig.FramesUntilSwitch(NoEdit) == WaitFrames);
    REQUIRE(rig.Step());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.UseOf(NewTexture) != nullptr);
}

// 끝내 올라오지 않아도 상한 뒤에는 바꾼다. 매 프레임 다시 만드는 물체도 같다.
TEST(WorldIntegration_TextureWaitHasALimit) {
    StaticWaitRig rig;
    REQUIRE(rig.Open());
    rig.recorded.settled = false;
    REQUIRE(rig.Reload(WaitOtherMaterial));
    CHECK(rig.FramesUntilSwitch(NoEdit) == WaitFrames);
    CHECK(rig.FramesUntilSwitch([&rig]() noexcept { CHECK(rig.Reload(MaterialAsset)); }) ==
          WaitFrames);
    // 텍스처가 같은 채로 다시 만드는 물체는 매 프레임 바뀐다.
    for (uint32 frame = 0; frame < 5; ++frame) {
        CHECK(rig.FramesUntilSwitch([&rig]() noexcept { CHECK(rig.Reload(MaterialAsset)); }) == 0);
    }
}

// 기록하지 못하면 언제 올라올지 알 수 없으므로 기다리지 않는다.
TEST(WorldIntegration_TextureWaitNeedsARecord) {
    StaticWaitRig rig;
    REQUIRE(rig.Open());
    rig.recorded.settled = false;
    rig.recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(rig.Reload(WaitOtherMaterial) && rig.Step());
    CHECK(!(rig.Drawn() == rig.first));
    rig.recorded.failure = ErrorCode::None;
    REQUIRE(rig.Step());
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.UseOf(NewTexture) != nullptr);
}

// 스킨 메시는 LOD를 바꾸기 전에 새 LOD의 텍스처를 적고 기다린다. 기다리는 동안에도 옛 LOD로 계속
// 움직인다. 바꾼 뒤에는 새 LOD의 기록만 남는다.
TEST(WorldIntegration_TextureWaitBeforeSkinnedLod) {
    SkinnedWaitRig rig;
    REQUIRE(rig.Open());
    REQUIRE(rig.recorded.LiveCount() == 1);
    rig.recorded.settled = false;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(5));
    CHECK(rig.Lod(rig.component) == 0);
    REQUIRE(rig.recorded.LiveCount() == 2);
    CHECK(rig.recorded.Measures(OldTexture, 10.0f, 1) &&
          rig.recorded.UseOf(NewTexture, 1) != nullptr);

    // 기다리는 LOD의 머티리얼을 바꾸면 그 텍스처로 다시 적는다.
    const AssetId edited[] = {WaitNextTexture};
    rig.resources.Ensure(WaitOtherMaterial).textures = edited;
    rig.resources.listedMaterials[0] = WaitOtherMaterial;
    REQUIRE(rig.StaysFor(1));
    CHECK(rig.recorded.UseOf(WaitNextTexture, 1) != nullptr);

    // 돌아오면 미리 적은 것을 놓는다.
    REQUIRE(rig.MoveCamera(SkinnedDistances[0]));
    REQUIRE(rig.StaysFor(2));
    CHECK(rig.recorded.LiveCount() == 1);

    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(2));
    rig.recorded.settled = true;
    CHECK(rig.SwitchesTo(2));
    REQUIRE(Accept(rig) && rig.Run(2));
    CHECK(rig.recorded.LiveCount() == 1 && rig.recorded.UseOf(WaitNextTexture) != nullptr);

    // 이미 그리던 텍스처만 쓰는 LOD는 기다리지 않는다.
    rig.recorded.settled = false;
    REQUIRE(rig.MoveCamera(SkinnedDistances[1]));
    CHECK(rig.SwitchesTo(1));
}

// 기다리는 LOD가 바뀌면 상한을 처음부터 다시 센다.
TEST(WorldIntegration_TextureWaitRestartsForAnotherLod) {
    SkinnedWaitRig rig;
    rig.resources.lodSectionSlots[1] = Span<const uint32>(rig.slots, 2);
    REQUIRE(rig.Open());
    rig.recorded.settled = false;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    constexpr int32 AlmostAll = static_cast<int32>(WaitFrames) - 10;
    REQUIRE(rig.StaysFor(AlmostAll));
    REQUIRE(rig.MoveCamera(SkinnedDistances[1]));
    REQUIRE(rig.StaysFor(AlmostAll));
    CHECK(rig.Lod(rig.component) == 0);
    uint32 frames = 0;
    for (; frames < WaitFrames && rig.Lod(rig.component) == 0; ++frames) {
        REQUIRE(rig.Run(1));
    }

    CHECK(rig.Lod(rig.component) == 1 && frames < 20);
}

// 기다리는 LOD의 slot에 다른 머티리얼을 넣으면 그 텍스처로 다시 적는다.
TEST(WorldIntegration_TextureWaitFollowsSlotMaterial) {
    SkinnedWaitRig rig;
    REQUIRE(rig.Open());
    rig.recorded.settled = false;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(3));
    const auto records = [&rig](AssetId texture) noexcept {
        return rig.recorded.UseOf(texture, 0) != nullptr ||
               rig.recorded.UseOf(texture, 1) != nullptr ||
               rig.recorded.UseOf(texture, 2) != nullptr;
    };
    REQUIRE(records(NewTexture) && !records(WaitNextTexture));

    // LOD 0은 slot 1을 쓰지 않는다. WaitNextTexture는 기다리는 LOD 2의 것이다.
    const AssetId next[] = {WaitNextTexture};
    FakeResources::Entry& entry = rig.resources.Ensure(LightFunctionAsset);
    entry.state = MaterialRenderState::Ready;
    entry.textures = next;
    REQUIRE(rig.SetMaterial(1, LightFunctionAsset) && rig.Run(3));
    CHECK(rig.Lod(rig.component) == 0);
    CHECK(records(WaitNextTexture) && !records(NewTexture));
}

// 스킨 메시 에셋을 바꾸면 텍스처를 기다리지 않는다. 기다리는 동안 옛 메시의 자세가 멈춘다.
TEST(WorldIntegration_TextureWaitSkipsAnotherSkinnedAsset) {
    SkinnedWaitRig rig;
    REQUIRE(rig.Open());
    rig.recorded.settled = false;
    REQUIRE(rig.SetMaterial(0, WaitOtherMaterial));
    REQUIRE(rig.StaysFor(3));
    REQUIRE(rig.Skinned(rig.component, [&rig](SkeletalMeshComponent& mesh) noexcept {
        SoftObjectRef<SkinnedAsset> villain(rig.allocator);
        return villain.TryAssign(VillainAsset, {}).IsOk() && mesh.SetSkinnedAsset(villain).IsOk() &&
               mesh.ApplyLoadedSkinnedMesh(VillainAsset, rig.lods).IsOk();
    }));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Switches(frame));
    REQUIRE(Accept(rig));
}

// 스킨 메시의 LOD도 상한 뒤에는 바뀐다. 머티리얼만 바꿀 때도 옛 모습을 그리며 기다린다.
TEST(WorldIntegration_TextureWaitLimitsSkinned) {
    SkinnedWaitRig rig;
    REQUIRE(rig.Open());
    rig.recorded.settled = false;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    uint32 frames = 0;
    for (; frames < WaitFrames * 2 && rig.Lod(rig.component) == 0; ++frames) {
        REQUIRE(rig.Run(1));
    }

    CHECK(frames >= WaitFrames && frames <= WaitFrames + 2);
    REQUIRE(rig.Run(2));
    CHECK(rig.recorded.LiveCount() == 1);

    const AssetId next[] = {WaitNextTexture};
    FakeResources::Entry& entry = rig.resources.Ensure(LightFunctionAsset);
    entry.state = MaterialRenderState::Ready;
    entry.textures = next;
    REQUIRE(rig.SetMaterial(1, LightFunctionAsset));
    REQUIRE(rig.StaysFor(3));
    CHECK(rig.recorded.LiveCount() == 2);
    rig.recorded.settled = true;
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Switches(frame));
    REQUIRE(Accept(rig));
}

// 기다리는 LOD가 쓰는 런타임 머티리얼의 텍스처를 바꾸면 바꾼 것을 기다린다.
TEST(WorldIntegration_TextureWaitFollowsRuntimeMaterial) {
    SkinnedWaitRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    REQUIRE(rig.Open());
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    for (const AssetId texture : {FirstTexture, SecondTexture}) {
        FakeResources::Entry& entry = rig.resources.Ensure(texture);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        entry.textureWidth = entry.textureHeight = 64;
    }

    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(rig.Skinned(rig.component, [id](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetRuntimeMaterial(1, id).IsOk();
    }));
    REQUIRE(rig.Run(3));
    rig.recorded.settled = false;
    REQUIRE(rig.MoveCamera(SkinnedDistances[2]));
    REQUIRE(rig.StaysFor(4));
    REQUIRE(rig.recorded.LiveCount() == 2);
    CHECK(rig.recorded.UseOf(FirstTexture, 1) != nullptr);
    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(SecondTexture)));
    REQUIRE(rig.StaysFor(2));
    CHECK(rig.Lod(rig.component) == 0);
    CHECK(rig.recorded.UseOf(SecondTexture, 1) != nullptr &&
          rig.recorded.UseOf(FirstTexture, 1) == nullptr);
}

namespace render_scene_texture_wait_tests_file {

namespace streamer_test = rocks::texture_streamer_test;

// 실제 TextureStreamer가 장면의 기록과 관찰 지점으로 mip을 정하는 장면이다.
struct StreamedSceneRig {
    StreamedSceneRig() noexcept : streamed(nullptr) {
        density = DensityOf(10.0f);
        scene.resources.sectionUvDensities = Span<const MeshUvDensity>(&density, 1);
        scene.resources.textureUses = &streamed.streamer;
        scene.resources.Ensure(MaterialAsset).textures = Span<const AssetId>(&OldTexture, 1);
        FakeResources::Entry& other = scene.resources.Ensure(WaitOtherMaterial);
        other.state = MaterialRenderState::Ready;
        other.textures = Span<const AssetId>(&NewTexture, 1);
    }

    // 호스트처럼 장면을 만들고, 그 관찰 지점으로 streamer를 한 번 진행한다.
    bool Step(RenderSceneFrame& frame) noexcept {
        if (!scene.ViewFrame(frame)) {
            return false;
        }

        switched = Switches(frame);
        if (!Accept(scene)) {
            return false;
        }

        streamed.input.viewpoints = scene.connection->TextureViewpoints();
        streamed.Tick();
        return true;
    }

    bool Run(uint32 frames) noexcept {
        for (uint32 index = 0; index < frames; ++index) {
            RenderSceneFrame frame;
            if (!Step(frame)) {
                return false;
            }
        }

        return true;
    }

    uint32 IdealMips(StreamedTextureId texture) noexcept {
        auto residency = streamed.streamer.FindResidency(texture);
        CHECK(residency);
        return residency ? residency.Value().idealMips : 0;
    }

    // 카메라 하나로 가까이에서 물체를 보거나(0도) 등진다(180도).
    void LookNear(double yaw) noexcept {
        scene.Look(StaticDistances[1]);
        scene.cameraYaws[0] = yaw;
    }

    // scene이 먼저 사라지며 기록을 뺀다.
    streamer_test::StreamerRig streamed;
    MeshUvDensity density;
    LodRig scene;
    bool switched = false;
};

// StreamedSceneRig의 가까운 자리에서 보일 때와 숨었을 때 필요한 mip 수다.
constexpr uint32 NearMips = 6;
constexpr uint32 HiddenMips = 5;
// 화면에서 벗어난 뒤의 유예(30프레임)와 계산이 끝나는 데 넉넉한 프레임 수다.
constexpr uint32 HiddenFrames = 60;

} // namespace render_scene_texture_wait_tests_file

// 카메라가 다가가면 텍스처가 올라오고 멀어지면 요구가 준다. 그림 없이 변경만 보내는 프레임은 관찰
// 지점을 지우지 않는다. 머티리얼을 바꾸면 새 텍스처가 필요한 만큼 올라온 프레임에 바뀐다.
TEST(WorldIntegration_TextureStreamingFollowsTheScene) {
    StreamedSceneRig rig;
    const StreamedTextureId oldTexture = rig.streamed.Add(OldTexture, 12, 4);
    const StreamedTextureId newTexture = rig.streamed.Add(NewTexture, 12, 4);
    rig.scene.Look(StaticDistances[2]);
    REQUIRE(rig.scene.Begin() && rig.scene.AddStatic());
    REQUIRE(rig.Run(20));
    const uint32 far = rig.IdealMips(oldTexture);
    // 물체 겉까지 4900 cm, 폭 1000 화소, 계수 10이면 10 × 500 ÷ 4900 ≈ 1 texel이다.
    CHECK(far == 4 && rig.streamed.streamer.ResidentMips(oldTexture) == 4);

    rig.scene.Look(StaticDistances[1]);
    REQUIRE(rig.Run(20));
    // 겉까지 200 cm면 25 texel이고 mip 6개다.
    CHECK(rig.IdealMips(oldTexture) == 6);
    CHECK(rig.streamed.streamer.ResidentMips(oldTexture) == 6);
    CHECK(rig.streamed.streamer.ResidentMips(newTexture) == 4);

    RenderSceneFrame blind;
    REQUIRE(rig.scene.Frame(blind) && Accept(rig.scene));
    REQUIRE(rig.scene.connection->TextureViewpoints().Size() == 1);
    rig.streamed.input.viewpoints = rig.scene.connection->TextureViewpoints();
    rig.streamed.Tick(5);
    CHECK(rig.IdealMips(oldTexture) == 6);

    // 가까운 자리에서 읽기를 붙잡아 두면 바뀌지 않는다.
    StaticMeshLoadInfo info = rig.scene.MeshInfo();
    info.renderSlotMaterials[0] = WaitOtherMaterial;
    rig.streamed.mips.source.immediate = false;
    REQUIRE(rig.scene.ApplyMesh(info));
    for (uint32 frame = 0; frame < 20; ++frame) {
        REQUIRE(rig.Run(1));
        CHECK(!rig.switched);
    }

    CHECK(rig.IdealMips(newTexture) == 6 && rig.streamed.streamer.ResidentMips(newTexture) == 4);
    rig.streamed.mips.source.immediate = true;
    rig.streamed.mips.source.CompleteAll();
    uint32 frames = 0;
    for (; frames < 40 && !rig.switched; ++frames) {
        const uint32 resident = rig.streamed.streamer.ResidentMips(newTexture);
        REQUIRE(rig.Run(1));
        CHECK(!rig.switched || resident == 6);
    }

    CHECK(rig.switched);
}

// 카메라가 등지면 유예 뒤에 한 mip 낮은 것만 필요하고, 다시 보면 돌아온다. 등진 채로 머티리얼을
// 바꾸면 낮은 것까지만 기다린다.
TEST(WorldIntegration_TextureStreamingFollowsTheCameraDirection) {
    StreamedSceneRig rig;
    const StreamedTextureId oldTexture = rig.streamed.Add(OldTexture, 12, 4);
    const StreamedTextureId newTexture = rig.streamed.Add(NewTexture, 12, 4);
    rig.LookNear(0.0);
    REQUIRE(rig.scene.Begin() && rig.scene.AddStatic());
    REQUIRE(rig.Run(20));
    REQUIRE(rig.IdealMips(oldTexture) == NearMips);

    rig.LookNear(180.0);
    REQUIRE(rig.Run(20));
    CHECK(rig.IdealMips(oldTexture) == NearMips);
    REQUIRE(rig.Run(HiddenFrames));
    CHECK(rig.IdealMips(oldTexture) == HiddenMips);

    rig.LookNear(0.0);
    REQUIRE(rig.Run(20));
    CHECK(rig.IdealMips(oldTexture) == NearMips);

    rig.LookNear(180.0);
    REQUIRE(rig.Run(HiddenFrames));
    StaticMeshLoadInfo info = rig.scene.MeshInfo();
    info.renderSlotMaterials[0] = WaitOtherMaterial;
    rig.streamed.mips.source.immediate = false;
    REQUIRE(rig.scene.ApplyMesh(info));
    for (uint32 frame = 0; frame < 20; ++frame) {
        REQUIRE(rig.Run(1));
        CHECK(!rig.switched);
    }

    CHECK(rig.IdealMips(newTexture) == HiddenMips);
    rig.streamed.mips.source.immediate = true;
    rig.streamed.mips.source.CompleteAll();
    for (uint32 frame = 0; frame < 40 && !rig.switched; ++frame) {
        const uint32 resident = rig.streamed.streamer.ResidentMips(newTexture);
        REQUIRE(rig.Run(1));
        CHECK(!rig.switched || resident == HiddenMips);
    }

    CHECK(rig.switched);
}

// 화면 밖에서 새로 나타난 물체는 처음부터 낮은 mip만 올린다.
TEST(WorldIntegration_TextureStreamingStartsHiddenObjectsLow) {
    StreamedSceneRig rig;
    const StreamedTextureId texture = rig.streamed.Add(OldTexture, 12, 4);
    rig.LookNear(180.0);
    REQUIRE(rig.scene.Begin() && rig.scene.AddStatic());
    for (uint32 frame = 0; frame < HiddenFrames; ++frame) {
        REQUIRE(rig.Run(1));
        CHECK(rig.IdealMips(texture) <= HiddenMips);
    }

    CHECK(rig.streamed.streamer.ResidentMips(texture) == HiddenMips);
}

// 다시 그리지 않는 view가 보던 물체는 그대로 보이는 것이다. 다른 view만 그려도 내려가지 않는다.
TEST(WorldIntegration_TextureStreamingKeepsWhatAKeptViewSees) {
    StreamedSceneRig rig;
    const StreamedTextureId texture = rig.streamed.Add(OldTexture, 12, 4);
    rig.LookNear(0.0);
    rig.scene.cameras[1] = rig.scene.cameras[0];
    rig.scene.cameraYaws[1] = 180.0;
    rig.scene.viewCount = 2;
    REQUIRE(rig.scene.Begin() && rig.scene.AddStatic());
    REQUIRE(rig.Run(20));
    REQUIRE(rig.IdealMips(texture) == NearMips);

    rig.scene.keepsFirstView = true;
    REQUIRE(rig.Run(HiddenFrames));
    CHECK(rig.IdealMips(texture) == NearMips);

    // 첫 view도 등진 채로 다시 그리면 숨는다.
    rig.scene.keepsFirstView = false;
    rig.scene.cameraYaws[0] = 180.0;
    REQUIRE(rig.Run(HiddenFrames));
    CHECK(rig.IdealMips(texture) == HiddenMips);
}

// bounds가 화면 바로 밖이어도 머티리얼이 정점을 화면 안까지 밀 수 있으면 보이는 것이다.
TEST(WorldIntegration_TextureStreamingCountsPushedVertices) {
    for (const float reach : {0.0f, 100.0f}) {
        StreamedSceneRig rig;
        const StreamedTextureId texture = rig.streamed.Add(OldTexture, 12, 4);
        rig.scene.resources.Ensure(MaterialAsset).worldOffsetReach = reach;
        // 시야각이 90도라 옆을 보면 300 cm 앞의 물체(반지름 100 cm)는 옆 평면에서 약 71 cm 밖이다.
        // 100 cm의 여유는 그 평면 쪽으로 약 141 cm를 더한다.
        rig.LookNear(90.0);
        REQUIRE(rig.scene.Begin() && rig.scene.AddStatic());
        REQUIRE(rig.Run(HiddenFrames));
        CHECK(rig.IdealMips(texture) == (reach > 0.0f ? NearMips : HiddenMips));
    }
}

} // namespace rocks::test
