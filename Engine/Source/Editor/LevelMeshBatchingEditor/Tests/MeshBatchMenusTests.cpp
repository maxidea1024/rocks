#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

// 레벨 메시 묶기 메뉴의 줄과 알림 글 시험이다(Docs/Design/RocksStrata 58.6절). 글자 모양은 보지
// 않는다.
#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshBatchMenus.h"
#include "../Private/MeshBatchNotice.h"
#include "MeshBatchCommandsTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/TextContext.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

using namespace rocks;

namespace mesh_batch_menus_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::MeshBatchOffReason;
using editor::MeshBatchSummary;
using editor_level_session_test::OtherLevelId;
using mesh_batch_test::BatchPath;
using mesh_batch_test::CommandScene;
using ui::NotificationCompletionState;

namespace {

constexpr float MenuGlyphAdvance = 7.0f;
constexpr Vec2 MenuArea{800.0f, 600.0f};

// byte마다 폭이 같은 시험 셰이퍼다.
class MenuTestShaper final : public ui::TextShaper {
public:
    explicit MenuTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return ShapePlain(label, text.SourcePattern(), size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            if (auto added = clusters.TryPushBack({.byteEnd = i + 1, .advance = MenuGlyphAdvance});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

struct ExpectedRow {
    StringView text;
    bool enabled = true;
};

// 메뉴 하나를 채워 줄을 본다. 메뉴 문맥은 화면에 붙은 요소에서만 만들 수 있어 Application을 둔다.
struct MenuProbe {
    explicit MenuProbe(CommandScene& scene) noexcept
        : allocator(scene.jobs.env.allocator), scene(scene), app(allocator) {
        auto made = SharedPtr<MenuTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!made || !overlay || !scene.ready) {
            return;
        }

        shaper = made.Value();
        root = overlay.Value();
        if (!root->TryAddSlot(scene.owner, 0)) {
            return;
        }

        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.BeginFrame();
        ready = app.UpdatePaintCache(ui::Geometry::Root(MenuArea, {}), 1).IsOk();
    }

    // fill이 문맥이 없다고 거절하는지다.
    template <class Fill>
    bool NeedsContext(Fill&& fill) noexcept {
        auto context = ui::MenuContext::ForElement(allocator, *root, shaper, *scene.owner);
        if (!context) {
            return false;
        }

        ui::MenuBuilder menu(context.Value(), scene.owner.Get());
        const Result<void> filled = fill(menu, editor::MenuFillContext());
        return !filled && filled.Error() == ErrorCode::NotFound;
    }

    // fill이 채운 줄이 rows와 같은지다.
    template <class Fill>
    bool Shows(Fill&& fill, std::initializer_list<ExpectedRow> rows) noexcept {
        auto context = ui::MenuContext::ForElement(allocator, *root, shaper, *scene.owner);
        if (!context) {
            return false;
        }

        ui::MenuBuilder menu(context.Value(), scene.owner.Get());
        if (!fill(menu)) {
            return false;
        }

        auto made = menu.MakePanel();
        if (!made) {
            return false;
        }

        const ExpectedRow* expected = rows.begin();
        bool same = true;
        for (usize index = 0; index < made.Value()->ChildCount(); ++index) {
            const auto* row = ui::ElementCast<ui::MenuRow>(made.Value()->ChildAt(index));
            if (row == nullptr) {
                continue;
            }

            same = same && expected != rows.end() && row->LabelText() == expected->text &&
                   row->IsEnabled() == expected->enabled;
            expected += expected != rows.end() ? 1 : 0;
        }

        return same && expected == rows.end();
    }

    Allocator& allocator;
    CommandScene& scene;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> root;
    bool ready = false;
};

bool ShowsAs(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

bool IsNotice(const MeshBatchSummary& summary, StringView text, StringView subText,
              NotificationCompletionState state) noexcept {
    SystemAllocator allocator;
    const ui::NotificationInfo info = editor::MakeMeshBatchNotice(allocator, summary);
    const bool sub = subText.IsEmpty() ? info.subText.IsEmpty() : ShowsAs(info.subText, subText);
    return ShowsAs(info.text, text) && sub && info.defaultState == state;
}

} // namespace

TEST(MeshBatchMenus_AssetRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    MenuProbe probe(scene);
    REQUIRE((scene.ready && probe.ready));
    AssetId picked[] = {FixedId(OtherLevelId)};
    editor::AssetContextMenuContext selected;
    selected.assets = picked;
    selected.owner = scene.owner;
    editor::MenuFillContext context;
    REQUIRE(context.Add(selected));
    const auto level = [&](ui::MenuBuilder& menu) noexcept {
        return editor::FillLevelMeshBatchMenu(scene.commands, menu, context).IsOk();
    };
    const auto prefab = [&](ui::MenuBuilder& menu) noexcept {
        return editor::FillPrefabMeshBatchMenu(scene.commands, menu, context).IsOk();
    };
    CHECK(probe.Shows(level, {{"Create Mesh Batch..."}, {"Update Mesh Batches", false}}));
    CHECK(probe.Shows(prefab, {}));

    scene.Create();
    CHECK(probe.Shows(level, {{"Create Mesh Batch..."}, {"Update Mesh Batches"}}));
    picked[0] = scene.IdOf(BatchPath);
    CHECK(probe.Shows(prefab, {{"Rebuild Mesh Batch"}}));
    scene.tryout.running = true;
    CHECK((probe.Shows(prefab, {}) && probe.Shows(level, {})));

    // 에셋 문맥이 없으면 오류다.
    CHECK(probe.NeedsContext(
        [&](ui::MenuBuilder& menu, const editor::MenuFillContext& empty) noexcept {
            return editor::FillLevelMeshBatchMenu(scene.commands, menu, empty);
        }));
    CHECK(probe.NeedsContext(
        [&](ui::MenuBuilder& menu, const editor::MenuFillContext& empty) noexcept {
            return editor::FillPrefabMeshBatchMenu(scene.commands, menu, empty);
        }));
}

TEST(MeshBatchMenus_ActorRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    MenuProbe probe(scene);
    REQUIRE((scene.ready && probe.ready && scene.jobs.OpenMain()));
    const auto actors = [&](ui::MenuBuilder& menu) noexcept {
        return editor::FillActorMeshBatchMenu(scene.commands, menu).IsOk();
    };
    CHECK(probe.Shows(actors, {}));
    const ObjectHandle batch[] = {scene.PlaceBatchActor()};
    REQUIRE((!batch[0].IsNull() && scene.Select(batch)));
    CHECK(probe.Shows(actors, {{"Rebuild Mesh Batch"}}));
    scene.tryout.running = true;
    CHECK(probe.Shows(actors, {}));
}

// 메뉴가 아직 없어도 묶음을 더하고, 소유자를 놓으면 빠진다.
TEST(MeshBatchMenus_RegisterInFourMenus) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    editor::MenuRegistry menus(env.allocator);
    auto owner = editor::RegisterMeshBatchMenus(menus, scene.commands, {});
    REQUIRE(owner);
    auto shell = menus.CreateOwner("Test Menus");
    REQUIRE(shell);
    const StringView names[] = {"AssetBrowser.AssetContextMenu.LevelAsset",
                                "AssetBrowser.AssetContextMenu.PrefabAsset",
                                editor::OutlinerContextMenuName, editor::ShellBuildMenuName};
    const auto hasSection = [&](StringView menu) noexcept {
        Array<editor::MenuOutlineItem> outline(env.allocator);
        bool found = false;
        CHECK(menus.Outline(menu, outline));
        for (const editor::MenuOutlineItem& item : outline) {
            found = found || (item.kind == editor::MenuOutlineKind::Section &&
                              item.name == editor::MeshBatchMenuSection);
        }

        return found;
    };
    for (const StringView name : names) {
        REQUIRE(menus.RegisterMenu(shell.Value(), name));
        CHECK(hasSection(name));
    }

    owner.Value().Reset();
    for (const StringView name : names) {
        CHECK(!hasSection(name));
    }
}

// 꺼진 까닭마다 툴팁이 다르다.
TEST(MeshBatchMenus_BuildToolTips) {
    CHECK(ShowsAs(editor::MeshBatchUpdateToolTip(MeshBatchOffReason::NoLevel),
                  "Open a level to update its mesh batches."));
    CHECK(ShowsAs(editor::MeshBatchUpdateToolTip(MeshBatchOffReason::Tryout),
                  "Stop the Tryout to update mesh batches."));
    CHECK(ShowsAs(editor::MeshBatchUpdateToolTip(MeshBatchOffReason::ReadOnlyLevel),
                  "The open level is read-only, so its mesh batches cannot be saved."));
    CHECK(ShowsAs(editor::MeshBatchUpdateToolTip(MeshBatchOffReason::None),
                  "Updates the mesh batches that the open level uses, if their source levels "
                  "changed."));
}

TEST(MeshBatchNotice_SaysWhatHappened) {
    SystemAllocator allocator;
    MeshBatchSummary summary(allocator);
    CHECK(IsNotice(summary, "There are no mesh batches to update", {},
                   NotificationCompletionState::Success));
    summary.upToDate = 2;
    CHECK(IsNotice(summary, "The mesh batches are already up to date", {},
                   NotificationCompletionState::Success));
    CHECK(!editor::IsMeshBatchLogWorthReading(summary));
    summary.updated = 1;
    summary.leftOut = 1;
    CHECK(IsNotice(summary, "1 mesh batch updated", "1 mesh component was left out",
                   NotificationCompletionState::Success));
    CHECK(editor::IsMeshBatchLogWorthReading(summary));
    summary.updated = 3;
    summary.leftOut = 4;
    CHECK(IsNotice(summary, "3 mesh batches updated", "4 mesh components were left out",
                   NotificationCompletionState::Success));
    REQUIRE(summary.created.TryAssign("Other_Batch"));
    CHECK(IsNotice(summary, "Created the mesh batch Other_Batch", "4 mesh components were left out",
                   NotificationCompletionState::Success));
    summary.cancelled = true;
    CHECK(IsNotice(summary, "The mesh batch update was cancelled", "3 mesh batches updated",
                   NotificationCompletionState::None));
}

TEST(MeshBatchNotice_SaysWhyItFailed) {
    SystemAllocator allocator;
    MeshBatchSummary empty(allocator);
    empty.AddFailure("Main_Batch", ErrorCode::InvalidArgument, AssetDiagnosticCode::None, true);
    CHECK(IsNotice(empty, "Main_Batch could not be batched",
                   "The level has no static meshes that can be batched",
                   NotificationCompletionState::Fail));
    // 다음 실패는 수만 센다.
    empty.AddFailure("Late", ErrorCode::NotFound);
    CHECK(IsNotice(empty, "2 mesh batches could not be made",
                   "Main_Batch: The level has no static meshes that can be batched",
                   NotificationCompletionState::Fail));
    CHECK(editor::IsMeshBatchLogWorthReading(empty));

    MeshBatchSummary busy(allocator);
    busy.AddFailure("Rocks", ErrorCode::Busy);
    CHECK(IsNotice(busy, "Rocks could not be batched", "It has unsaved changes or is being written",
                   NotificationCompletionState::Fail));

    MeshBatchSummary taken(allocator);
    taken.AddFailure("Rocks", ErrorCode::AlreadyExists, AssetDiagnosticCode::DuplicatePath);
    CHECK(IsNotice(taken, "Rocks could not be batched", "An asset with this name already exists",
                   NotificationCompletionState::Fail));

    MeshBatchSummary other(allocator);
    other.AddFailure(StringView(), ErrorCode::NotFound);
    CHECK(IsNotice(other, "The mesh batch could not be made", "NotFound",
                   NotificationCompletionState::Fail));
}

} // namespace mesh_batch_menus_tests_file

#endif
