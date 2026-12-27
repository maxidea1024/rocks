#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// 렌더 장면 연결의 specular profile 시험이다(Docs/Design/LayeredSurface 12.3절). 사용자·순서 규칙은
// toon profile과 같은 코드를 쓰므로(RenderSceneToonProfileTests), 여기서는 값의 복사, 제거, 텍스처
// 새 판의 갱신을 본다.
using namespace rocks;

namespace render_scene_specular_profile_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId SecondMaterial{Guid{0x5253535052000000ull, 1}};
constexpr AssetId ProfileP{Guid{0x5253535052000000ull, 2}};
constexpr AssetId ProfileTextureAsset{Guid{0x5253535052000000ull, 3}};
constexpr float FirstView = 3.0f;

// 표본마다 다른 값과 텍스처를 가진 렌더 값이다.
SharedPtr<SpecularProfileRenderData> MakeData(Allocator& allocator,
                                              render::RenderTextureRef texture) noexcept {
    auto made = SharedPtr<SpecularProfileRenderData>::TryMake(allocator);
    if (!made) {
        return SharedPtr<SpecularProfileRenderData>{};
    }

    SpecularProfileRenderData& data = *made.Value();
    data.halfVector = true;
    data.textureAsset = ProfileTextureAsset;
    data.texture.texture = texture;
    for (uint32 index = 0; index < render::RenderSpecularProfileSamples; ++index) {
        data.curves[index].view[0] = FirstView + static_cast<float>(index);
    }

    return Move(made.Value());
}

bool ReadyWith(SceneRig& rig, AssetId material, render::RenderTextureRef texture,
               bool overridden) noexcept {
    FakeResources::Entry& entry = rig.resources.Ensure(material);
    entry.state = MaterialRenderState::Ready;
    entry.specularCount = 1;
    entry.specularProfiles[0] = ProfileP;
    entry.specularData[0] = MakeData(rig.allocator, texture);
    if (overridden) {
        entry.specularOverride = ProfileP;
        entry.specularOverrideData = MakeData(rig.allocator, texture);
    }

    return static_cast<bool>(entry.specularData[0]) &&
           (!overridden || static_cast<bool>(entry.specularOverrideData));
}

TEST(WorldIntegration_RenderSceneSpecularProfiles) {
    const render::RenderTextureRef oldTexture{SlotHandle{9, 1}};
    const render::RenderTextureRef newTexture{SlotHandle{9, 2}};
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    REQUIRE(ReadyWith(rig, MaterialAsset, oldTexture, false));
    REQUIRE(ReadyWith(rig, SecondMaterial, oldTexture, true));
    ObjectHandle firstActor;
    ObjectHandle secondActor;
    const ObjectHandle first = rig.AddMeshTo(*rig.world, firstActor, MaterialAsset);
    const ObjectHandle second = rig.AddMeshTo(*rig.world, secondActor, SecondMaterial);
    REQUIRE(!first.IsNull() && !second.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.specularProfileAdds.Size() == 1);
    CHECK(rig.connection->LiveSpecularProfiles() == 1);
    CHECK(rig.connection->SpecularProfileUsers(ProfileP) == 3);
    const render::RenderSpecularProfileAdd& add = added.specularProfileAdds[0];
    CHECK(add.desc.halfVector && add.desc.texture.texture == oldTexture);
    REQUIRE(add.desc.curves.Size() == render::RenderSpecularProfileSamples);
    // 값은 packet 메모리로 복사됐다.
    rig.resources.Ensure(MaterialAsset).specularData[0]->curves[512].view[0] = 0.0f;
    rig.resources.Ensure(SecondMaterial).specularData[0]->curves[512].view[0] = 0.0f;
    CHECK(add.desc.curves[512].view[0] == FirstView + 512.0f);
    REQUIRE(added.materialAdds.Size() == 2);
    uint32 overrides = 0;
    for (const render::RenderMaterialAdd& material : added.materialAdds) {
        REQUIRE(material.desc.specularProfileCount == 1);
        CHECK(material.desc.specularProfiles[0] == add.id);
        overrides += material.desc.specularProfileOverride == add.id ? 1u : 0u;
    }

    CHECK(overrides == 1);
    const render::RenderSpecularProfileId profile = add.id;
    REQUIRE(Accept(rig));

    // 텍스처의 새 판은 profile을 갱신한다. 거부된 packet의 갱신은 다시 싣는다.
    rig.resources.Ensure(SecondMaterial).specularData[0]->texture.texture = newTexture;
    rig.resources.Ensure(SecondMaterial).specularOverrideData->texture.texture = newTexture;
    rig.resources.listedTextures[0] = ProfileTextureAsset;
    rig.resources.refilledMaterials[0] = SecondMaterial;
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        CHECK(changes.specularProfileAdds.IsEmpty());
        REQUIRE(changes.specularProfileUpdates.Size() == 1);
        CHECK(changes.specularProfileUpdates[0].id == profile);
        CHECK(changes.specularProfileUpdates[0].desc.texture.texture == newTexture);
        rig.connection->Commit(accepted);
    }

    REQUIRE(rig.Settle());
    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.specularProfileRemoves.IsEmpty());
    CHECK(rig.connection->SpecularProfileUsers(ProfileP) == 1);
    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.specularProfileRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.specularProfileRemoves[0] == profile);
    CHECK(rig.connection->LiveSpecularProfiles() == 0);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);
}

} // namespace render_scene_specular_profile_tests_file
