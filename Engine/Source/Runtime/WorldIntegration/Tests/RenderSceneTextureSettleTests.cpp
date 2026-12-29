#include "RuntimeMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 텍스처의 큰 mip이 처음 다 올라온 것을 렌더러에 알리는 규칙의 시험이다(Docs/Design/
// TextureStreaming 5.7.7절): 모양이 텍스처에 달린 머티리얼의 다시 그리기, 첫 capture의 기다림과
// 상한.
using namespace rocks;
using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::runtime_material_test_support;

namespace rocks::render_scene_texture_settle_tests_file {

constexpr AssetId ShapeTexture{Guid{0x5254535400000000ull, 1}};
constexpr AssetId ColorTexture{Guid{0x5254535400000000ull, 2}};
constexpr AssetId UnusedTexture{Guid{0x5254535400000000ull, 3}};
// 장면이 텍스처를 기다리는 프레임 수다(RenderSceneSubsystem::WaitsForTextures의 MaxFrames).
constexpr uint32 CaptureWaitFrames = 120;

// ShapeTexture와 ColorTexture를 쓰는 MaterialAsset과, 그것을 그리는 메시 하나다.
struct SettleRig : SceneRig {
    bool Open(bool hasTexturedShape) noexcept {
        FakeResources::Entry& entry = resources.Ensure(MaterialAsset);
        entry.textures = Span<const AssetId>(textures, 2);
        entry.hasTexturedShape = hasTexturedShape;
        resources.Ensure(ShapeTexture);
        resources.Ensure(ColorTexture);
        return Begin() && Prime(*this);
    }

    // 머티리얼이 준비돼 추가된 프레임을 만든다. 아직 보내지 않는다.
    const render::RenderMaterialAdd* Show() noexcept {
        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        ObjectHandle actor;
        if (AddMesh(actor).IsNull()) {
            return nullptr;
        }

        const render::SceneChangeList* changes = Build();
        return changes != nullptr && changes->materialAdds.Size() == 1 ? &changes->materialAdds[0]
                                                                       : nullptr;
    }

    const render::SceneChangeList* Build() noexcept {
        return Frame(frame) && !frame.packets.IsEmpty() ? &frame.packets[0].changes : nullptr;
    }

    // 다음 프레임이 싣는 머티리얼 갱신의 내용 번호다. 갱신이 없으면 0이다. 프레임을 끝낸다.
    uint64 NextRevision(render::RenderMaterialId id, bool accepted = true) noexcept {
        const render::SceneChangeList* changes = Build();
        CHECK(changes != nullptr && changes->materialReplaces.IsEmpty() &&
              changes->materialAdds.IsEmpty());
        uint64 revision = 0;
        if (changes != nullptr && !changes->materialUpdates.IsEmpty()) {
            CHECK(changes->materialUpdates.Size() == 1 && changes->materialUpdates[0].id == id);
            revision = changes->materialUpdates[0].textureContentRevision;
        }

        connection->Commit(accepted);
        CHECK(Settle());
        return revision;
    }

    AssetId textures[2] = {ShapeTexture, ColorTexture};
    RenderSceneFrame frame;
};

} // namespace rocks::render_scene_texture_settle_tests_file

using namespace rocks::render_scene_texture_settle_tests_file;

// 마스크 머티리얼은 쓰는 텍스처가 다 올라올 때마다 한 번 다시 보낸다. 거부되면 다시 싣는다. 쓰지
// 않는 텍스처는 상관없다.
TEST(WorldIntegration_RenderSceneTextureSettleRedrawsShapes) {
    SettleRig rig;
    REQUIRE(rig.Open(true));
    const render::RenderMaterialAdd* add = rig.Show();
    REQUIRE(add != nullptr);
    const render::RenderMaterialId id = add->id;
    CHECK(add->desc.textureContentRevision == 0);
    REQUIRE(Accept(rig));
    CHECK(rig.NextRevision(id) == 0);

    rig.resources.SettleTexture(ShapeTexture);
    CHECK(rig.NextRevision(id, false) == 1);
    CHECK(rig.NextRevision(id) == 1);
    CHECK(rig.NextRevision(id) == 0);

    rig.resources.SettleTexture(UnusedTexture);
    CHECK(rig.NextRevision(id) == 0);
    // 한 프레임에 여럿이 올라와도 한 번이다.
    rig.resources.SettleTexture(ShapeTexture);
    rig.resources.SettleTexture(ColorTexture);
    CHECK(rig.NextRevision(id) == 2);
    CHECK(rig.NextRevision(id) == 0);
}

// 갱신은 텍스처 표의 복사본을 싣는다. 캐시가 에셋의 표를 제자리에서 바꾸기 때문이다.
TEST(WorldIntegration_RenderSceneTextureSettleCopiesTheTable) {
    SettleRig rig;
    const render::RenderTextureRef refs[] = {{SlotHandle{9, 1}}, {SlotHandle{9, 2}}};
    const render::RenderTextureExtent extents[] = {{64, 32, 1}, {16, 8, 1}};
    rig.resources.materialDesc.textures = refs;
    rig.resources.materialDesc.textureExtents = extents;
    rig.resources.materialDesc.referencedTextureCount = 2;
    REQUIRE(rig.Open(true));
    REQUIRE(rig.Show() != nullptr);
    REQUIRE(Accept(rig));
    rig.resources.SettleTexture(ColorTexture);
    const render::SceneChangeList* changes = rig.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialUpdates.Size() == 1);
    const render::RenderMaterialUpdate& update = changes->materialUpdates[0];
    REQUIRE((update.textures.Size() == 2 && update.textureExtents.Size() == 2));
    CHECK(update.textures.Data() != refs && update.textures[1] == refs[1]);
    CHECK(update.textureExtents.Data() != extents && update.textureExtents[1].x == 16);
    REQUIRE(Accept(rig));
}

// 모양이 텍스처와 상관없으면 보내지 않는다.
TEST(WorldIntegration_RenderSceneTextureSettleSkipsOpaque) {
    SettleRig rig;
    REQUIRE(rig.Open(false));
    const render::RenderMaterialAdd* add = rig.Show();
    REQUIRE(add != nullptr);
    const render::RenderMaterialId id = add->id;
    REQUIRE(Accept(rig));
    rig.resources.SettleTexture(ShapeTexture);
    CHECK(rig.NextRevision(id) == 0);
}

// 추가하기 전에 올라온 것은 추가가 이미 그린다. 거부된 추가를 다시 싣는 사이에 올라온 것도 같다.
TEST(WorldIntegration_RenderSceneTextureSettleBeforeTheAdd) {
    SettleRig rig;
    REQUIRE(rig.Open(true));
    rig.resources.SettleTexture(ShapeTexture);
    const render::RenderMaterialAdd* add = rig.Show();
    REQUIRE(add != nullptr);
    rig.connection->Commit(false);
    rig.resources.SettleTexture(ColorTexture);
    const render::SceneChangeList* changes = rig.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->materialAdds.Size() == 1);
    CHECK(changes->materialUpdates.IsEmpty());
    const render::RenderMaterialId id = changes->materialAdds[0].id;
    // 추가를 실은 프레임과 다음 프레임 사이에 올라온 것은 갱신이 싣는다.
    REQUIRE(Accept(rig));
    CHECK(rig.NextRevision(id) == 0);
    // 다른 텍스처가 올라와 모든 머티리얼을 다시 견줄 때도, 추가가 이미 그린 것은 세지 않는다.
    rig.resources.SettleTexture(UnusedTexture);
    CHECK(rig.NextRevision(id) == 0);
    rig.resources.SettleTexture(ColorTexture);
    CHECK(rig.NextRevision(id) == 1);
}

// 교체를 싣는 프레임에는 교체가 번호를 싣고 갱신은 없다. 그 뒤로 다시 보내지 않는다.
TEST(WorldIntegration_RenderSceneTextureSettleWithAReplace) {
    SettleRig rig;
    REQUIRE(rig.Open(true));
    const render::RenderMaterialAdd* add = rig.Show();
    REQUIRE(add != nullptr);
    const render::RenderMaterialId id = add->id;
    REQUIRE(Accept(rig));
    rig.resources.SettleTexture(ShapeTexture);
    render::RenderMaterialDesc edited;
    rig.resources.Ensure(MaterialAsset).desc = &edited;
    rig.resources.listedMaterials[0] = MaterialAsset;
    for (const bool accepted : {false, true}) {
        const render::SceneChangeList* changes = rig.Build();
        REQUIRE(changes != nullptr);
        REQUIRE(changes->materialReplaces.Size() == 1);
        CHECK(changes->materialReplaces[0].desc.textureContentRevision == 1);
        CHECK(changes->materialUpdates.IsEmpty());
        rig.connection->Commit(accepted);
        REQUIRE(rig.Settle());
    }

    CHECK(rig.NextRevision(id) == 0);
    rig.resources.SettleTexture(ShapeTexture);
    CHECK(rig.NextRevision(id) == 2);
}

// 런타임 머티리얼은 자기가 바꿔 끼운 텍스처를 본다. 값의 갱신과 겹치면 하나로 간다.
TEST(WorldIntegration_RenderSceneTextureSettleOfRuntimeMaterials) {
    SettleRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    FakeResources::Entry& entry = rig.resources.Ensure(ParentAsset);
    entry.state = MaterialRenderState::Ready;
    entry.textures = Span<const AssetId>(rig.textures, 1);
    entry.hasTexturedShape = true;
    REQUIRE(rig.Open(false));
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    FakeResources::Entry& texture = rig.resources.Ensure(FirstTexture);
    texture.textureState = TextureRenderState::Ready;
    texture.dimension = graphics::TextureDimension::Texture2D;
    texture.textureWidth = 64;
    texture.textureHeight = 64;
    REQUIRE(store.SetTexture(made.Value(), parent.Named("Weights"),
                             RuntimeMaterialTexture(FirstTexture)));
    auto used = rig.connection->UseMaterial(made.Value());
    REQUIRE(used);
    const render::RenderMaterialId id = used.Value();
    const render::SceneChangeList* changes = nullptr;
    const render::RenderMaterialAdd* add = nullptr;
    for (uint32 frame = 0; frame < 4 && add == nullptr; ++frame) {
        changes = rig.Build();
        REQUIRE(changes != nullptr);
        add = FindAdd(rig.frame, id);
        if (add == nullptr) {
            REQUIRE(Accept(rig));
        }
    }

    REQUIRE(add != nullptr);
    const uint64 content = add->desc.textureContentRevision;
    REQUIRE(Accept(rig));
    CHECK(rig.NextRevision(id) == 0);
    rig.resources.SettleTexture(FirstTexture);
    CHECK(rig.NextRevision(id, false) == content + 1);
    CHECK(rig.NextRevision(id) == content + 1);
    CHECK(rig.NextRevision(id) == 0);

    rig.resources.SettleTexture(FirstTexture);
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.75f));
    CHECK(rig.NextRevision(id) == content + 2);
    CHECK(rig.NextRevision(id) == 0);
    // 값만 바꾸는 갱신도 마지막 번호를 싣는다. 작아지면 렌더러가 바뀐 것으로 안다.
    REQUIRE(store.SetScalar(made.Value(), parent.Named("Wetness"), 0.5f));
    CHECK(rig.NextRevision(id) == content + 2);
}

// 연결을 떼었다 붙이면 기다림을 처음부터 센다. 앞 연결에서 하던 기다림의 끝은 알리지 않는다.
TEST(WorldIntegration_RenderSceneTextureSettleRestartsOnReattach) {
    SettleRig rig;
    REQUIRE(rig.Open(false));
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = IntVec2(640, 360);
    const Span<const render::ViewDesc> views(&view, 1);
    const auto settling = [&rig]() noexcept {
        const render::SceneChangeList* changes = rig.Build();
        CHECK(changes != nullptr);
        const bool result = changes != nullptr && changes->texturesSettling;
        rig.connection->Commit(true);
        CHECK(rig.Settle());
        return result;
    };
    const auto reattach = [&rig, views]() noexcept {
        CHECK(rig.scene->AttachConnection(nullptr));
        CHECK(rig.scene->AttachConnection(rig.connection.Get()));
        CHECK(rig.scene->SetStreamingViews(views));
    };
    REQUIRE(rig.scene->SetStreamingViews(views));
    rig.resources.settlingTextures = 1;
    for (uint32 frame = 0; frame < CaptureWaitFrames / 2; ++frame) {
        CHECK(settling());
    }

    reattach();
    CHECK(!rig.scene->TakeTextureWaitEnded());
    for (uint32 frame = 0; frame < CaptureWaitFrames; ++frame) {
        CHECK(settling());
    }

    // 상한이 끝난 것을 아직 묻지 않았다.
    CHECK(!settling());
    reattach();
    CHECK(!rig.scene->TakeTextureWaitEnded());
    CHECK(settling());

    // 기다리던 중에 떼었다. 다음 연결은 기다린 적이 없다.
    reattach();
    rig.resources.settlingTextures = 0;
    CHECK(!settling() && !rig.scene->TakeTextureWaitEnded());
}

// 처음 올라오는 텍스처가 있으면 렌더러에 알린다. 로드가 끝나고 view가 생긴 뒤 정한 프레임이 지나면
// 그만두고, 다 올라온 뒤에는 처음부터 다시 센다. World마다 따로 센다.
TEST(WorldIntegration_RenderSceneTextureSettleHoldsCaptures) {
    SettleRig rig;
    REQUIRE(rig.Open(false));
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    const Span<const render::ViewDesc> views(&view, 1);
    const auto settling = [&rig]() noexcept {
        const render::SceneChangeList* changes = rig.Build();
        CHECK(changes != nullptr);
        const bool result = changes != nullptr && changes->texturesSettling;
        rig.connection->Commit(true);
        CHECK(rig.Settle());
        return result;
    };
    CHECK(!settling());

    // 머티리얼을 기다리는 물체가 있는 동안은 세지 않는다.
    rig.resources.settlingTextures = 2;
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    for (uint32 frame = 0; frame < 5; ++frame) {
        CHECK(!settling() && rig.frame.packets[0].changes.pendingLoads != 0);
    }

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const auto countHeld = [&settling]() noexcept {
        uint32 held = 0;
        while (held <= CaptureWaitFrames && settling()) {
            ++held;
        }

        return held;
    };
    // 보는 view가 없는 동안은 얼마든지 기다린다. 그릴 것이 없는 view도 없는 것과 같다. 첫 view가
    // 생긴 뒤부터 센다.
    CHECK(countHeld() == CaptureWaitFrames + 1);
    REQUIRE(rig.scene->SetStreamingViews(views));
    CHECK(countHeld() == CaptureWaitFrames + 1);
    view.renderSize = IntVec2(640, 360);
    REQUIRE(rig.scene->SetStreamingViews(views));
    (void)rig.scene->TakeTextureWaitEnded();
    CHECK(countHeld() == CaptureWaitFrames);
    // 상한을 넘겨 그만둔 것도 기다림의 끝이다. 한 번만 알린다.
    CHECK(rig.scene->TakeTextureWaitEnded());
    CHECK(!rig.scene->TakeTextureWaitEnded());
    CHECK(!settling());
    CHECK(!rig.scene->TakeTextureWaitEnded());
    // 그만둔 뒤 view가 사라져도 다시 기다리지 않는다.
    REQUIRE(rig.scene->SetStreamingViews({}));
    CHECK(!settling() && !rig.scene->TakeTextureWaitEnded());
    REQUIRE(rig.scene->SetStreamingViews(views));

    // 두 번째 World는 자기 상한을 처음부터 센다.
    REQUIRE(rig.AttachSecondWorld());
    CHECK(!settling() && rig.frame.packets.Size() == 2);
    CHECK(rig.frame.packets[1].changes.texturesSettling);

    CHECK(!rig.secondScene->TakeTextureWaitEnded());
    rig.resources.settlingTextures = 0;
    CHECK(!settling() && !rig.frame.packets[1].changes.texturesSettling);
    CHECK(rig.secondScene->TakeTextureWaitEnded());
    CHECK(!rig.scene->TakeTextureWaitEnded());
    rig.resources.settlingTextures = 1;
    CHECK(countHeld() == CaptureWaitFrames);

    // 다른 World의 텍스처는 기다리지 않는다.
    rig.resources.settlingTextures = 0;
    CHECK(!settling());
    rig.resources.settlingTextures = 1;
    rig.resources.settlingWorld = rig.secondScene->TextureWorld();
    CHECK(!settling() && rig.frame.packets[1].changes.texturesSettling);
    rig.resources.settlingWorld = rig.scene->TextureWorld();
    CHECK(settling() && !rig.frame.packets[1].changes.texturesSettling);
}
