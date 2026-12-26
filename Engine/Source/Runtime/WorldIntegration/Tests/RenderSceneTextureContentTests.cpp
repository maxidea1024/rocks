#include "RuntimeMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 장면 연결이 render target의 내용 번호를 머티리얼에 전하는 시험이다(Docs/Design/
// RenderTargetTexture.ko.md 5.3절, 10절 RT3).
using namespace rocks;
using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::runtime_material_test_support;

namespace render_scene_texture_content_tests_file {

constexpr AssetId PlainAsset{Guid{0x524d504100000000ull, 4}};

// 이 id의 값 교체다(없으면 null).
const render::RenderMaterialUpdate* FindUpdate(const RenderSceneFrame& frame,
                                               render::RenderMaterialId id) noexcept {
    for (const render::RenderMaterialUpdate& update : frame.packets[0].changes.materialUpdates) {
        if (update.id == id) {
            return &update;
        }
    }

    return nullptr;
}

// ParentAsset은 FirstTexture(render target)를, PlainAsset은 SecondTexture(보통 텍스처)를 읽는다.
struct ContentRig {
    ContentRig() noexcept : parent(rig.allocator) {
        if (!parent.ready) {
            return;
        }

        parent.Install(rig.resources);
        const auto add = [this](AssetId material, const AssetId& texture) noexcept {
            FakeResources::Entry& entry = rig.resources.Ensure(material);
            entry.state = MaterialRenderState::Ready;
            entry.textures = Span<const AssetId>(&texture, 1);
            FakeResources::Entry& shown = rig.resources.Ensure(texture);
            shown.textureState = TextureRenderState::Ready;
            shown.dimension = graphics::TextureDimension::Texture2D;
        };
        add(ParentAsset, FirstTexture);
        add(PlainAsset, SecondTexture);
        rig.resources.Ensure(FirstTexture).isRenderTarget = true;
        ready = rig.Begin();
    }

    usize Updates(const RenderSceneFrame& frame) const noexcept {
        return frame.packets[0].changes.materialUpdates.Size();
    }

    SceneRig rig;
    ParentMaterial parent;
    bool ready = false;
};

// 쓰기를 끝내면 그 텍스처를 읽는 에셋 머티리얼과 런타임 머티리얼만 다시 실린다. 거부된 packet은
// 다음 packet에 다시 싣고, 받아들여지면 멈춘다. 텍스처 id는 그대로다.
TEST(WorldIntegration_RenderSceneTextureContentReachesMaterials) {
    ContentRig bench;
    REQUIRE(bench.ready);
    SceneRig& rig = bench.rig;
    // 첫 추가 전에 쓴 내용은 추가가 싣는다.
    rig.resources.FinishWrite(FirstTexture);
    auto runtime = rig.scene->RuntimeMaterials().Create(ParentAsset);
    REQUIRE(runtime);
    auto usedRuntime = rig.connection->UseMaterial(runtime.Value());
    auto usedAsset = rig.connection->UseMaterial(ParentAsset);
    auto usedPlain = rig.connection->UseMaterial(PlainAsset);
    REQUIRE((usedRuntime && usedAsset && usedPlain));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderMaterialAdd* asset = FindAdd(frame, usedAsset.Value());
    const render::RenderMaterialAdd* plain = FindAdd(frame, usedPlain.Value());
    REQUIRE((asset != nullptr && plain != nullptr));
    REQUIRE(FindAdd(frame, usedRuntime.Value()) != nullptr);
    CHECK(asset->desc.textureContentRevision == 1 && plain->desc.textureContentRevision == 0);
    const render::RenderTextureRef shown = asset->desc.textures[0];
    CHECK(bench.Updates(frame) == 0);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(bench.Updates(frame) == 0);
    rig.connection->Commit(true);

    rig.resources.FinishWrite(FirstTexture);
    rig.resources.FinishWrite(FirstTexture);
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        CHECK(bench.Updates(frame) == 2 && FindUpdate(frame, usedPlain.Value()) == nullptr);
        for (const render::RenderMaterialId id : {usedAsset.Value(), usedRuntime.Value()}) {
            const render::RenderMaterialUpdate* update = FindUpdate(frame, id);
            REQUIRE(update != nullptr);
            CHECK(update->textureContentRevision == 3);
            REQUIRE(update->textures.Size() >= 1);
        }

        CHECK(FindUpdate(frame, usedAsset.Value())->textures[0] == shown);
        rig.connection->Commit(accepted);
    }

    // 읽는 머티리얼이 없는 render target의 쓰기는 아무것도 싣지 않는다.
    rig.resources.FinishWrite(AssetId{Guid{0x524d504100000000ull, 5}});
    REQUIRE(rig.Frame(frame));
    CHECK(bench.Updates(frame) == 0);
    rig.connection->Commit(true);
    rig.connection->UnuseMaterial(runtime.Value());
    rig.connection->UnuseMaterial(ParentAsset);
    rig.connection->UnuseMaterial(PlainAsset);
}

// 통째 교체를 기다리는 머티리얼은 교체가 번호를 싣고, 교체 뒤의 packet은 다시 싣지 않는다. 읽는
// 텍스처가 render target으로 바뀐 머티리얼은 그때부터 번호를 받는다.
TEST(WorldIntegration_RenderSceneTextureContentWithReplace) {
    ContentRig bench;
    REQUIRE(bench.ready);
    SceneRig& rig = bench.rig;
    auto used = rig.connection->UseMaterial(ParentAsset);
    auto usedPlain = rig.connection->UseMaterial(PlainAsset);
    REQUIRE((used && usedPlain));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);

    rig.resources.FinishWrite(FirstTexture);
    rig.resources.refilledMaterials[0] = ParentAsset;
    REQUIRE(rig.Frame(frame));
    const auto replaces = frame.packets[0].changes.materialReplaces;
    REQUIRE(replaces.Size() == 1);
    CHECK(replaces[0].id == used.Value() && replaces[0].desc.textureContentRevision == 1);
    CHECK(bench.Updates(frame) == 0);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(bench.Updates(frame) == 0);
    rig.connection->Commit(true);

    rig.resources.Ensure(SecondTexture).isRenderTarget = true;
    rig.resources.refilledMaterials[0] = PlainAsset;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.Size() == 1);
    rig.connection->Commit(true);
    rig.resources.FinishWrite(SecondTexture);
    REQUIRE(rig.Frame(frame));
    CHECK(bench.Updates(frame) == 1);
    const render::RenderMaterialUpdate* update = FindUpdate(frame, usedPlain.Value());
    CHECK((update != nullptr && update->textureContentRevision == 2));
    rig.connection->Commit(true);
    rig.connection->UnuseMaterial(ParentAsset);
    rig.connection->UnuseMaterial(PlainAsset);
}

// 런타임 머티리얼이 텍스처 칸에 render target을 넣으면 값 교체가 번호를 싣고, 그 뒤의 쓰기가
// 닿는다.
TEST(WorldIntegration_RenderSceneTextureContentRuntimeSlot) {
    ContentRig bench;
    REQUIRE(bench.ready);
    SceneRig& rig = bench.rig;
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto runtime = store.Create(PlainAsset);
    REQUIRE(runtime);
    auto used = rig.connection->UseMaterial(runtime.Value());
    REQUIRE(used);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    rig.resources.FinishWrite(FirstTexture);
    REQUIRE(rig.Frame(frame));
    CHECK(bench.Updates(frame) == 0);
    rig.connection->Commit(true);

    REQUIRE(store.SetTexture(runtime.Value(), bench.parent.Named("Weights"),
                             RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(rig.Frame(frame));
    REQUIRE(bench.Updates(frame) == 1);
    CHECK(frame.packets[0].changes.materialUpdates[0].textureContentRevision == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(bench.Updates(frame) == 0);
    rig.connection->Commit(true);
    rig.resources.FinishWrite(FirstTexture);
    REQUIRE(rig.Frame(frame));
    REQUIRE(bench.Updates(frame) == 1);
    CHECK(frame.packets[0].changes.materialUpdates[0].textureContentRevision == 2);
    rig.connection->Commit(true);
    rig.connection->UnuseMaterial(runtime.Value());
}

// 정수 형식은 빈 텍스처로 보이므로 그 쓰기는 머티리얼을 다시 싣지 않는다.
TEST(WorldIntegration_RenderSceneTextureContentIgnoresIntegers) {
    ContentRig bench;
    REQUIRE(bench.ready);
    SceneRig& rig = bench.rig;
    rig.resources.Ensure(FirstTexture).textureFormat = graphics::PixelFormat::R32Uint;
    auto used = rig.connection->UseMaterial(ParentAsset);
    REQUIRE(used);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    rig.resources.FinishWrite(FirstTexture);
    REQUIRE(rig.Frame(frame));
    CHECK(bench.Updates(frame) == 0);
    rig.connection->Commit(true);
    rig.connection->UnuseMaterial(ParentAsset);
}

// 읽기는 받아들여진 packet의 Commit에서 오른다. 거부된 packet의 쓰기는 다음 packet이 다시 싣는다.
TEST(WorldIntegration_RenderScenePostsTextureReadsOnCommit) {
    ContentRig bench;
    REQUIRE(bench.ready);
    SceneRig& rig = bench.rig;
    const uint32 before = rig.resources.textureReadPosts;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.textureReadPosts == before);
    rig.connection->Commit(false);
    CHECK(rig.resources.textureReadPosts == before);
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(rig.resources.textureReadPosts == before + 1);
}

} // namespace render_scene_texture_content_tests_file
