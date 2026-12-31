#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellAssetKinds.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Font/Font.generated.h>
#include <Font/FontFace.generated.h>
#include <Font/FontModule.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TestSupport/Test.h>

// 셸 기본 종류의 새 에셋 만들기 시험이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.12절 13):
// 물리 재질과 마스크, 글꼴을 기본값으로 만들어 저장한다. 같은 경로에 다시 만들면 다른 이름으로
// 만든다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_kind_create_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::AssetKindRegistry;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::ShellAssetEditing;
using editor::ShellAssetKinds;

TEST(ShellAssetKinds_CreatesDefaultAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterPhysicsAssetsTypes(env.modules) && RegisterFontTypes(env.modules));
    SessionScene scene(env, "shell-asset-create-project", "shell-asset-create-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);
    ShellAssetEditing editing(env.allocator, scene.session, levels);
    REQUIRE(editing.Start());
    AssetKindRegistry registry(env.allocator, &env.types);
    ShellAssetKinds kinds(env.allocator);
    REQUIRE(kinds.Register(registry, env.types, &editing));

    struct Case {
        TypeId type;
        StringView path;
    };

    for (const Case& at : {Case{GeneratedType<PhysicalMaterial>::Id(), "/Game/Rubber"},
                           Case{GeneratedType<PhysicalMaterialMask>::Id(), "/Game/RubberMask"},
                           Case{GeneratedType<Font>::Id(), "/Game/Text"}}) {
        CHECK(registry.CanCreate(at.type));
        auto made = registry.Create({.path = at.path, .type = at.type});
        REQUIRE(made);
        const AssetIndexEntry* entry = scene.Entry(at.path);
        REQUIRE(entry != nullptr);
        CHECK(entry->id == made.Value() && entry->type == at.type &&
              entry->importRecord.IsAbsent());

        // 있는 에셋을 덮지 않는다.
        auto again = registry.Create({.path = at.path, .type = at.type});
        CHECK(again && !(again.Value() == made.Value()));
        entry = scene.Entry(at.path);
        CHECK(entry != nullptr && entry->id == made.Value());
    }

    // 글꼴 파일을 가져와야 생기는 FontFace는 종류는 있어도 새로 만들 수 없다.
    CHECK(registry.Find(GeneratedType<FontFace>::Id()) != nullptr &&
          !registry.CanCreate(GeneratedType<FontFace>::Id()));

    // 물리 에셋은 스킨 메시에서 생기므로 새로 만들지 않는다. 전용 편집기가 없어 일반 에셋 창으로
    // 연다.
    const TypeId physics = GeneratedType<PhysicsAsset>::Id();
    const editor::AssetKindDesc* const physicsKind = registry.Find(physics);
    REQUIRE(physicsKind != nullptr);
    CHECK(physicsKind->displayName.SourcePattern() == "Physics Asset" &&
          (physicsKind->categories & AssetCategoryBit(editor::AssetCategory::Physics)) != 0);
    CHECK(!registry.CanCreate(physics) && !registry.CanOpen(physics));
    auto fallback = registry.SetFallbackOpener(editor::AssetOpener::CreateLambda(
        [](AssetId) noexcept { return Result<void>::Success(); }));
    REQUIRE(fallback);
    CHECK(registry.CanOpen(physics) && registry.Open(physics, FixedId(1)));
}

} // namespace shell_asset_kind_create_tests_file

#endif
