#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderLibrary.h>
#include <TestSupport/Test.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>

// 다시 저장한 에셋의 새 판을 장면 연결이 바꾸는 규칙의 시험이다(Docs/Design/RocksStrata 49.4절):
// 머티리얼은 id를 지키는 교체 하나, SVT는 새 id, 광원은 값 다시 보내기, 옛 판은 렌더러가 다 쓴 뒤
// 놓기다. 새 판의 값은 가짜 자원 항목을 미리 바꿔 두고 listed 목록으로 알린다.
namespace rocks::test {

namespace render_scene_refresh_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId SvtAsset{Guid{0x5253524600000000ull, 2}};
constexpr AssetId SecondSvtAsset{Guid{0x5253524600000000ull, 3}};
constexpr AssetId ProfileP{Guid{0x5253524600000000ull, 4}};
constexpr AssetId ProfileQ{Guid{0x5253524600000000ull, 5}};
// 새 판 desc를 알아보는 값이다(컬렉션 수는 연결이 건드리지 않는다).
constexpr uint32 NewCollectionCount = 7;
constexpr const char* TestFormat = "D3D12_SM6";

// MaterialAsset을 쓰는 메시 하나를 렌더러에 보낸 장면이다.
struct RefreshRig : SceneRig {
    RefreshRig() noexcept {
        newDesc.parameterCollectionCount = NewCollectionCount;
    }

    // 머티리얼 항목을 시험이 채운 뒤 부른다. 머티리얼 추가까지 받아들인다.
    bool Show() noexcept {
        if (!Begin() || !Prime(*this)) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        ObjectHandle actor;
        component = AddMesh(actor);
        RenderSceneFrame frame;
        if (component.IsNull() || !Frame(frame) ||
            frame.packets[0].changes.materialAdds.Size() != 1) {
            return false;
        }

        id = frame.packets[0].changes.materialAdds[0].id;
        return Accept(*this);
    }

    // MaterialAsset의 새 판을 알린다.
    void RefreshMaterial() noexcept {
        resources.Ensure(MaterialAsset).desc = &newDesc;
        resources.listedMaterials[0] = MaterialAsset;
    }

    render::RenderMaterialDesc newDesc;
    ObjectHandle component{};
    render::RenderMaterialId id;
};

} // namespace render_scene_refresh_tests_file

using namespace render_scene_refresh_tests_file;

// 머티리얼 새 판: 같은 id의 교체 하나이고 추가·제거가 없다. 거부되면 다시 싣고, 받아들여진 뒤에는
// 싣지 않는다. 옛 판은 받아들여진 packet의 표지가 도달해야 놓인다.
TEST(WorldIntegration_RenderSceneRefreshReplacesMaterial) {
    RefreshRig rig;
    REQUIRE(rig.Show());
    rig.RefreshMaterial();
    CHECK(rig.connection->HasReadyRefresh());
    for (bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        REQUIRE(changes.materialReplaces.Size() == 1);
        CHECK(changes.materialReplaces[0].id == rig.id);
        CHECK(changes.materialReplaces[0].desc.parameterCollectionCount == NewCollectionCount);
        CHECK(changes.materialAdds.IsEmpty() && changes.materialRemoves.IsEmpty());
        CHECK(changes.adds.IsEmpty() && changes.removes.IsEmpty());
        CHECK(!rig.connection->HasReadyRefresh());
        CHECK(rig.resources.released.materials == 0);
        rig.connection->Commit(accepted);
        CHECK(rig.connection->PendingReleases() == 1);
    }

    // 표지가 도달하기 전에는 놓지 않는다.
    CHECK(rig.resources.released.materials == 0);
    REQUIRE(rig.Settle());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty());
    CHECK(rig.resources.released.materials == 1 && rig.connection->PendingReleases() == 0);
    CHECK(rig.resources.Find(MaterialAsset)->users == 1);
    rig.connection->Commit(true);
}

// 월드 둘이 같은 머티리얼을 쓰면 교체는 첫 packet에 하나다. 기본 머티리얼도 같은 길이다.
TEST(WorldIntegration_RenderSceneRefreshOnceForAllWorlds) {
    RefreshRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.AttachSecondWorld());
    ObjectHandle actor;
    REQUIRE(!rig.AddMeshTo(*rig.secondWorld, actor, MaterialAsset).IsNull());
    REQUIRE(Prime(rig));
    rig.RefreshMaterial();
    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).desc = &rig.newDesc;
    rig.resources.listedMaterials[1] = EngineDefaultSurfaceMaterialId;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 2);
    CHECK(frame.packets[0].changes.materialReplaces.Size() == 2);
    CHECK(frame.packets[1].changes.materialReplaces.IsEmpty());
    // 두 장면을 모두 다시 그려야 한다는 표시는 교체를 실은 packet에 있다.
    CHECK(render::HasSharedContentChanges(frame.packets[0].changes));
    CHECK(!render::HasSharedContentChanges(frame.packets[1].changes));
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.materials == 2);
}

// 텍스처만 새 판: 그것을 쓰는 머티리얼의 교체 하나이고, 옛 텍스처는 그 뒤에 놓인다.
TEST(WorldIntegration_RenderSceneRefreshTextureResendsMaterial) {
    RefreshRig rig;
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.profiles[0] = ProfileP;
    entry.profileCount = 1;
    REQUIRE(rig.Show());
    // 텍스처만 바뀐 머티리얼이 쥔 profile 값은 옛 것일 수 있으므로 보내지 않는다.
    entry.profileSettings[0].meanFreePathDistance = 5.0f;
    const render::RenderTextureRef textures[] = {{SlotHandle{9, 1}}};
    const render::RenderTextureExtent extents[] = {{64, 32, 1}};
    rig.newDesc.textures = textures;
    rig.newDesc.textureExtents = extents;
    entry.desc = &rig.newDesc;
    rig.resources.listedTextures[0] = FlatAsset;
    rig.resources.refilledMaterials[0] = MaterialAsset;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialReplaces.Size() == 1);
    CHECK(frame.packets[0].changes.materialReplaces[0].id == rig.id);
    CHECK(frame.packets[0].changes.subsurfaceProfileUpdates.IsEmpty());
    // 텍스처 표는 packet의 복사본이다(캐시가 다음 프레임에 제자리에서 바꾼다).
    const render::RenderMaterialDesc& sent = frame.packets[0].changes.materialReplaces[0].desc;
    REQUIRE(sent.textures.Size() == 1);
    CHECK(sent.textures.Data() != textures && sent.textures[0] == textures[0]);
    REQUIRE(sent.textureExtents.Size() == 1);
    CHECK(sent.textureExtents.Data() != extents && sent.textureExtents[0].x == 64);
    rig.connection->Commit(false);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    // 거부된 packet 뒤에는 렌더러가 옛 handle을 쓴다.
    CHECK(rig.resources.released.textures == 0);
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.textures == 1 && rig.resources.released.materials == 0);
}

// 아직 추가되지 않은 머티리얼의 새 판은 추가 하나로 간다. 거부된 추가가 잡아 둔 profile 목록은 새
// 판의 것으로 바뀐다.
TEST(WorldIntegration_RenderSceneRefreshBeforeAdd) {
    RefreshRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.state = MaterialRenderState::Ready;
    entry.profiles[0] = ProfileP;
    entry.profileCount = 1;
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialAdds.Size() == 1);
    rig.connection->Commit(false);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);

    entry.profiles[0] = ProfileQ;
    rig.RefreshMaterial();
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& changes = frame.packets[0].changes;
    REQUIRE(changes.materialAdds.Size() == 1);
    CHECK(changes.materialAdds[0].desc.parameterCollectionCount == NewCollectionCount);
    CHECK(changes.materialReplaces.IsEmpty());
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 0);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileQ) == 1);
    REQUIRE(changes.subsurfaceProfileAdds.Size() == 1);
    CHECK(changes.subsurfaceProfileRemoves.IsEmpty());
    REQUIRE(Accept(rig));
}

// profile이 있는 머티리얼의 새 판: 그대로 쓰는 profile은 제거되지 않고 새 값이 갱신으로 간다. 새로
// 쓰는 profile은 추가되고, 더 쓰지 않는 profile의 제거는 교체와 같은 packet이다.
TEST(WorldIntegration_RenderSceneRefreshProfiles) {
    constexpr float NewDistance = 3.0f;
    RefreshRig rig;
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.profiles[0] = ProfileP;
    entry.profileCount = 1;
    REQUIRE(rig.Show());

    entry.profiles[1] = ProfileQ;
    entry.profileCount = 2;
    entry.profileSettings[0].meanFreePathDistance = NewDistance;
    rig.RefreshMaterial();
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& both = frame.packets[0].changes;
    REQUIRE(both.materialReplaces.Size() == 1);
    REQUIRE(both.materialReplaces[0].desc.subsurfaceProfiles.Size() == 2);
    REQUIRE(both.subsurfaceProfileUpdates.Size() == 1 && both.subsurfaceProfileAdds.Size() == 1);
    CHECK(both.subsurfaceProfileUpdates[0].id ==
          both.materialReplaces[0].desc.subsurfaceProfiles[0]);
    CHECK(both.subsurfaceProfileUpdates[0].desc.settings->meanFreePathDistance == NewDistance);
    CHECK(both.subsurfaceProfileAdds[0].id == both.materialReplaces[0].desc.subsurfaceProfiles[1]);
    CHECK(both.subsurfaceProfileRemoves.IsEmpty());
    REQUIRE(Accept(rig));
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);

    // P를 빼면 그 제거가 교체와 같은 packet이다(렌더러는 교체를 먼저 적용한다).
    entry.profiles[0] = ProfileQ;
    entry.profileCount = 1;
    rig.RefreshMaterial();
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.Size() == 1);
    CHECK(frame.packets[0].changes.subsurfaceProfileRemoves.Size() == 1);
    CHECK(rig.connection->LiveSubsurfaceProfiles() == 1);
    REQUIRE(Accept(rig));
}

// SVT 새 판: 새 id의 추가, 그것을 가리키는 머티리얼 교체, 옛 id의 제거가 한 packet이다. 자원
// 사용자는 그대로이고, 거부되면 소스 참조를 되돌린 뒤 같은 것을 다시 싣는다.
TEST(WorldIntegration_RenderSceneRefreshSparseVolumeTexture) {
    RefreshRig rig;
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.volumes[0] = SvtAsset;
    entry.volumeCount = 1;
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    REQUIRE(rig.Show());
    render::RenderSparseVolumeTextureId oldId;
    REQUIRE(rig.connection->FindSendableSparseVolumeTexture(SvtAsset, oldId));

    rig.resources.listedVolumes[0] = SvtAsset;
    for (bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        REQUIRE(changes.sparseVolumeTextureAdds.Size() == 1);
        const render::RenderSparseVolumeTextureId newId = changes.sparseVolumeTextureAdds[0].id;
        CHECK(!(newId == oldId));
        REQUIRE(changes.materialReplaces.Size() == 1);
        REQUIRE(changes.materialReplaces[0].desc.sparseVolumeTextures.Size() == 1);
        CHECK(changes.materialReplaces[0].desc.sparseVolumeTextures[0] == newId);
        REQUIRE(changes.sparseVolumeTextureRemoves.Size() == 1);
        CHECK(changes.sparseVolumeTextureRemoves[0] == oldId);
        rig.connection->Commit(accepted);
    }

    // 첫 추가 하나와 새 판 추가 둘(하나는 거부)이다.
    CHECK(rig.resources.Find(SvtAsset)->svtAddsSent == 3);
    CHECK(rig.resources.Find(SvtAsset)->svtAddsUnsent == 1);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.resources.Find(SvtAsset)->users == 1 && rig.resources.Find(SvtAsset)->releases == 0);
    CHECK(rig.resources.released.sparseVolumeTextures == 1);
    CHECK(rig.connection->PendingReleases() == 0);
}

// 실패한 SVT 때문에 빈 칸으로 보낸 머티리얼은 SVT가 살아나면 새 id로 다시 실린다.
TEST(WorldIntegration_RenderSceneRefreshSparseVolumeRecovers) {
    RefreshRig rig;
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.volumes[0] = SvtAsset;
    entry.volumeCount = 1;
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Failed;
    REQUIRE(rig.Show());

    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    rig.resources.listedVolumes[0] = SvtAsset;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& changes = frame.packets[0].changes;
    REQUIRE(changes.sparseVolumeTextureAdds.Size() == 1 && changes.materialReplaces.Size() == 1);
    CHECK(changes.sparseVolumeTextureRemoves.IsEmpty());
    REQUIRE(changes.materialReplaces[0].desc.sparseVolumeTextures.Size() == 1);
    CHECK(changes.materialReplaces[0].desc.sparseVolumeTextures[0] ==
          changes.sparseVolumeTextureAdds[0].id);
    REQUIRE(Accept(rig));
}

// 새 판이 아직 읽는 중인 SVT를 쓰면 교체를 미룬다. 그동안 렌더러가 옛 판을 쓰므로 옛 SVT를
// 지우지도, 옛 판을 놓지도 않는다.
TEST(WorldIntegration_RenderSceneRefreshWaitsForSparseVolume) {
    RefreshRig rig;
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.volumes[0] = SvtAsset;
    entry.volumeCount = 1;
    rig.resources.Ensure(SvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    REQUIRE(rig.Show());

    entry.volumes[0] = SecondSvtAsset;
    rig.RefreshMaterial();
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty());
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves.IsEmpty());
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.materials == 0);
    CHECK(rig.resources.Find(SvtAsset)->releases == 0);

    rig.resources.Ensure(SecondSvtAsset).svtState = SparseVolumeTextureRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureAdds.Size() == 1);
    CHECK(frame.packets[0].changes.sparseVolumeTextureRemoves.Size() == 1);
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.materials == 1);
    CHECK(rig.resources.Find(SvtAsset)->releases == 1);
}

// 교체를 기다리는 머티리얼을 놓으면 제거로 끝나고 옛 판도 놓인다.
TEST(WorldIntegration_RenderSceneRefreshThenRelease) {
    RefreshRig rig;
    REQUIRE(rig.Show());
    FakeResources::Entry& entry = rig.resources.Ensure(MaterialAsset);
    entry.volumes[0] = SvtAsset;
    entry.volumeCount = 1;
    rig.RefreshMaterial();
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty());
    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty());
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.materials == 1 && rig.connection->PendingReleases() == 0);
    CHECK(rig.resources.Find(MaterialAsset)->users == 0);
    CHECK(rig.resources.Find(SvtAsset)->users == 0);
}

// 월드가 없어도 바뀐 머티리얼의 교체는 관리용 packet으로 간다(교체가 가리키는 추가까지 싣는다).
// 텍스처만 바뀌었으면 packet 없이 다음 표지에서 옛 판을 놓는다.
TEST(WorldIntegration_RenderSceneRefreshWithoutWorld) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    rig.world.Reset();
    rig.scene = nullptr;
    // 사라진 장면의 제거를 먼저 보낸다.
    RenderSceneFrame frame;
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    REQUIRE(Accept(rig));

    render::RenderMaterialDesc newDesc;
    newDesc.parameterCollectionCount = NewCollectionCount;
    FakeResources::Entry& entry = rig.resources.Ensure(EngineDefaultSurfaceMaterialId);
    entry.desc = &newDesc;
    entry.profiles[0] = ProfileP;
    entry.profileCount = 1;
    rig.resources.listedMaterials[0] = EngineDefaultSurfaceMaterialId;
    CHECK(rig.connection->HasReadyRefresh());
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(frame.packets[0].scene.index == 0);
    CHECK(frame.packets[0].changes.materialReplaces.Size() == 1);
    CHECK(frame.packets[0].changes.subsurfaceProfileAdds.Size() == 1);
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.materials == 1);

    rig.resources.listedTextures[0] = FlatAsset;
    CHECK(rig.connection->HasReadyRefresh());
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    CHECK(frame.packets.IsEmpty());
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.textures == 1 && rig.connection->PendingReleases() == 0);
}

// 지정 cube의 새 판: sky와 반사 capture의 값을 다시 보낸다. 다른 텍스처의 새 판은 보내지 않는다.
TEST(WorldIntegration_RenderSceneRefreshLightTextures) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Ready;
    const ObjectHandle sky = rig.AddLight<SkyLightComponent>();
    const ObjectHandle capture = rig.AddLight<SphereReflectionCaptureComponent>();
    REQUIRE(!sky.IsNull() && !capture.IsNull());
    REQUIRE(
        IsTrue(rig.world->With<SkyLightComponent>(sky, [&rig](SkyLightComponent& value) noexcept {
            SoftObjectRef<Object> cubemap(rig.allocator);
            return cubemap.TryAssign(CubeAsset, {}).IsOk() &&
                   value.SetSourceType(SkyLightSourceType::SpecifiedCubemap).IsOk() &&
                   value.SetCubemap(cubemap).IsOk();
        })));
    REQUIRE(IsTrue(rig.world->With<SphereReflectionCaptureComponent>(
        capture, [&rig](SphereReflectionCaptureComponent& value) noexcept {
            SoftObjectRef<Object> cubemap(rig.allocator);
            return cubemap.TryAssign(CubeAsset, {}).IsOk() &&
                   value.SetSourceType(ReflectionSourceType::SpecifiedCubemap).IsOk() &&
                   value.SetCubemap(cubemap).IsOk();
        })));
    REQUIRE(Prime(rig));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.skyLightChanged);
    rig.connection->Commit(true);

    rig.resources.listedTextures[0] = FlatAsset;
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.skyLightChanged);
    CHECK(frame.packets[0].changes.reflectionCaptureUpdates.IsEmpty());
    REQUIRE(Accept(rig));

    rig.resources.listedTextures[0] = CubeAsset;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged);
    CHECK(frame.packets[0].changes.reflectionCaptureUpdates.Size() == 1);
    // 텍스처 사용자는 그대로다(같은 에셋).
    CHECK(rig.resources.Find(CubeAsset)->releases == 0);
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.textures == 2);
}

namespace render_scene_refresh_tests_file {

// 묶음 상태 하나만 답하는 공급자다.
class RefreshProvider final : public render::ShaderProvider {
public:
    Result<void> RequestLibrary(const render::ShaderProvisionRequest& request,
                                render::ShaderSet& set) noexcept override {
        (void)request;
        (void)set;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    render::MaterialBundleProvision BundleProvision(StringView formatId,
                                                    uint64 bundleId) const noexcept override {
        (void)formatId;
        (void)bundleId;
        return provision;
    }

    render::MaterialBundleProvision provision = render::MaterialBundleProvision::Pending;
};

// 셰이더 묶음 하나를 가리키는 머티리얼 기술이다.
struct BundleDesc {
    BundleDesc(Allocator& allocator, uint8 key) noexcept
        : artifact(allocator), formatArtifact(allocator) {
        for (uint8& value : artifact.shaderSetId.bytes) {
            value = key;
        }

        ok = formatArtifact.formatId.TryAssign(StringView(TestFormat)).IsOk();
        formatArtifact.artifact = 0;
        desc.artifacts = Span<const material::MaterialArtifact>(&artifact, 1);
        desc.formatArtifacts = Span<const material::MaterialFormatArtifact>(&formatArtifact, 1);
        desc.parameterCollectionCount = NewCollectionCount;
        bundle = shader::MaterialShaderBundleId(artifact.shaderSetId);
    }

    material::MaterialArtifact artifact;
    material::MaterialFormatArtifact formatArtifact;
    render::RenderMaterialDesc desc;
    uint64 bundle = 0;
    bool ok = false;
};

} // namespace render_scene_refresh_tests_file

// 원천 실행: 새 판의 셰이더 묶음이 게시되기 전에는 옛 판을 보이고, 게시되면 바꾼다. 공급자가 만들지
// 못했으면 그 새 판을 버리고 옛 판이 남는다.
TEST(WorldIntegration_RenderSceneRefreshWaitsForShaders) {
    // 장면보다 오래 산다(연결이 호스트를 가리킨다).
    SystemAllocator allocator;
    render::EngineShaderHost host(allocator);
    RefreshProvider provider;
    BundleDesc first(allocator, 1);
    BundleDesc second(allocator, 2);
    BundleDesc third(allocator, 3);
    REQUIRE(first.ok && second.ok && third.ok);
    RefreshRig rig;
    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).desc = &first.desc;
    rig.resources.Ensure(MaterialAsset).desc = &first.desc;
    REQUIRE(rig.Show());
    REQUIRE(host.AttachProvider(provider));
    const uint64 bundles[] = {first.bundle, second.bundle};
    REQUIRE(host.ProjectBundles().Publish(render::ProjectBundleSource::Provider,
                                          StringView(TestFormat), Span<const uint64>(bundles, 1)));
    rig.connection->AttachShaderHost(&host);
    CHECK(rig.connection->IsReady());

    // 지금 판의 묶음은 다 있다. 새 판만 자기 묶음을 기다린다.
    CHECK(!rig.connection->IsWaitingForMaterialShaders());
    rig.resources.Ensure(MaterialAsset).nextDesc = &second.desc;
    rig.resources.listedMaterials[0] = MaterialAsset;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.lastVerdict == MaterialNextVerdict::Wait);
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty());
    CHECK(rig.connection->HasReadyRefresh());
    // 호스트가 프레임을 이어 보내야 렌더 lane이 새 묶음을 채택한다.
    CHECK(rig.connection->IsWaitingForMaterialShaders());
    rig.connection->Commit(true);

    REQUIRE(host.ProjectBundles().Publish(render::ProjectBundleSource::Provider,
                                          StringView(TestFormat), Span<const uint64>(bundles, 2)));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.lastVerdict == MaterialNextVerdict::Publish);
    CHECK(!rig.connection->IsWaitingForMaterialShaders());
    CHECK(frame.packets[0].changes.materialReplaces.Size() == 1);
    REQUIRE(Accept(rig));

    // 만들지 못한 묶음이다.
    provider.provision = render::MaterialBundleProvision::Failed;
    rig.resources.Ensure(MaterialAsset).nextDesc = &third.desc;
    rig.resources.listedMaterials[0] = MaterialAsset;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.lastVerdict == MaterialNextVerdict::Drop);
    CHECK(!rig.connection->IsWaitingForMaterialShaders());
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty());
    CHECK(!rig.connection->HasReadyRefresh());
    REQUIRE(Accept(rig));
    CHECK(rig.resources.released.materials == 1);
    rig.connection->AttachShaderHost(nullptr);
    host.DetachProvider(provider);
}

} // namespace rocks::test
