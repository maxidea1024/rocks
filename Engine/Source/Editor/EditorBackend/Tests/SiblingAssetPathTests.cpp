#include "EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>

// 다른 에셋 옆에 만들 새 에셋의 처음 경로 시험이다: 이름의 앞부분, 저장하지 않은 옆 에셋, 쓰는 이름
// 건너뛰기, 쓸 수 없는 이름, 없는 에셋.
#if ROCKS_WITH_EDITOR_DATA

namespace sibling_asset_path_tests_file {

using namespace rocks;
using asset_fixture::EditableAsset;
using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::SuggestSiblingAssetPath;
using editor_session_test::SessionScene;

namespace {

constexpr uint64 RockId = 8401;
constexpr uint64 TakenId = 8402;

bool CreateAt(SessionScene& scene, StringView text, uint64 id) noexcept {
    auto path = ParseLogicalPath(scene.allocator, text);
    return path && scene.session.Packages()
                       .Create(path.Value(), GeneratedType<EditableAsset>::Id(), FixedId(id))
                       .IsOk();
}

} // namespace

TEST(SiblingAssetPath_StartsBesideTheAsset) {
    AssetEnv env;
    SessionScene scene(env, "sibling-path", "sibling-path-engine");
    REQUIRE(env.Ready() && scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(CreateAt(scene, "/Game/Rocks/Rock", RockId));

    String folder(env.allocator);
    String name(env.allocator);
    // 아직 저장하지 않은 에셋은 첫 저장의 경로로 본다.
    REQUIRE(SuggestSiblingAssetPath(scene.session, FixedId(RockId), {.suffix = "_Curve"}, folder,
                                    name));
    CHECK(folder.View() == "/Game/Rocks" && name.View() == "Rock_Curve");

    REQUIRE(CreateAt(scene, "/Game/Rocks/Rock_Curve", TakenId));
    REQUIRE(SuggestSiblingAssetPath(scene.session, FixedId(RockId), {.suffix = "_Curve"}, folder,
                                    name));
    CHECK(folder.View() == "/Game/Rocks" && name.View() == "Rock_Curve1");
    REQUIRE(SuggestSiblingAssetPath(scene.session, FixedId(RockId),
                                    {.stem = "Falloff", .suffix = "_Curve"}, folder, name));
    CHECK(name.View() == "Falloff_Curve");

    REQUIRE(SuggestSiblingAssetPath(scene.session, FixedId(RockId),
                                    {.removedPrefix = "Ro", .prefix = "IK_"}, folder, name));
    CHECK(name.View() == "IK_ck");
    // 앞부분이 다르거나 이름의 전부면 그대로 둔다.
    REQUIRE(SuggestSiblingAssetPath(scene.session, FixedId(RockId),
                                    {.removedPrefix = "SK_", .prefix = "IK_"}, folder, name));
    CHECK(name.View() == "IK_Rock");
    REQUIRE(SuggestSiblingAssetPath(scene.session, FixedId(RockId),
                                    {.removedPrefix = "Rock", .prefix = "IK_"}, folder, name));
    CHECK(name.View() == "IK_Rock");

    CHECK(
        SuggestSiblingAssetPath(scene.session, FixedId(RockId), {.stem = "Bad Name"}, folder, name)
            .Error() == ErrorCode::InvalidArgument);
    CHECK(SuggestSiblingAssetPath(scene.session, AssetId{Guid{1, 2}}, {.suffix = "_Curve"}, folder,
                                  name)
              .Error() == ErrorCode::NotFound);
}

} // namespace sibling_asset_path_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
