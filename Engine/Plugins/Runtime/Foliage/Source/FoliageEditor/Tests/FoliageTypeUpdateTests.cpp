// 액터 식생 타입을 고쳤을 때 놓인 액터가 따라오는지의 시험이다(Docs/Design/Foliage 11.10절, 11.14절
// FL3a5).
#include "FoliageModeTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Types/FoliageTypeUpdates.h"

#include <World/Primitives/TriggerSphere.generated.h>
#include <World/Primitives/TriggerSphere.h>

namespace rocks::test::foliage_type_update_tests_file {

namespace {

using namespace rocks::test::foliage_mode_support;
using editor::PackagesChangeCause;

// 붓 하나에 놓이는 수다(π × 100² × 1000 ÷ 1,000,000).
constexpr usize BushCount = 31;

// 상자를 한 번 칠하고 에셋의 기록부를 켠 장면이다.
struct UpdateScene : ModeScene {
    explicit UpdateScene(AssetEnv& env) noexcept : ModeScene(env) {
        REQUIRE(StartAssetEditing() && EnterWithBush() && Press(At(0.0, 0.0)));
        Release(At(0.0, 0.0));
        REQUIRE(Settle() && CountBushes() == BushCount && Document().History().Reset());
    }

    const FoliageToolType& Entry() noexcept {
        const FoliageToolType* const entry = Mode()->Session().Types().Find(FixedId(BushAsset));
        if (entry == nullptr) {
            platform::Fatal("The bush is not listed");
        }

        return *entry;
    }

    usize LevelUndos() noexcept {
        return Document().History().UndoCount();
    }

    usize AssetUndos() noexcept {
        return assetEditing->History().UndoCount();
    }

    usize CountSpheres() noexcept {
        return CountActors<TriggerSphere>();
    }
};

void MakeSphere(FoliageTypeActor& type) noexcept {
    type.actorClass = ClassRef<Actor>::Of<TriggerSphere>();
}

} // namespace

// 클래스를 고치면 다음 프레임에 레벨의 되돌리기 하나로 다시 만든다. 어느 쪽을 되돌려도 다른 쪽은
// 그대로고, 어긋난 수가 보인다.
TEST(FoliageEditor_EditingTheClassRenewsActors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UpdateScene scene(env);
    REQUIRE(scene.EditBush(&MakeSphere) && scene.LevelUndos() == 0);
    REQUIRE(scene.Settle());
    CHECK(scene.CountBushes() == 0 && scene.CountSpheres() == BushCount);
    CHECK(scene.LevelUndos() == 1 && scene.Entry().isActor && scene.Entry().staleActors == 0);
    CHECK(scene.Document().History().NextUndoTitle() == StringView("Update Foliage Actors"));

    REQUIRE(scene.assetEditing->History().Undo() && scene.Settle());
    CHECK(scene.CountSpheres() == BushCount && scene.LevelUndos() == 1);
    CHECK(scene.Entry().staleActors == BushCount);
    REQUIRE(scene.Document().History().Undo() && scene.Settle());
    CHECK(scene.CountBushes() == BushCount && scene.Entry().staleActors == 0);

    REQUIRE(scene.assetEditing->History().Redo() && scene.Settle());
    CHECK(scene.CountBushes() == BushCount && scene.Entry().staleActors == BushCount);
    const AssetId bush = FixedId(BushAsset);
    scene.Mode()->Session().Palette().UpdateActors(Span<const AssetId>(&bush, 1));
    REQUIRE(scene.Settle());
    CHECK(scene.CountSpheres() == BushCount && scene.Entry().staleActors == 0);
}

// 놓는 규칙만 고치면 레벨은 그대로다. 고칠 수 없는 레벨은 나중에도 저절로 고치지 않는다.
TEST(FoliageEditor_OnlyActorValuesTouchTheLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UpdateScene scene(env);
    REQUIRE(scene.EditBush([](FoliageTypeActor& type) noexcept { type.density = 10.0f; }));
    REQUIRE(scene.Settle());
    CHECK(scene.LevelUndos() == 0 && scene.Entry().staleActors == 0);

    scene.block = EditorModeBlock::Tryout;
    REQUIRE(scene.EditBush(&MakeSphere));
    scene.Frame();
    scene.block = EditorModeBlock::None;
    REQUIRE(scene.Settle());
    CHECK(scene.CountBushes() == BushCount && scene.LevelUndos() == 0);
    CHECK(scene.Entry().staleActors == BushCount);
}

// 레벨에서 무엇을 끌고 있으면 끝날 때까지 기다린다.
TEST(FoliageEditor_TypeUpdateWaitsForTheOpenEdit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UpdateScene scene(env);
    editor::TransactionHistory& history = scene.Document().History();
    const auto open = history.Begin("Drag");
    REQUIRE(open && scene.EditBush(&MakeSphere));
    scene.Frame();
    CHECK(scene.CountBushes() == BushCount);
    CHECK(history.End(open.Value()));
    REQUIRE(scene.Settle());
    CHECK(scene.CountSpheres() == BushCount && scene.LevelUndos() == 1);
}

// 메시만 그리게 하면 클래스의 메시를 다시 뽑아 에셋에 한 번 적고 Actor를 지운다. 적은 것이 다시
// 고친 것으로 돌아오지 않는다.
TEST(FoliageEditor_StaticMeshOnlyStoresPiecesOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UpdateScene scene(env);
    // 상자에는 메시가 없으므로 뽑으면 빈 목록이다.
    ObjectRegistry& assets = scene.level.base.session.Packages().Registry();
    REQUIRE(scene.EditBush([&](FoliageTypeActor& type) noexcept {
        type.staticMeshOnly = true;
        CHECK(assets.AddElement(assets.OwnerAccess(), scene.Bush(), type.pieces));
    }));
    REQUIRE(scene.Settle() && scene.Settle());
    CHECK(scene.AssetUndos() == 2 && scene.LevelUndos() == 1);
    CHECK(scene.assetEditing->History().NextUndoTitle() == StringView("Update Foliage Meshes"));
    CHECK(scene.CountBushes() == 0 && scene.Entry().staleActors == 0);

    // 되돌린 것은 다시 뽑지 않는다.
    REQUIRE(scene.assetEditing->History().Undo() && scene.Settle());
    CHECK(scene.AssetUndos() == 1);
}

// 되돌린 것과 까닭을 모르는 것은 모으지 않는다.
TEST(FoliageEditor_TypeUpdatesFollowUserEditsOnly) {
    FoliageTypeUpdates updates;
    const AssetId type = FixedId(BushAsset);
    const Span<const AssetId> changed(&type, 1);
    updates.Note(changed, PackagesChangeCause::Unknown);
    updates.Note(changed, PackagesChangeCause::Restored);
    CHECK(!updates.HasWork());
    updates.Note(changed, PackagesChangeCause::Edited);
    updates.Note({}, PackagesChangeCause::Restored);
    CHECK(updates.HasWork());
    updates.Note(changed, PackagesChangeCause::Restored);
    CHECK(!updates.HasWork());
}

// 놓인 식생을 보통 Actor로 빼고 다시 넣는다.
TEST(FoliageEditor_PaletteExcludesAndIncludesActors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    UpdateScene scene(env);
    const AssetId bush = FixedId(BushAsset);
    const Span<const AssetId> only(&bush, 1);
    FoliagePaletteActions& palette = scene.Mode()->Session().Palette();
    palette.ExcludeActors(only);
    REQUIRE(scene.Settle());
    CHECK(scene.Entry().placed == 0 && scene.CountBushes() == BushCount);
    palette.IncludeActors(only);
    REQUIRE(scene.Settle());
    CHECK(scene.Entry().placed == BushCount && scene.CountBushes() == BushCount);
    CHECK(scene.LevelUndos() == 2 && scene.Entry().staleActors == 0);
    // 더 넣을 것이 없으면 기록하지 않는다.
    palette.IncludeActors(only);
    CHECK(scene.LevelUndos() == 2);
}

} // namespace rocks::test::foliage_type_update_tests_file
#endif
