#include "ScriptAssetIndexScene.h"
#include "ScriptLevelHooksTestSupport.h"

#include <ScriptLevelHooks/ScriptAssetIndexLookup.h>

// 저작 색인의 편집 모드 에셋 조회 시험이다(Docs/Design/ScriptRuntime/51-EditAssets.ko.md ea-D4):
// 경로(대소문자 무시)·타입·없음·규칙 위반의 답과, 색인이 바뀌면 다음 조회가 새 답인 것을 본다.
using namespace rocks;
using namespace rocks::test::script_level_hooks;
using asset_fixture::EditableAsset;
using asset_fixture::ScriptPack;
using asset_test::FixedId;

namespace script_asset_index_lookup_tests_file {

namespace {

constexpr uint64 PackId = 6101;
constexpr uint64 EditableId = 6102;
constexpr uint64 LaterId = 6103;
constexpr uint64 NowhereId = 6199;

} // namespace

TEST(ScriptAssetIndexLookup_Answers) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    AssetIndexScene scene(env.allocator);
    REQUIRE(scene.Add<ScriptPack>(env, "P1.rasset", PackId));
    REQUIRE(scene.Add<EditableAsset>(env, "P2.rasset", EditableId));
    REQUIRE(scene.Rebuild());
    const ScriptAssetIndexLookup lookup(env.allocator, scene.Index());

    auto pack = lookup.FindByPath("/Game/P1");
    REQUIRE(pack);
    CHECK(pack.Value() == FixedId(PackId));
    auto folded = lookup.FindByPath("/game/p2");
    REQUIRE(folded);
    CHECK(folded.Value() == FixedId(EditableId));
    CHECK(lookup.FindByPath("/Game/Later").Error() == ErrorCode::NotFound);
    CHECK(lookup.FindByPath("Game/P1").Error() == ErrorCode::InvalidArgument);
    CHECK(lookup.FindByPath("").Error() == ErrorCode::InvalidArgument);

    auto type = lookup.AssetType(FixedId(PackId));
    REQUIRE(type);
    CHECK(type.Value() == GeneratedType<ScriptPack>::Id());
    CHECK(lookup.AssetType(FixedId(NowhereId)).Error() == ErrorCode::NotFound);

    // 색인을 빌리므로 나중에 만든 에셋이 바로 보인다.
    REQUIRE(scene.Add<ScriptPack>(env, "Later.rasset", LaterId));
    REQUIRE(scene.Rebuild());
    auto later = lookup.FindByPath("/Game/Later");
    REQUIRE(later);
    CHECK(later.Value() == FixedId(LaterId));
}

} // namespace script_asset_index_lookup_tests_file
