#include "../Private/TextureAssetLoader.h"
#include "TextureGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

// 텍스처 내보내기 시험이다(Docs/Design/TextureGraph.ko.md 9장): 만들기, 다시 내보내면 같은 에셋의
// 원본만 바뀌고 되돌리기가 되는지, 바꾸면 안 되는 에셋의 거부, 만든 텍스처를 다시 읽기.
#if ROCKS_WITH_EDITOR_DATA

namespace texture_graph_export_tests_file {

using namespace rocks;
using namespace rocks::texture_graph_editor_test;

namespace {

// 새 그래프의 Output 노드가 내는 에셋이다.
constexpr StringView ExportedPath = "/Game/Textures/TG_Test_Output";

} // namespace

TEST(EditorTextureGraph_ExportCreatesThenUpdates) {
    TextureGraphEditorScene scene("texture-graph-export", "texture-graph-export-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    editor::TextureGraphExportResult result;
    REQUIRE(scene.window->ExportTextures(result));
    CHECK(result.created == 1 && result.updated == 0);
    CHECK(scene.NoticeIs(0, "Textures were exported", "1 created, 0 updated"));
    const Texture2D* texture = scene.FindTexture(ExportedPath);
    REQUIRE(texture != nullptr);
    CHECK(texture->source.format == TextureSourceFormat::RGBA8);
    CHECK(texture->source.sizeX == 1024 && texture->source.sizeY == 1024);
    CHECK(texture->srgb != 0);
    const AssetId id = scene.scene.Entry(ExportedPath)->id;
    const BulkDataRef before = texture->source.bulk;

    // 그래프를 고쳐 다시 내보내면 같은 에셋의 원본만 바뀐다.
    REQUIRE(scene.AddFromMenu("Noise"));
    REQUIRE(scene.Connect(scene.FindNode("Texture.Noise"), "Output",
                          scene.FindNode("Texture.Output"), "Image"));
    REQUIRE(scene.window->ExportTextures(result));
    CHECK(result.created == 0 && result.updated == 1);
    CHECK(scene.scene.Entry(ExportedPath)->id == id);
    texture = scene.FindTexture(ExportedPath);
    REQUIRE(texture != nullptr);
    CHECK(!(texture->source.bulk == before));
    CHECK(scene.Packages().Find(id)->dirty);

    // 되돌리면 앞의 원본이 돌아온다.
    REQUIRE(scene.opened->History().Undo());
    texture = scene.FindTexture(ExportedPath);
    REQUIRE(texture != nullptr);
    CHECK(texture->source.bulk == before);
}

TEST(EditorTextureGraph_ExportKeepsOtherAssets) {
    TextureGraphEditorScene scene("texture-graph-taken", "texture-graph-taken-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    // 같은 이름의 에셋이 텍스처가 아니다.
    REQUIRE(
        scene.registration.Create({.path = ExportedPath, .type = ObjectTypeIdOf<TextureGraph>()}));
    editor::TextureGraphExportResult result;
    CHECK(scene.window->ExportTextures(result).Error() == ErrorCode::AlreadyExists);
    CHECK(result.nameTaken && result.created == 0 && result.updated == 0);
    CHECK(scene.scene.Entry(ExportedPath)->type == ObjectTypeIdOf<TextureGraph>());
    CHECK(scene.NoticeIs(
        0, "Textures could not be exported",
        "An asset that this graph cannot replace already uses the name of an output."));
}

TEST(EditorTextureGraph_LoaderReadsExportedTexture) {
    TextureGraphEditorScene scene("texture-graph-loader", "texture-graph-loader-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    editor::TextureGraphExportResult result;
    REQUIRE(scene.window->ExportTextures(result));
    const AssetId id = scene.scene.Entry(ExportedPath)->id;
    const usize open = scene.Packages().Count();

    editor::TextureAssetLoader loader(scene.allocator, scene.Packages(), 256);
    texturegraph::TextureImage image(scene.allocator);
    REQUIRE(loader.LoadTexture(id, image));
    // 1024에서 한도까지 줄고, 닫혀 있던 패키지는 다시 닫힌다.
    CHECK(image.Width() == 256 && image.Height() == 256);
    CHECK(scene.Packages().Count() == open);
    (void)loader.DropChanged();
    REQUIRE(loader.LoadTexture(id, image));
    CHECK(!loader.DropChanged());

    // 텍스처가 아닌 에셋은 읽지 않는다.
    CHECK(loader.LoadTexture(scene.asset, image).Error() == ErrorCode::NotFound);
}

TEST(EditorTextureGraph_TextureNodeReadsClosedAsset) {
    TextureGraphEditorScene scene("texture-graph-input", "texture-graph-input-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenNew());
    editor::TextureGraphExportResult result;
    REQUIRE(scene.window->ExportTextures(result));
    const AssetId id = scene.scene.Entry(ExportedPath)->id;
    if (scene.Packages().Find(id) != nullptr) {
        REQUIRE(scene.Packages().Close(id));
    }

    // 편집기가 그래프를 읽는 동안 닫힌 텍스처를 잠깐 열었다 닫는다.
    REQUIRE(scene.AddFromMenu("Texture"));
    const Guid node = scene.FindNode("Texture.Texture");
    REQUIRE(scene.SetTexture(node, id) && scene.Settle());
    editor::TextureGraphPreviews& previews = *scene.window->Previews();
    CHECK(previews.Shown() == node);
    CHECK(previews.Problem().kind == texturegraph::TextureGraphProblemKind::None);
    texturegraph::TextureImage image(scene.allocator);
    editor::TextureAssetLoader loader(scene.allocator, scene.Packages(), 0);
    CHECK(loader.LoadTexture(id, image));
    CHECK(scene.Packages().Find(id) == nullptr);

    // 텍스처가 아닌 에셋을 고르면 까닭이 남는다.
    REQUIRE(scene.SetTexture(node, scene.asset) && scene.Settle());
    CHECK(previews.Problem().kind == texturegraph::TextureGraphProblemKind::TextureNotLoaded);
    CHECK(previews.Problem().node == node);
}

} // namespace texture_graph_export_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
