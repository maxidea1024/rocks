#include "RuntimeMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <MaterialSchema/MaterialParameterCopy.h>
#include <RenderData/RenderTerrainDesc.h>
#include <TestSupport/Test.h>
#include <World/Terrain/RenderTerrainScene.h>

// 장면 연결의 런타임 머티리얼 시험이다(Docs/Design/Terrain 14.4.1절 TNR1c1): 추가, 값 교체 packet,
// 거부, 늦게 붙은 연결과 다시 붙이기.
using namespace rocks;
using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::runtime_material_test_support;

namespace render_scene_runtime_material_tests_file {

constexpr AssetId FirstVolume{Guid{0x524d504100000000ull, 4}};
constexpr AssetId SecondVolume{Guid{0x524d504100000000ull, 5}};
constexpr AssetId SpecularAsset{Guid{0x524d504100000000ull, 6}};
// 고친 부모의 파라미터 자리다: Wetness와 Weights만 남겨 번호가 당겨졌다(테이블은 키 순서다).
constexpr uint32 EditedWetness = 0;
constexpr uint32 EditedWeights = 1;
constexpr uint32 EditedParameterCount = 2;

// SVT 하나와 specular profile 하나를 읽는 부모와, 그것을 쓰는 런타임 머티리얼이다. Weights에는 렌더
// 타깃을 넣는다.
struct WaitingScene {
    WaitingScene() noexcept
        : parent(rig.allocator), edited(rig.allocator), editedArtifacts(rig.allocator) {
    }

    bool Begin() noexcept {
        if (!parent.ready || !MakeEdited()) {
            return false;
        }

        parent.Install(rig.resources);
        SetVolume(FirstVolume);
        rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
        if (!SetSpecularProfile()) {
            return false;
        }

        rig.resources.Ensure(FirstVolume).svtState = SparseVolumeTextureRenderState::Ready;
        rig.resources.Ensure(SecondVolume);
        if (!rig.Begin()) {
            return false;
        }

        auto made = Store().Create(ParentAsset);
        if (!made) {
            return false;
        }

        id = made.Value();
        if (!SetWetness(0.5f) || !SetTarget(first)) {
            return false;
        }

        auto used = rig.connection->UseMaterial(id);
        if (!used || !rig.Frame(frame)) {
            return false;
        }

        slot = used.Value();
        const render::RenderMaterialAdd* add = FindAdd(frame, slot);
        if (add == nullptr || add->desc.sparseVolumeTextures.Size() != 1) {
            return false;
        }

        volume = add->desc.sparseVolumeTextures[0];
        if (add->desc.specularProfiles.Size() != 1) {
            return false;
        }

        specular = add->desc.specularProfiles[0];
        return !volume.IsNull() && !specular.IsNull() && Commit(true);
    }

    bool MakeEdited() noexcept {
        for (const uint32 source : {WetnessParameter, WeightsParameter}) {
            auto copied = material::TryCopyMaterialParameters(
                Span<const material::MaterialParameterInfo>(&parent.parameters[source], 1),
                rig.allocator);
            if (!copied || !edited.TryPushBack(Move(copied.Value()[0]))) {
                return false;
            }
        }

        if (!editedArtifacts.TryEmplaceBack(rig.allocator)) {
            return false;
        }

        material::MaterialTextureSlot texture;
        texture.source = material::MaterialTextureSource::Parameter;
        texture.kind = material::MaterialTextureKind::Texture2D;
        texture.parameter = EditedWeights;
        texture.texture = 0;
        editedDesc.parameters = edited.View();
        editedDesc.artifacts = editedArtifacts.View();
        editedDesc.referencedTextureCount = ParentTextureCount;
        editedDesc.textures =
            Span<const render::RenderTextureRef>(parent.textures, ParentTextureCount);
        editedDesc.textureExtents =
            Span<const render::RenderTextureExtent>(parent.extents, ParentTextureCount);
        return editedArtifacts[0].textures.TryPushBack(texture).IsOk() &&
               editedArtifacts[0].textureSamples.TryPushBack(PlainSample(0)).IsOk();
    }

    bool SetSpecularProfile() noexcept {
        auto made = SharedPtr<SpecularProfileRenderData>::TryMake(rig.allocator);
        if (!made) {
            return false;
        }

        FakeResources::Entry& entry = rig.resources.Ensure(ParentAsset);
        entry.specularProfiles[0] = SpecularAsset;
        entry.specularData[0] = Move(made.Value());
        entry.specularCount = 1;
        return true;
    }

    void SetVolume(AssetId asset) noexcept {
        FakeResources::Entry& entry = rig.resources.Ensure(ParentAsset);
        entry.volumes[0] = asset;
        entry.volumeCount = 1;
    }

    // 부모를 desc의 판으로 고쳐 저장했다.
    void RefreshParent(const render::RenderMaterialDesc* desc, AssetId asset) noexcept {
        rig.resources.Ensure(ParentAsset).desc = desc;
        SetVolume(asset);
        rig.resources.listedMaterials[0] = ParentAsset;
    }

    RuntimeMaterialStore& Store() noexcept {
        return rig.scene->RuntimeMaterials();
    }

    bool SetWetness(float value) noexcept {
        return Store().SetScalar(id, parent.Named("Wetness"), value).IsOk();
    }

    bool SetTarget(render::RenderHandle target) noexcept {
        return Store()
            .SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(target, LaneExtent))
            .IsOk();
    }

    // 한 프레임을 만들고 변경을 준다(실패하면 null).
    const render::SceneChangeList* Build() noexcept {
        return rig.Frame(frame) && frame.packets.Size() == 1 ? &frame.packets[0].changes : nullptr;
    }

    // packet을 끝내고 lane이 놓을 것을 놓는다.
    bool Commit(bool accepted) noexcept {
        rig.connection->Commit(accepted);
        if (!rig.Settle()) {
            return false;
        }

        rig.connection->Update();
        return true;
    }

    // 값만 바꾸는 갱신도 profile id를 함께 싣는다(렌더러는 수가 다른 갱신을 거절한다).
    bool KeepsSpecularProfile(const render::RenderMaterialUpdate& update) const noexcept {
        return update.specularProfiles.Size() == 1 && update.specularProfiles[0] == specular;
    }

    // 렌더러에 있는 첫 판의 배치로 온 갱신인가다.
    bool IsOldLayout(const render::RenderMaterialUpdate& update, double wetness,
                     render::RenderHandle target) const noexcept {
        return update.id == slot && update.parameters.Size() == ParentParameterCount &&
               update.textures.Size() == ParentTextureCount + 2 &&
               update.parameters[WetnessParameter].defaults[0] == wetness &&
               update.textures[update.parameters[WeightsParameter].texture].slot == target.slot &&
               update.sparseVolumeTextures.Size() == 1 &&
               update.sparseVolumeTextures[0] == volume && KeepsSpecularProfile(update);
    }

    SceneRig rig;
    ParentMaterial parent;
    Array<material::MaterialParameterInfo> edited;
    Array<material::MaterialArtifact> editedArtifacts;
    render::RenderMaterialDesc editedDesc;
    render::RenderHandle first{SlotHandle{70, 3}};
    render::RenderHandle second{SlotHandle{71, 3}};
    RuntimeMaterialId id;
    render::RenderMaterialId slot;
    render::RenderSparseVolumeTextureId volume;
    render::RenderSpecularProfileId specular;
    RenderSceneFrame frame;
};

// 부모의 새 판이 SVT를 기다리는 동안 바꾼 값과 렌더 타깃은 렌더러에 있는 옛 판의 배치와 id로 바로
// 간다. 옛 타깃의 주인은 그 packet 뒤 놓을 수 있다. SVT가 준비되면 새 판으로 교체한다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialSendsValuesWhileReplaceWaits) {
    WaitingScene scene;
    REQUIRE(scene.Begin());
    scene.RefreshParent(&scene.editedDesc, SecondVolume);
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty() && changes->materialUpdates.IsEmpty());
    REQUIRE(scene.Commit(true));

    REQUIRE((scene.SetWetness(1.0f) && scene.SetTarget(scene.second)));
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        CHECK(changes->materialReplaces.IsEmpty() && changes->sparseVolumeTextureRemoves.IsEmpty());
        REQUIRE(changes->materialUpdates.Size() == 1);
        CHECK(scene.IsOldLayout(changes->materialUpdates[0], 1.0, scene.second));
        REQUIRE(scene.Commit(accepted));
        CHECK(scene.rig.resources.released.materials == 0);
        CHECK(scene.rig.connection->RuntimeMaterials().UsesLaneTexture(scene.first) == !accepted);
    }

    // 그대로면 보낼 것이 없다.
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty() && changes->materialUpdates.IsEmpty());
    REQUIRE(scene.Commit(true));

    scene.rig.resources.Ensure(SecondVolume).svtState = SparseVolumeTextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialUpdates.IsEmpty());
    REQUIRE(changes->materialReplaces.Size() == 1 && changes->sparseVolumeTextureAdds.Size() == 1);
    const render::RenderMaterialDesc& replaced = changes->materialReplaces[0].desc;
    REQUIRE(replaced.parameters.Size() == EditedParameterCount);
    CHECK(replaced.parameters[EditedWetness].defaults[0] == 1.0);
    CHECK(replaced.textures[replaced.parameters[EditedWeights].texture].slot == scene.second.slot);
    REQUIRE(replaced.sparseVolumeTextures.Size() == 1);
    CHECK(replaced.sparseVolumeTextures[0] == changes->sparseVolumeTextureAdds[0].id);
    REQUIRE(scene.Commit(true));
    CHECK(scene.rig.resources.released.materials == 1);

    // 교체 뒤에는 새 배치로 값만 보낸다.
    REQUIRE(scene.SetWetness(2.0f));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].parameters.Size() == EditedParameterCount);
    CHECK(scene.KeepsSpecularProfile(changes->materialUpdates[0]));
    REQUIRE(scene.Commit(true));
    scene.rig.connection->UnuseMaterial(scene.id);
    REQUIRE(scene.Store().Release(scene.id));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(scene.Commit(true));
    CHECK(!scene.rig.connection->RuntimeMaterials().UsesLaneTexture(scene.second));
    CHECK(scene.rig.resources.Find(ParentAsset)->users == 0);
}

// 새 판이 SVT를 기다리는 동안 텍스처가 다 올라온 것은 급하지 않다. 교체가 그 번호를 싣는다. 그동안
// 값을 바꾸면 그 갱신이 싣는다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialSettlesWhileReplaceWaits) {
    WaitingScene scene;
    FakeResources::Entry& parent = scene.rig.resources.Ensure(ParentAsset);
    parent.textures = Span<const AssetId>(&FirstTexture, 1);
    parent.hasTexturedShape = true;
    // Weights에는 렌더 타깃이 들어가므로 Detail이 쓰는 칸이 부모의 텍스처를 본다.
    scene.rig.resources.Ensure(FirstTexture);
    REQUIRE(scene.Begin());
    scene.RefreshParent(&scene.editedDesc, SecondVolume);
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(scene.Commit(true));

    scene.rig.resources.SettleTexture(FirstTexture);
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty() && changes->materialUpdates.IsEmpty());
    REQUIRE(scene.Commit(true));
    REQUIRE(scene.SetWetness(1.0f));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(changes->materialUpdates[0].textureContentRevision == 1);
    REQUIRE(scene.Commit(true));

    scene.rig.resources.Ensure(SecondVolume).svtState = SparseVolumeTextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialReplaces.Size() == 1);
    CHECK(changes->materialUpdates.IsEmpty());
    CHECK(changes->materialReplaces[0].desc.textureContentRevision == 1);
    REQUIRE(scene.Commit(true));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty() && changes->materialUpdates.IsEmpty());
    REQUIRE(scene.Commit(true));
}

// 바꾼 텍스처가 나중에 올라오면 그 갱신이 오른 번호를 싣는다. 부모의 새 판을 기다리는 동안에도
// 같다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialSendsLateTextures) {
    for (const bool isReplaceWaiting : {false, true}) {
        WaitingScene scene;
        REQUIRE(scene.Begin());
        if (isReplaceWaiting) {
            scene.RefreshParent(&scene.editedDesc, SecondVolume);
            REQUIRE(scene.Build() != nullptr);
            REQUIRE(scene.Commit(true));
        }

        FakeResources::Entry& texture = scene.rig.resources.Ensure(FirstTexture);
        texture.textureState = TextureRenderState::Uploading;
        texture.dimension = graphics::TextureDimension::Texture2D;
        texture.textureWidth = 64;
        texture.textureHeight = 64;
        REQUIRE(scene.Store().SetTexture(scene.id, scene.parent.Named("Weights"),
                                         RuntimeMaterialTexture(FirstTexture)));
        const render::SceneChangeList* changes = scene.Build();
        REQUIRE(changes != nullptr);
        REQUIRE(changes->materialUpdates.Size() == 1);
        CHECK(changes->materialUpdates[0].lateTextureRevision == 0);
        REQUIRE(scene.Commit(true));

        texture.textureState = TextureRenderState::Ready;
        uint64 late = 0;
        // 거절되면 같은 번호를 다시 싣는다.
        for (const bool accepted : {false, true}) {
            changes = scene.Build();
            REQUIRE(changes != nullptr);
            CHECK(changes->materialReplaces.IsEmpty());
            REQUIRE(changes->materialUpdates.Size() == 1);
            const render::RenderMaterialUpdate& update = changes->materialUpdates[0];
            CHECK(update.textures[update.parameters[WeightsParameter].texture].slot ==
                  scene.rig.resources.TextureSlot(FirstTexture));
            CHECK(update.lateTextureRevision != 0);
            CHECK(late == 0 || update.lateTextureRevision == late);
            late = update.lateTextureRevision;
            REQUIRE(scene.Commit(accepted));
        }

        REQUIRE(scene.SetWetness(2.0f));
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        REQUIRE(changes->materialUpdates.Size() == 1);
        CHECK(changes->materialUpdates[0].lateTextureRevision == late);
        REQUIRE(scene.Commit(true));
    }
}

// 새 판을 실은 packet이 거절된 뒤 부모가 또 새 판을 기다려도, 렌더러가 받은 첫 판의 배치로 보낸다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialKeepsSentLayoutAfterRejectedReplace) {
    WaitingScene scene;
    REQUIRE(scene.Begin());
    scene.RefreshParent(&scene.editedDesc, FirstVolume);
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialReplaces.Size() == 1);
    CHECK(changes->materialReplaces[0].desc.parameters.Size() == EditedParameterCount);
    REQUIRE(scene.Commit(false));

    scene.RefreshParent(&scene.editedDesc, SecondVolume);
    REQUIRE((scene.SetWetness(2.0f) && scene.SetTarget(scene.second)));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty());
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(scene.IsOldLayout(changes->materialUpdates[0], 2.0, scene.second));
    REQUIRE(scene.Commit(true));

    scene.rig.resources.Ensure(SecondVolume).svtState = SparseVolumeTextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialReplaces.Size() == 1);
    CHECK(changes->materialReplaces[0].desc.parameters[EditedWetness].defaults[0] == 2.0);
    REQUIRE(scene.Commit(true));
    CHECK(scene.rig.resources.released.materials == 2);
}

// SVT만 새 판이 와도 기다리는 동안 값은 간다. 렌더러에 있는 옛 SVT id를 쓰고, 그 제거는 교체 뒤다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialSendsValuesWhileVolumeRefreshes) {
    WaitingScene scene;
    REQUIRE(scene.Begin());
    scene.rig.resources.listedVolumes[0] = FirstVolume;
    scene.rig.resources.Ensure(FirstVolume).svtState = SparseVolumeTextureRenderState::Loading;
    REQUIRE((scene.SetWetness(1.0f) && scene.SetTarget(scene.second)));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialReplaces.IsEmpty() && changes->sparseVolumeTextureRemoves.IsEmpty());
    REQUIRE(changes->materialUpdates.Size() == 1);
    CHECK(scene.IsOldLayout(changes->materialUpdates[0], 1.0, scene.second));
    REQUIRE(scene.Commit(true));

    scene.rig.resources.Ensure(FirstVolume).svtState = SparseVolumeTextureRenderState::Ready;
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->materialUpdates.IsEmpty());
    REQUIRE(changes->materialReplaces.Size() == 1);
    const auto volumes = changes->materialReplaces[0].desc.sparseVolumeTextures;
    REQUIRE(volumes.Size() == 1);
    CHECK(!(volumes[0] == scene.volume));
    CHECK(changes->sparseVolumeTextureRemoves.Size() == 1 &&
          changes->sparseVolumeTextureRemoves[0] == scene.volume);
    REQUIRE(scene.Commit(true));
}

} // namespace render_scene_runtime_material_tests_file

// 추가 뒤 값이 바뀌면 다시 추가하지 않고 값 교체만 싣는다. 거부되면 다음 packet에 다시 싣고, 제거가
// 끝나면 자원을 모두 돌려준다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialUpdates) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    auto twin = store.Create(ParentAsset);
    REQUIRE((made && twin));
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.5f));
    auto used = rig.connection->UseMaterial(made.Value());
    auto usedTwin = rig.connection->UseMaterial(twin.Value());
    auto usedParent = rig.connection->UseMaterial(ParentAsset);
    REQUIRE((used && usedTwin && usedParent));
    // 부모와 두 런타임 머티리얼은 서로 다른 렌더 머티리얼이다.
    CHECK(!(used.Value() == usedTwin.Value()) && !(used.Value() == usedParent.Value()));

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialAdd* add = FindAdd(frame, used.Value());
    REQUIRE((add != nullptr && FindAdd(frame, usedTwin.Value()) != nullptr));
    CHECK(add->desc.parameters[WetnessParameter].defaults[0] == 0.5);
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty() &&
          frame.packets[0].changes.materialAdds.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.75f));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        const auto updates = frame.packets[0].changes.materialUpdates;
        REQUIRE(updates.Size() == 1);
        CHECK(updates[0].id == used.Value());
        CHECK(updates[0].parameters[WetnessParameter].defaults[0] == 0.75);
        CHECK(updates[0].textures.Size() == ParentTextureCount + 2);
        CHECK(frame.packets[0].changes.materialAdds.IsEmpty());
        rig.connection->Commit(accepted);
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    rig.connection->Commit(true);

    rig.connection->UnuseMaterial(made.Value());
    rig.connection->UnuseMaterial(twin.Value());
    rig.connection->UnuseMaterial(ParentAsset);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 3);
    CHECK(rig.resources.Find(ParentAsset)->users == 3);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.resources.Find(ParentAsset)->users == 0);
    CHECK(rig.connection->RuntimeMaterials().Count() == 0);
}

// 삽입 텍스처의 사각형을 올리면 그 텍스처를 보이는 런타임 머티리얼만 값 교체로 다시 실린다. 값은
// 그대로이고 내용의 번호만 오른다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialTextureContent) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RenderTerrainScene* terrain = rig.world->GetRenderTerrainScene();
    REQUIRE(terrain != nullptr);
    constexpr uint32 side = 2;
    constexpr usize texelBytes = 4;
    uint8 pixels[side * side * texelBytes] = {};
    auto weights = terrain->AddTexture(render::TerrainTextureDesc{side, side, 1}, pixels);
    REQUIRE((weights && !weights.Value().IsNull()));

    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto reader = store.Create(ParentAsset);
    auto other = store.Create(ParentAsset);
    REQUIRE((reader && other));
    const Optional<render::RenderHandle> handle = rig.scene->FindTerrainTexture(weights.Value());
    REQUIRE(handle.HasValue());
    REQUIRE(store.SetTexture(
        reader.Value(), parent.Named("Weights"),
        RuntimeMaterialTexture(*handle, rig.scene->TerrainTextureExtent(weights.Value()))));
    auto usedReader = rig.connection->UseMaterial(reader.Value());
    auto usedOther = rig.connection->UseMaterial(other.Value());
    REQUIRE((usedReader && usedOther));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialAdd* add = FindAdd(frame, usedReader.Value());
    REQUIRE(add != nullptr);
    const uint64 content = add->desc.textureContentRevision;
    rig.connection->Commit(true);

    REQUIRE(terrain->UpdateTextureRegion(weights.Value(), 0, 0, 0, 1, 1,
                                         Span<const uint8>(pixels, texelBytes)));
    REQUIRE(rig.Frame(frame));
    const auto updates = frame.packets[0].changes.materialUpdates;
    REQUIRE(updates.Size() == 1);
    CHECK(updates[0].id == usedReader.Value());
    CHECK(updates[0].textureContentRevision == content + 1);
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    rig.connection->Commit(true);
}

// 값은 연결보다 먼저 정할 수 있고, 연결을 떼었다 다시 붙여도 남는다. 다른 World의 번호는 받지
// 않는다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialReattach) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    REQUIRE(rig.scene->AttachConnection(nullptr));
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.5f));
    auto detached = rig.connection->UseMaterial(made.Value());
    REQUIRE(!detached);
    CHECK(detached.Error() == ErrorCode::NotFound);

    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    RuntimeMaterialStore foreign(rig.allocator);
    auto other = foreign.Create(ParentAsset);
    REQUIRE(other);
    CHECK(!rig.connection->UseMaterial(other.Value()));

    render::RenderMaterialId previous;
    for (int32 round = 0; round < 2; ++round) {
        auto used = rig.connection->UseMaterial(made.Value());
        REQUIRE(used);
        // 앞 사용이 아직 놓이는 중이어도 새 렌더 머티리얼로 다시 추가한다.
        CHECK(!(used.Value() == previous));
        previous = used.Value();
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        const render::RenderMaterialAdd* add = FindAdd(frame, used.Value());
        REQUIRE(add != nullptr);
        CHECK(add->desc.parameters[WetnessParameter].defaults[0] == 0.5);
        rig.connection->Commit(true);
        rig.connection->UnuseMaterial(made.Value());
        REQUIRE(rig.scene->AttachConnection(nullptr));
        REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    }

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.resources.Find(ParentAsset)->users == 0);
}

// 제거는 받아들여졌는데 lane 마커를 걸지 못하면(할당 실패) 자원과 옛 값 사본을 놓지 않는다. 다음
// Commit이 마커를 다시 걸고, 제거는 다시 싣지 않는다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialMarkerRetry) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    const RuntimeMaterialRenderCache& cache = rig.connection->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    auto used = rig.connection->UseMaterial(made.Value());
    REQUIRE(used);
    const auto commitWithoutMarker = [&]() noexcept {
        rig.laneGate.FailFromAttempt(1);
        rig.connection->Commit(true);
        CHECK(rig.laneGate.Attempts() != 0);
        rig.laneGate.DisableFailure();
    };

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(FindAdd(frame, used.Value()) != nullptr);
    rig.connection->Commit(true);

    // 옛 값 사본이다.
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.5f));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    commitWithoutMarker();
    CHECK(cache.HasUnmarkedRetired());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(!cache.HasUnmarkedRetired());

    // 지운 머티리얼의 자원이다.
    rig.connection->UnuseMaterial(made.Value());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialRemoves.Size() == 1);
    commitWithoutMarker();
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(ParentAsset)->users == 1);
    CHECK(frame.packets[0].changes.materialRemoves.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(ParentAsset)->users == 0);
    rig.connection->Commit(true);
    REQUIRE(store.Release(made.Value()));
}

// 부모를 고쳐 저장하면 런타임 머티리얼도 같은 id로 통째 교체된다. 거부되면 다시 싣고, 받아들여질
// 때까지 옛 판을 놓지 않는다. 그동안 바뀐 값은 교체가 싣는다.
TEST(WorldIntegration_RenderSceneRuntimeMaterialParentRefreshed) {
    SceneRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Begin());
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    auto used = rig.connection->UseMaterial(made.Value());
    REQUIRE(used);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);

    rig.resources.listedMaterials[0] = ParentAsset;
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.75f));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        const auto& changes = frame.packets[0].changes;
        REQUIRE(changes.materialReplaces.Size() == 1);
        CHECK(changes.materialReplaces[0].id == used.Value());
        CHECK(changes.materialReplaces[0].desc.parameters[WetnessParameter].defaults[0] == 0.75);
        CHECK(changes.materialUpdates.IsEmpty() && changes.materialAdds.IsEmpty());
        CHECK(rig.resources.released.materials == 0);
        rig.connection->Commit(accepted);
        REQUIRE(rig.Settle());
        rig.connection->Update();
        CHECK(rig.resources.released.materials == (accepted ? 1u : 0u));
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty() &&
          frame.packets[0].changes.materialUpdates.IsEmpty());
    rig.connection->Commit(true);
}
