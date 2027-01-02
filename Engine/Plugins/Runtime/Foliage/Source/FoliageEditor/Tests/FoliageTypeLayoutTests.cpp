// 에셋 창에 보이는 식생 타입의 세부 정보와, 액터 타입의 메시를 다시 뽑는 줄의 시험이다
// (Docs/Design/Foliage 11.12절 FL3a7b).
#include "FoliageDetailsTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Details/FoliagePieceChecks.h"
#include "../Private/Details/FoliagePieceRow.h"

#include <Base/InitializerList.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <ToolElements/Controls/ActionButton.h>

namespace rocks::test::foliage_type_layout_tests_file {

namespace {

using namespace rocks::test::foliage_details_support;

const AssetId Bush = FixedId(BushAsset);
constexpr StringView OakPath = "/Game/Trees/Oak";
constexpr StringView GrassPath = "/Game/Foliage/Grass";
constexpr StringView UpdateTitle = "Update Foliage Meshes";

// 셸의 에셋 창처럼 클래스 배치만 쓰는 보기를 함께 연 장면이다.
struct AssetWindowScene : DetailsScene {
    explicit AssetWindowScene(AssetEnv& env) noexcept
        : DetailsScene(env), windowEditing(env.allocator) {
    }

    ~AssetWindowScene() {
        CloseWindow();
    }

    bool OpenWindow(Span<const AssetId> types) noexcept {
        CloseWindow();
        auto made =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!made || !windowEditing.Start(*assetEditing) ||
            !made.Value()->Initialize({.editors = &editors,
                                       .viewId = "FoliageAssetWindow",
                                       .layouts = &classLayouts,
                                       .notifications = &notifications})) {
            return false;
        }

        window = made.Value();
        window->SetAssetContext({.assets = &level.base.session});
        auto entries = windowEditing.Find(types);
        return entries && windowEditing.Show(Move(entries.Value())) &&
               view->Parent()->TryAddChild(window) &&
               window->SetTargets({.document = &windowEditing.Document(),
                                   .commands = &windowEditing.Commands(),
                                   .objects = windowEditing.Objects()}) &&
               UpdateWindow();
    }

    void CloseWindow() noexcept {
        if (window) {
            CHECK(window->SetTargets({}));
            CHECK(window->Parent()->RemoveChild(*window));
            window = {};
        }

        windowEditing.Stop();
    }

    // 프레임을 돌리고 두 보기를 맞춘다. 본 결과로 다시 지은 줄은 다음 차례에 놓인다.
    bool UpdateWindow() noexcept {
        bool isShown = true;
        for (int32 pass = 0; pass < 2; ++pass) {
            Frame();
            window->FlushPending();
            isShown = isShown && Show();
        }

        return isShown;
    }

    // 짝이 맞지 않는 메시 하나를 type에 적는다. 상자에는 메시가 없다.
    bool AddWrongPiece(const AssetId& type = FixedId(BushAsset)) noexcept {
        ObjectRegistry& assets = level.base.session.Packages().Registry();
        return EditActorType(type, [&](FoliageTypeActor& value) noexcept {
            CHECK(assets.AddElement(assets.OwnerAccess(), OpenedAsset(type), value.pieces));
        });
    }

    // Bush가 메시만 그리게 하고, 그때 뽑는 것까지 끝낸다.
    bool DrawMeshesOnly() noexcept {
        return EditBush([](FoliageTypeActor& type) noexcept { type.staticMeshOnly = true; }) &&
               Settle() && assetEditing->History().Reset();
    }

    FoliageTypeEditing windowEditing;
    SharedPtr<editor::InspectorView> window;
};

// 이름이나 persistId의 끝이 name인 행이다. 없으면 0이다.
uint64 FindRow(ui::PropertyGridSource& rows, StringView name, uint64 parent = 0) noexcept {
    const uint32 count = parent == 0 ? rows.RootCount() : rows.ChildCount(parent);
    for (uint32 index = 0; index < count; ++index) {
        const uint64 key = parent == 0 ? rows.RootKey(index) : rows.ChildKey(parent, index);
        ui::PropertyGridItem item;
        if (rows.Describe(key, item) &&
            (item.internalName == name || item.persistId.EndsWith(name))) {
            return key;
        }

        if (const uint64 found = FindRow(rows, name, key); found != 0) {
            return found;
        }
    }

    return 0;
}

// 보기의 `Foliage Meshes` 줄이다.
struct PiecesRow {
    explicit PiecesRow(editor::InspectorView& from) noexcept : view(from) {
        key = FindRow(view.Grid()->Source(), FoliageTypeLayouts::PiecesRowTag);
        if (key != 0) {
            CHECK(view.Grid()->Source().Describe(key, item));
        }
    }

    bool IsShown() const noexcept {
        return key != 0;
    }

    bool HasWarning() const noexcept {
        return item.nameWarning.text.IsValid();
    }

    bool Says(StringView text) noexcept {
        return FindPart<ui::TextLabel>(view.Grid(), [text](const ui::TextLabel& label) {
                   return label.GetText() == text;
               }) != nullptr;
    }

    // Update 단추를 누른다. 꺼져 있거나 없으면 거짓이다.
    bool PressUpdate() noexcept {
        auto* const button = FindPart<ui::ActionButton>(
            view.Grid(), [](const ui::ActionButton& each) { return each.GetText() == "Update"; });
        if (button == nullptr || !item.enabled) {
            return false;
        }

        PressKey(*button);
        return true;
    }

    editor::InspectorView& view;
    uint64 key = 0;
    ui::PropertyGridItem item;
};

} // namespace

// 에셋 창의 묶음은 UE의 차례다. 다시 적용하는 값과 손으로 고치지 않는 값은 없다.
TEST(FoliageEditor_AssetWindowSortsTheDetails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetWindowScene scene(env);
    REQUIRE(scene.Start() && scene.OpenWindow(Span<const AssetId>(&Bush, 1)));
    const auto matches = [&scene](Span<const StringView> categories) noexcept {
        ui::PropertyGridSource& rows = scene.window->Grid()->Source();
        bool isSame = rows.RootCount() == categories.Size();
        for (uint32 index = 0; isSame && index < categories.Size(); ++index) {
            ui::PropertyGridItem item;
            isSame = rows.Describe(rows.RootKey(index), item) &&
                     item.displayName.text.SourcePattern() == categories[index];
        }

        return isSame;
    };
    const auto has = [&scene](StringView field) noexcept {
        return FindRow(scene.window->Grid()->Source(), field) != 0;
    };
    constexpr StringView ActorCategories[] = {
        "Actor",           "Painting",  "Placement", "Instance Settings", "Scalability",
        "Virtual Texture", "Collision", "Physics",   "Procedural"};
    CHECK(matches(ActorCategories));
    CHECK(has("actorClass") && has("density") && has("scaleX") && !has("scaleY"));
    CHECK(has("objectType") && has("physMaterialOverride") && has("walkableSlope"));
    for (const StringView hidden :
         {"densityAdjustmentFactor", "reapplyDensity", "pieces", "pieceMaterials",
          "simulatePhysics", "massScale", "dofMode", "notifyRigidBodyCollision"}) {
        CHECK(!has(hidden));
    }

    CHECK(!PiecesRow(*scene.window).IsShown());
    const AssetId grass = scene.MakeAsset(GrassPath, GeneratedType<FoliageTypeStaticMesh>::Id());
    REQUIRE(scene.OpenWindow(Span<const AssetId>(&grass, 1)));
    constexpr StringView MeshCategories[] = {
        "Mesh",      "Painting", "Placement", "Instance Settings", "Scalability", "Virtual Texture",
        "Collision", "Physics",  "Procedural"};
    CHECK(matches(MeshCategories));
    CHECK(has("mesh") && !has("densityAdjustmentFactor") && !has("reapplyDensity"));
}

// 메시만 그리는 타입에는 메시의 수가 보이고, 클래스와 다르면 경고가 있다. Update는 에셋의 되돌리기
// 하나고, 되돌리면 다시 경고한다.
TEST(FoliageEditor_PiecesRowUpdatesStaleMeshes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetWindowScene scene(env);
    REQUIRE(scene.Start() && scene.OpenWindow(Span<const AssetId>(&Bush, 1)));
    REQUIRE(scene.DrawMeshesOnly() && scene.UpdateWindow());
    PiecesRow fresh(*scene.window);
    CHECK(fresh.IsShown() && !fresh.HasWarning() && fresh.item.enabled);
    CHECK(fresh.Says("0 static meshes"));
    // 다르지 않으면 기록하지 않는다.
    CHECK(fresh.PressUpdate() && scene.AssetUndos() == 0);

    REQUIRE(scene.AddWrongPiece() && scene.UpdateWindow());
    PiecesRow stale(*scene.window);
    CHECK(stale.HasWarning() && stale.Says("1 static mesh"));
    REQUIRE(stale.PressUpdate() && scene.UpdateWindow());
    CHECK(scene.AssetUndos() == 2 && scene.LevelUndos() == 0);
    CHECK(scene.assetEditing->History().NextUndoTitle() == UpdateTitle);
    PiecesRow updated(*scene.window);
    CHECK(!updated.HasWarning() && updated.Says("0 static meshes"));

    REQUIRE(scene.assetEditing->History().Undo() && scene.UpdateWindow());
    PiecesRow undone(*scene.window);
    CHECK(undone.HasWarning() && undone.Says("1 static mesh"));

    REQUIRE(scene.EditBush([](FoliageTypeActor& type) noexcept { type.staticMeshOnly = false; }));
    REQUIRE(scene.UpdateWindow());
    CHECK(!PiecesRow(*scene.window).IsShown());
}

// 여러 타입은 다른 것 모두를 되돌리기 하나로 고친다. 패널에도 줄이 있고, 다시 적용하는 도구에서는
// 없다.
TEST(FoliageEditor_PiecesRowUpdatesSeveralTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetWindowScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    REQUIRE(scene.DrawMeshesOnly() && scene.AddWrongPiece());
    const auto countPieces = [](const FoliageType& type) noexcept {
        return static_cast<const FoliageTypeActor&>(type).pieces.Size();
    };
    REQUIRE(scene.OpenWindow(Span<const AssetId>({Bush, oak})));
    PiecesRow row(*scene.window);
    CHECK(row.IsShown() && row.HasWarning());
    REQUIRE(row.PressUpdate() && scene.UpdateWindow());
    CHECK(scene.Of(Bush, countPieces) == 0 && scene.AssetUndos() == 2);
    CHECK(!PiecesRow(*scene.window).HasWarning());
    scene.CloseWindow();

    REQUIRE(scene.ChooseOnly(Span<const AssetId>(&Bush, 1)));
    CHECK(PiecesRow(*scene.Details().Inspector()).IsShown());
    scene.Mode()->SetTool(FoliageToolKind::Reapply);
    REQUIRE(scene.Update());
    CHECK(!PiecesRow(*scene.Details().Inspector()).IsShown());
}

// 줄이 이미 보일 때 새로 켠 타입도 줄에 들고, 끈 타입은 빠진다.
TEST(FoliageEditor_PiecesRowFollowsEveryChosenType) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetWindowScene scene(env);
    REQUIRE(scene.Start());
    const AssetId oak = scene.AddType(OakPath);
    REQUIRE(scene.DrawMeshesOnly() && scene.OpenWindow(Span<const AssetId>({Bush, oak})));
    PiecesRow one(*scene.window);
    CHECK(one.IsShown() && !one.HasWarning() && one.Says("0 static meshes"));

    const auto setMeshOnly = [&scene, &oak](bool isOn) noexcept {
        return scene.EditActorType(oak, [isOn](FoliageTypeActor& type) noexcept {
            type.actorClass = ClassRef<Actor>::Of<TriggerBox>();
            type.staticMeshOnly = isOn;
        });
    };
    REQUIRE(setMeshOnly(true) && scene.UpdateWindow());
    REQUIRE(scene.AddWrongPiece(oak) && scene.UpdateWindow());
    PiecesRow both(*scene.window);
    CHECK(both.HasWarning() && both.Says("1 static mesh"));
    REQUIRE(both.PressUpdate() && scene.UpdateWindow());
    CHECK(PiecesRow(*scene.window).Says("0 static meshes"));

    REQUIRE(scene.AddWrongPiece(oak) && scene.UpdateWindow());
    REQUIRE(setMeshOnly(false) && scene.UpdateWindow());
    PiecesRow left(*scene.window);
    CHECK(left.IsShown() && !left.HasWarning() && left.Says("0 static meshes"));
}

// 열린 레벨이 없거나 Tryout 중이면 다른지 알 수 없어 경고가 없고 단추가 꺼진다. 메시의 수는
// 그동안에도 맞는다. 다시 열거나 Tryout이 끝나면 본다.
TEST(FoliageEditor_PiecesRowNeedsALevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetWindowScene scene(env);
    REQUIRE(scene.Start() && scene.DrawMeshesOnly() && scene.AddWrongPiece());
    REQUIRE(scene.OpenWindow(Span<const AssetId>(&Bush, 1)));
    CHECK(PiecesRow(*scene.window).HasWarning());
    REQUIRE(scene.modes.Activate(editor::SelectionModeId) && scene.level.levels->Close(true));
    scene.window->FlushPending();
    PiecesRow closed(*scene.window);
    CHECK(closed.IsShown() && !closed.HasWarning() && !closed.item.enabled);
    CHECK(scene.service.UpdatePieces(Span<const AssetId>(&Bush, 1)).Error() == ErrorCode::NotReady);
    const auto says = [&scene](StringView text) noexcept {
        // 첫 번째가 달라진 수를 읽고 두 번째가 줄을 다시 짓는다. 새 줄은 화면을 배치할 때 놓인다.
        scene.window->FlushPending();
        scene.window->FlushPending();
        return scene.Show() && PiecesRow(*scene.window).Says(text);
    };
    // 레벨을 닫으면 에셋의 되돌리기 기록도 비므로, 손으로 지우고 다시 넣는다.
    CHECK(says("1 static mesh"));
    ObjectRegistry& assets = scene.level.base.session.Packages().Registry();
    REQUIRE(scene.EditBush([&](FoliageTypeActor& type) noexcept {
        CHECK(assets.ClearElements(assets.OwnerAccess(), scene.Bush(), type.pieces));
    }));
    CHECK(says("0 static meshes") && scene.AddWrongPiece());

    REQUIRE(scene.level.levels->Open(FixedId(editor_level_session_test::MainLevelId)));
    REQUIRE(scene.UpdateWindow());
    PiecesRow opened(*scene.window);
    CHECK(opened.HasWarning() && opened.item.enabled);

    scene.worldServices.Suspend();
    scene.window->FlushPending();
    PiecesRow trying(*scene.window);
    CHECK(trying.IsShown() && !trying.HasWarning() && !trying.item.enabled);
    CHECK(scene.service.UpdatePieces(Span<const AssetId>(&Bush, 1)).Error() == ErrorCode::NotReady);
    REQUIRE(scene.UpdateWindow());
    PiecesRow resumed(*scene.window);
    CHECK(resumed.HasWarning() && resumed.item.enabled);
}

// 등록을 놓은 뒤에 남은 줄은 아무 일도 하지 않는다.
TEST(FoliageEditor_PiecesRowOutlivesTheLayouts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetWindowScene scene(env);
    REQUIRE(scene.Start() && scene.DrawMeshesOnly() && scene.AddWrongPiece());
    REQUIRE(scene.OpenWindow(Span<const AssetId>(&Bush, 1)));
    PiecesRow row(*scene.window);
    REQUIRE(row.HasWarning() && scene.AssetUndos() == 1);
    scene.typeLayouts.Release();
    scene.typeLayouts.Release();
    CHECK(row.PressUpdate() && scene.AssetUndos() == 1);
    CHECK(scene.typeLayouts.Register(scene.classLayouts, scene.service, scene.notifications));
    CHECK(scene.typeLayouts.Register(scene.classLayouts, scene.service, scene.notifications)
              .Error() == ErrorCode::AlreadyExists);
}

// 처음 볼 때와, 고쳤다고 알렸을 때와, 스크립트를 다시 읽었을 때만 견준다. 열린 편집은 기다린다.
TEST(FoliageEditor_PieceChecksRunWhenNeeded) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetWindowScene scene(env);
    REQUIRE(scene.Start() && scene.DrawMeshesOnly());
    auto row = SharedPtr<FoliagePieceRow>::TryMake(env.allocator);
    REQUIRE(row && row.Value()->types.TryPushBack(Bush));
    editor::TransactionHistory& history = scene.assetEditing->History();
    FoliagePieceChecks checks;
    REQUIRE(checks.Follow(row.Value()));
    const auto run = [&](uint32 reloads) noexcept {
        checks.Run({.world = scene.Current(),
                    .packages = &scene.level.base.session.Packages(),
                    .assetHistory = &history,
                    .scripts = {.reloads = reloads}});
        return checks.IsStale(Bush);
    };
    CHECK(!run(0) && scene.AddWrongPiece());
    CHECK(!run(0) && run(1));
    REQUIRE(history.Undo());
    CHECK(run(1));
    checks.Note(Span<const AssetId>(&Bush, 1));
    const auto open = history.Begin("Drag");
    REQUIRE(open);
    CHECK(run(1));
    REQUIRE(history.End(open.Value()));
    CHECK(!run(1));

    // 보는 줄이 없어지면 잊고, 다시 보이면 새로 견준다.
    REQUIRE(scene.AddWrongPiece());
    row.Value() = {};
    CHECK(!run(1));
    auto again = SharedPtr<FoliagePieceRow>::TryMake(env.allocator);
    REQUIRE(again && again.Value()->types.TryPushBack(Bush) && checks.Follow(again.Value()));
    CHECK(run(1));
}

} // namespace rocks::test::foliage_type_layout_tests_file
#endif
