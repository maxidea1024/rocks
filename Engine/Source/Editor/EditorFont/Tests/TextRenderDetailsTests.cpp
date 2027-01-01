#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/WorldText/Tests/TextRenderBench.h"
#include "../../Inspector/Private/InspectorSource.h"
#include "../Private/TextRenderDetails.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiCore/VectorImageKey.h>
#include <World/Actor.generated.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/SceneComponent.generated.h>
#include <WorldText/TextRenderActor.generated.h>
#include <WorldText/TextRenderActor.h>

// 월드 글자의 편집기 몫이다(Docs/Design/Font 18.9절): 그릴 수 없는 글꼴의 까닭을 글꼴 칸 아래에
// 보이는 배치와, Actor의 두 아이콘.
namespace text_render_details_tests_file {

using namespace rocks;
using editor::ClassIcons;
using editor::InspectorLayoutBuilder;
using text_render_test::TestFonts;
using text_render_test::TextBench;

namespace {

constexpr StringView OnDemandText =
    "On demand fonts are not drawn by text render components. Choose a prebaked font.";
constexpr StringView InvalidText =
    "This font has invalid data and is not drawn. Bake it again in the font editor.";

// Details 보기처럼 배치를 부르고, 행을 다음 배치까지 쥔다.
struct DetailsBench {
    explicit DetailsBench(TextBench& benchIn) noexcept
        : bench(benchIn), rows(benchIn.rig.allocator) {
        auto made = SharedPtr<editor::InspectorRefreshSignal>::TryMake(bench.rig.allocator);
        REQUIRE(made);
        signal = made.Value();
        DetailsBench* self = this;
        signal->request = Delegate<void()>::CreateLambda([self]() noexcept { ++self->refreshes; });
    }

    bool Build(Span<const ObjectHandle> targets) noexcept {
        ObjectRegistry& registry = bench.rig.world->Objects();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto type = registry.AcquireType(access, targets[0]);
        if (!type) {
            return false;
        }

        InspectorLayoutBuilder builder(bench.rig.allocator, type.Value(), targets, registry,
                                       access);
        builder.SetRefreshSignal(WeakPtr<editor::InspectorRefreshSignal>(signal));
        const bool built = static_cast<bool>(editor::LayoutTextRender(builder));
        rows.Clear();
        return built && builder.TakeCustoms(rows) && rows.Size() == 1 && rows[0].inPlace &&
               rows[0].field.View() == "font" && rows[0].row.enabled.Execute();
    }

    bool Build() noexcept {
        const ObjectHandle targets[] = {bench.component};
        return Build(targets);
    }

    StringView Warning() const noexcept {
        return rows[0].row.nameWarning.SourcePattern();
    }

    // 앞서 부른 뒤에 다시 짓기를 부탁한 수다.
    int TakeRefreshes() noexcept {
        const int taken = refreshes;
        refreshes = 0;
        return taken;
    }

    TextBench& bench;
    SharedPtr<editor::InspectorRefreshSignal> signal;
    Array<InspectorLayoutBuilder::Custom> rows;
    int refreshes = 0;
};

} // namespace

// 글꼴을 다 읽었을 때 글이 달라지면 한 번만 다시 짓는다.
TEST(TextRenderDetails_ExplainsFontsThatAreNotDrawn) {
    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor}));
    DetailsBench details(bench);
    REQUIRE(details.Build());
    CHECK(details.Warning().IsEmpty());

    REQUIRE(bench.SetFont(TestFonts::Plain) && bench.Settle());
    CHECK(details.TakeRefreshes() == 0);

    REQUIRE(bench.SetFont(TestFonts::OnDemand));
    // 아직 읽지 않았다.
    CHECK(details.TakeRefreshes() == 0);
    REQUIRE(bench.Settle());
    CHECK(details.TakeRefreshes() == 1);
    REQUIRE(details.Build());
    CHECK(details.Warning() == OnDemandText);

    // 값만 바꾸면 그대로다.
    REQUIRE(bench.SetText("BA") && bench.Settle());
    CHECK(details.TakeRefreshes() == 0);

    // 바꾼 글꼴을 읽는 동안은 까닭을 모른다.
    REQUIRE(bench.SetFont(TestFonts::Broken));
    CHECK(details.TakeRefreshes() == 1);
    REQUIRE(details.Build());
    CHECK(details.Warning().IsEmpty());
    REQUIRE(bench.Settle());
    CHECK(details.TakeRefreshes() == 1);
    REQUIRE(details.Build());
    CHECK(details.Warning() == InvalidText);

    REQUIRE(bench.SetFont(0));
    CHECK(details.TakeRefreshes() == 1);
    REQUIRE(details.Build());
    CHECK(details.Warning().IsEmpty());
}

// 여럿을 골랐으면 하나만 그릴 수 없어도 보인다.
TEST(TextRenderDetails_ExplainsAnyOfTheSelection) {
    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor}));
    auto added = bench.rig.world->AddComponent<TextRenderComponent>(bench.actor);
    REQUIRE(added);
    const ObjectHandle first = bench.component;
    const ObjectHandle targets[] = {first, added.Value()};
    DetailsBench details(bench);
    REQUIRE(bench.SetFont(TestFonts::Broken));
    bench.component = added.Value();
    REQUIRE(bench.SetFont(TestFonts::Plain) && bench.Settle() && details.Build(targets));
    CHECK(details.Warning() == InvalidText);

    REQUIRE(bench.SetFont(TestFonts::OnDemand) && bench.Settle());
    CHECK(details.TakeRefreshes() == 1);
    REQUIRE(details.Build(targets));
    CHECK(details.Warning() == OnDemandText);
}

// 고른 글꼴을 다른 종류로 다시 저장해도 글이 따라온다.
TEST(TextRenderDetails_FollowsASavedFont) {
    // Plain 자리에 OnDemand 글꼴을 다시 저장한 판이다.
    TestFonts changed;
    REQUIRE(changed.ready);
    changed.EditFont().cacheType = FontCacheType::OnDemand;
    const Array<font_test::CookedAsset> cooked = changed.Cook();
    font_test::SavedFonts saved;
    REQUIRE(saved.Cook(cooked.View()));

    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor, .refreshable = true}));
    DetailsBench details(bench);
    REQUIRE(bench.SetFont(TestFonts::Plain) && bench.Settle() && details.Build());
    CHECK(details.Warning().IsEmpty());
    REQUIRE(bench.assets.Refresh(saved, TestFonts::Plain));
    REQUIRE(bench.Frame() && bench.Settle());
    CHECK(details.TakeRefreshes() == 1);
    REQUIRE(details.Build());
    CHECK(details.Warning() == OnDemandText);
}

// 등록한 배치는 진짜 세부 보기의 글꼴 행에 까닭을 붙인다. 내리면 붙이지 않는다. 슬롯별 덮개
// 머티리얼 칸은 배치와 상관없이 보이지 않는다.
TEST(TextRenderDetails_RegisteredLayoutWarnsInItsRow) {
    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor}));
    REQUIRE(bench.SetFont(TestFonts::OnDemand) && bench.Settle());
    SystemAllocator& allocator = bench.rig.allocator;
    editor::WorldDocument document(allocator, *bench.rig.world);
    REQUIRE(document.Start());
    editor::InspectorClassLayouts layouts(allocator);
    REQUIRE(editor::RegisterTextRenderLayout(layouts));
    const ObjectHandle targets[] = {bench.component};
    editor::InspectorSource source(allocator);
    source.SetClassLayouts(&layouts);
    const auto warning = [&](ui::PropertyGridItem& item) noexcept {
        const uint64 row = source.FindKey("TextRenderComponent/Text/font");
        return row != 0 && source.Describe(row, item);
    };
    {
        REQUIRE(source.SetTargets({.document = &document, .objects = targets}));
        ui::PropertyGridItem item;
        REQUIRE(warning(item));
        CHECK(item.nameWarning.text.SourcePattern() == OnDemandText);
        CHECK(!item.nameWarningIsError);
        CHECK(source.FindKey("TextRenderComponent/Rendering/overlayMaterial") != 0);
        CHECK(source.FindKey("TextRenderComponent/Rendering/materialSlotsOverlayMaterial") == 0);
    }

    CHECK(layouts.UnregisterOwner(editor::TextRenderLayoutOwner) == 1);
    REQUIRE(source.SetTargets({.document = &document, .objects = targets}));
    ui::PropertyGridItem item;
    REQUIRE(warning(item));
    CHECK(item.nameWarning.text.IsEmpty());
    REQUIRE(source.SetTargets({}));
}

// 보기가 행을 놓으면 알림도 끊긴다.
TEST(TextRenderDetails_StopsFollowingWithItsRows) {
    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor}));
    DetailsBench details(bench);
    REQUIRE(details.Build());
    details.rows.Clear();
    REQUIRE(bench.SetFont(TestFonts::OnDemand) && bench.Settle());
    CHECK(details.TakeRefreshes() == 0);
}

// 놓기 목록과 뷰포트의 그림이다.
TEST(TextRenderDetails_ActorHasItsIcons) {
    TextBench bench;
    REQUIRE(bench.Begin({.kind = WorldKind::Editor}));
    for (const TypeId type :
         {ObjectTypeIdOf<TextRenderActor>(), ObjectTypeIdOf<TextRenderComponent>()}) {
        auto icon = ClassIcons::NameOf(bench.rig.types, type);
        REQUIRE(icon);
        CHECK(ClassIcons::KeyOf(icon.Value()) ==
              ui::VectorImageKey::FromPath("ClassIcons/TextRenderActor"));
    }

    auto spawned = bench.rig.world->SpawnActor<TextRenderActor>();
    REQUIRE(spawned);
    auto root = bench.rig.world->With<Actor>(
        spawned.Value(), [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root);
    auto shown =
        bench.rig.world->With<SceneComponent>(root.Value(), [](SceneComponent& component) noexcept {
            return component.DisplayedEditorSprite();
        });
    CHECK(shown && shown.Value() == editor_sprites::TextRenderActor);
}

} // namespace text_render_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
