#include "TextRenderBench.h"

#include <Base/InitializerList.h>
#include <Font/Font.generated.h>
#include <Localization/Loc.h>
#include <WorldText/TextRenderActor.generated.h>
#include <WorldText/TextRenderActor.h>
#include <WorldText/TextRenderHorizontalAlignment.generated.h>
#include <WorldText/TextRenderVerticalAlignment.generated.h>

// 월드 글자 컴포넌트가 글꼴을 읽고, 글을 놓고, 장면에 그리는 시험이다(Docs/Design/Font 18장).
namespace text_render_component_tests_file {

using namespace rocks;
using namespace rocks::text_render_test;

namespace {

const float Infinity = NumericLimits<float>::Max() * 2.0f;

// 높이 16화소인 Plain이 26 cm로 보이는 배율이다.
constexpr double PlainScale = 26.0 / 16.0;

// 글꼴을 읽어 "AB"를 그린 장면이다.
bool StartDrawn(TextBench& bench, const TextBenchOptions& options = {}) noexcept {
    return bench.Begin(options) && bench.SetFont(TestFonts::Plain) && bench.Settle();
}

} // namespace

TEST(TextRenderActor_HoldsATextWithUnrealDefaults) {
    TextBench bench;
    REQUIRE(bench.Begin());
    const auto actor = bench.rig.world->SpawnActor<TextRenderActor>();
    REQUIRE(actor);
    ObjectHandle root;
    REQUIRE(
        bench.rig.world->With<TextRenderActor>(actor.Value(), [&](TextRenderActor& value) noexcept {
            root = value.TextRenderHandle();
            CHECK(value.RootComponent() == root);
        }));
    REQUIRE(
        bench.rig.world->With<TextRenderComponent>(root, [](TextRenderComponent& text) noexcept {
            CHECK(text.GetText().IsIdentical(Loc("WorldText.DefaultText", "Text")));
            CHECK(text.TextFont().IsNull() && text.WorldSize() == 26.0f);
            CHECK(text.HorizontalAlignment() == TextRenderHorizontalAlignment::Left &&
                  text.VerticalAlignment() == TextRenderVerticalAlignment::TextBottom);
            CHECK(text.XScale() == 1.0f && text.YScale() == 1.0f &&
                  text.HorizontalSpacing() == 0.0f && text.VerticalSpacing() == 0.0f &&
                  text.TextColor() == Color(255, 255, 255, 255));
            CHECK(!text.GeneratesOverlapEvents() && text.NumMaterials() == 1);
            CHECK(text.CollisionProfileName() == StringView("NoCollision"));
        }));
}

// 글꼴이 올 때까지 시작을 미루고 그리지 않는다. 온 뒤에는 글자 순서의 구간으로 그린다.
TEST(TextRenderComponent_DrawsOnceItsFontArrives) {
    TextBench bench;
    REQUIRE(bench.Begin() && bench.SetFont(TestFonts::Plain));
    CHECK(bench.Do([](TextRenderComponent& text) noexcept { CHECK(!text.IsReadyToStart()); }));
    REQUIRE(bench.Frame());
    CHECK(!bench.Drawn() && bench.Size() == Vec3d());
    CHECK(bench.changes->adds.IsEmpty());

    REQUIRE(bench.SetText("ABA") && bench.Settle());
    CHECK(bench.Do([](TextRenderComponent& text) noexcept { CHECK(text.IsReadyToStart()); }));
    CHECK(bench.Size() == Vec3d(0.0, 25.0 * PlainScale, 26.0));
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    CHECK(mesh->SectionCount() == 3 && mesh->VertexCount() == 12);
    CHECK(bench.changes->adds.Size() == 1 && bench.changes->meshAdds.Size() == 1);
}

// 글자 수와 페이지의 차례가 같으면 정점만 고친다.
TEST(TextRenderComponent_ValueChangesKeepTheMesh) {
    TextBench bench;
    REQUIRE(StartDrawn(bench));
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh && mesh->VertexRevision() == 0);
    using Change = void (*)(TextRenderComponent&) noexcept;
    const Change changes[] = {
        [](TextRenderComponent& text) noexcept { text.SetText(Text::FromValue("CB")); },
        [](TextRenderComponent& text) noexcept { text.SetTextColor(Color(1, 2, 3, 4)); },
        [](TextRenderComponent& text) noexcept { CHECK(text.SetWorldSize(40.0f)); },
        [](TextRenderComponent& text) noexcept { CHECK(text.SetXScale(2.0f)); },
        [](TextRenderComponent& text) noexcept { CHECK(text.SetYScale(0.5f)); },
        [](TextRenderComponent& text) noexcept { CHECK(text.SetHorizontalSpacing(-1.0f)); },
        [](TextRenderComponent& text) noexcept {
            text.SetHorizontalAlignment(TextRenderHorizontalAlignment::Center);
        },
        [](TextRenderComponent& text) noexcept {
            text.SetVerticalAlignment(TextRenderVerticalAlignment::QuadTop);
        },
        // 두 축을 함께 뒤집으면 면이 도는 방향이 그대로다.
        [](TextRenderComponent& text) noexcept { CHECK(text.SetWorldSize(-40.0f)); },
    };
    for (const Change change : changes) {
        const uint64 revision = mesh->VertexRevision();
        REQUIRE(bench.Do(change));
        // 크기를 먼저 물어 글을 새로 놓아도 메시는 이 프레임에 따라온다.
        (void)bench.Size();
        CHECK(mesh->VertexRevision() == revision);
        REQUIRE(bench.Frame());
        CHECK(bench.Drawn() == mesh && mesh->VertexRevision() == revision + 1);
        CHECK(bench.changes->meshAdds.IsEmpty() && bench.changes->adds.IsEmpty());
    }

    // 바뀐 것이 없으면 고치지 않는다.
    const uint64 revision = mesh->VertexRevision();
    REQUIRE(bench.SetText("CB") && bench.Frame());
    CHECK(mesh->VertexRevision() == revision);
}

// 정점 수가 같아도 페이지, 글꼴, 면의 방향이 바뀌면 새 메시다. 앞 메시는 장면이 바꿀 때까지
// 그대로다.
TEST(TextRenderComponent_ShapeChangesMakeANewMesh) {
    TextBench bench;
    REQUIRE(StartDrawn(bench));
    using Change = void (*)(TextBench&) noexcept;
    const Change changes[] = {
        [](TextBench& to) noexcept { CHECK(to.SetText("BA")); },
        [](TextBench& to) noexcept { CHECK(to.SetText("AAB")); },
        [](TextBench& to) noexcept {
            CHECK(to.Do([](TextRenderComponent& text) noexcept { CHECK(text.SetXScale(-1.0f)); }));
        },
        [](TextBench& to) noexcept {
            CHECK(to.SetFont(TestFonts::Tall) && to.assets.rig.Settle());
        },
    };
    for (const Change change : changes) {
        const SharedPtr<SceneMesh> before = bench.Drawn();
        REQUIRE(before);
        const uint64 revision = before->VertexRevision();
        change(bench);
        CHECK(bench.Drawn() == before);
        REQUIRE(bench.Frame());
        CHECK(bench.Drawn() && bench.Drawn() != before && before->VertexRevision() == revision);
        CHECK(bench.changes->adds.Size() == 1 && bench.changes->removes.Size() == 1);
    }
}

TEST(TextRenderComponent_EmptyTextDrawsNothing) {
    TextBench bench;
    REQUIRE(bench.Begin() && bench.SetText("") && bench.SetFont(TestFonts::Plain) &&
            bench.Settle());
    CHECK(!bench.Drawn() && bench.Size() == Vec3d());
    CHECK(bench.Bounds().boxExtent == Vec3d());
    REQUIRE(bench.SetText("A") && bench.Frame());
    CHECK(bench.Drawn() && bench.changes->adds.Size() == 1);
    // 공백은 자리만 있다.
    REQUIRE(bench.SetText("  ") && bench.Frame());
    CHECK(!bench.Drawn() && bench.changes->removes.Size() == 1);
    CHECK(bench.Size() == Vec3d(0.0, 8.0 * PlainScale, 26.0));
    // 크기가 0인 글도 그리지 않는다.
    REQUIRE(bench.SetText("A") && bench.Do([](TextRenderComponent& text) noexcept {
        CHECK(text.SetWorldSize(0.0f));
    }) && bench.Frame());
    CHECK(!bench.Drawn() && bench.Size() == Vec3d());
}

TEST(TextRenderComponent_SizeAndBoundsFollowTheText) {
    TextBench bench;
    REQUIRE(StartDrawn(bench));
    CHECK(bench.Size() == Vec3d(0.0, 26.0, 26.0));
    // 기본은 왼쪽 아래가 컴포넌트의 자리다.
    CHECK(bench.Bounds().origin == Vec3d(0.0, -13.0, 13.0) &&
          bench.Bounds().boxExtent == Vec3d(0.0, 13.0, 13.0));
    REQUIRE(bench.SetText("AB\nA<br>B\r\n"));
    CHECK(bench.Size() == Vec3d(0.0, 26.0, 78.0) && bench.Bounds().boxExtent.z == 39.0);
    REQUIRE(bench.Do([&](TextRenderComponent& text) noexcept {
        text.SetText(Text::FromValue("AB"));
        text.SetHorizontalAlignment(TextRenderHorizontalAlignment::Right);
        text.SetVerticalAlignment(TextRenderVerticalAlignment::TextTop);
        CHECK(text.Bounds().origin == Vec3d(0.0, 13.0, -13.0));
        CHECK(text.SetXScale(-2.0f) && text.SetYScale(-1.0f));
        CHECK(text.Bounds().origin == Vec3d(0.0, -26.0, 13.0) &&
              text.Bounds().boxExtent == Vec3d(0.0, 26.0, 13.0));
        CHECK(text.TextLocalSize() == Vec3d(0.0, 52.0, 26.0));
        // 월드 크기는 컴포넌트의 배율과 회전을 따른다.
        CHECK(text.SetRelativeScale(Vec3d(1.0, 0.5, 3.0)));
        CHECK(text.TextLocalSize() == Vec3d(0.0, 52.0, 26.0));
        CHECK(text.TextWorldSize() == Vec3d(0.0, 26.0, 78.0));
    }));
}

// 두 페이지 모두 슬롯 0의 머티리얼로 그린다.
TEST(TextRenderComponent_EveryPageUsesTheOneMaterial) {
    TextBench bench;
    REQUIRE(StartDrawn(bench));
    REQUIRE(bench.Do([&](TextRenderComponent& text) noexcept {
        SoftObjectRef<MaterialBase> material(bench.rig.allocator);
        material.asset = MaterialAsset;
        CHECK(text.SetTextMaterial(material));
        CHECK(text.OverrideMaterial(0) != nullptr && *text.OverrideMaterial(0) == material);
        CHECK(text.SectionMaterial(0) == SceneMaterialRef(MaterialAsset) &&
              text.SectionMaterial(1) == SceneMaterialRef(MaterialAsset));
    }));
    REQUIRE(bench.Settle());
    REQUIRE(bench.changes->adds.Size() == 1);
    CHECK(bench.changes->adds[0].desc.sectionMaterials.Size() == 2);
}

// 새 글꼴이 올 때까지 앞 글꼴로 그리고, 비우면 그리지 않는다.
TEST(TextRenderComponent_ChangesFontsWithoutAGap) {
    TextBench bench;
    REQUIRE(StartDrawn(bench));
    const SharedPtr<SceneMesh> plain = bench.Drawn();
    REQUIRE(bench.SetFont(TestFonts::Tall) && bench.Frame());
    CHECK(bench.Drawn() == plain && bench.Size().y == 26.0);
    REQUIRE(bench.Settle());
    CHECK(bench.Drawn() && bench.Drawn() != plain && bench.Size() == Vec3d(0.0, 13.0, 26.0));
    REQUIRE(bench.SetFont(0) && bench.Frame());
    CHECK(!bench.Drawn() && bench.Size() == Vec3d());
}

// 그릴 수 없는 글꼴은 한 번 알리고 그리지 않는다. 시작을 막지 않는다.
TEST(TextRenderComponent_ReportsFontsItCannotDraw) {
    ProblemLogs logs;
    TextBench bench;
    REQUIRE(logs.ready && StartDrawn(bench));
    CHECK(logs.Take() == 0);
    constexpr uint64 Missing = 0x0fff;
    for (const uint64 font : {TestFonts::OnDemand, TestFonts::Broken, Missing}) {
        REQUIRE(bench.SetFont(font) && bench.Settle() && bench.SetText("BA") && bench.Settle());
        CHECK(!bench.Drawn() && bench.Size() == Vec3d() && logs.Take() == 1);
        CHECK(bench.Do([](TextRenderComponent& text) noexcept { CHECK(text.IsReadyToStart()); }));
        REQUIRE(bench.SetFont(TestFonts::Plain) && bench.Settle());
        CHECK(bench.Drawn() && logs.Take() == 0);
    }

    // 다른 타입의 에셋이다.
    REQUIRE(bench.SetFont(TestFonts::SecondPage) && bench.Settle());
    CHECK(!bench.Drawn() && logs.Take() == 1);
}

// 에디터에서 다시 저장한 글꼴로 다시 놓는다.
TEST(TextRenderComponent_FollowsASavedFont) {
    TestFonts changed(2.0f);
    const Array<font_test::CookedAsset> cooked = changed.Cook();
    font_test::SavedFonts saved;
    REQUIRE(changed.ready && saved.Cook(cooked.View()));
    TextBench bench;
    REQUIRE(StartDrawn(bench, {.refreshable = true}));
    const SharedPtr<SceneMesh> before = bench.Drawn();
    REQUIRE(bench.assets.Refresh(saved, TestFonts::Plain));
    // 첫 프레임이 새 판을 부탁하고, 다음 프레임이 받은 것을 그린다.
    REQUIRE(bench.Frame() && bench.Settle());
    CHECK(bench.Drawn() && bench.Drawn() != before);
    CHECK(bench.Size() == Vec3d(0.0, 13.0, 26.0));
}

// 전용 서버도 크기를 안다. 메시는 만들지 않는다.
TEST(TextRenderComponent_MeasuresWithoutARenderer) {
    TextBench bench;
    REQUIRE(StartDrawn(bench, {.drawn = false}));
    CHECK(bench.Size() == Vec3d(0.0, 26.0, 26.0) && !bench.Drawn());
    REQUIRE(bench.SetText("A") && bench.Frame());
    CHECK(bench.Size().y == 9.0 * PlainScale && !bench.Drawn());
}

// 숨은 글자는 메시를 갖지 않는다. 다시 보일 때 지금 글을 그린다.
TEST(TextRenderComponent_HiddenTextKeepsNoMesh) {
    TextBench bench;
    REQUIRE(StartDrawn(bench));
    const auto show = [&](bool visible) noexcept {
        return bench.Do([&](TextRenderComponent& text) noexcept { text.SetVisibility(visible); }) &&
               bench.Frame();
    };
    REQUIRE(show(false));
    CHECK(!bench.Drawn() && bench.changes->removes.Size() == 1);
    REQUIRE(bench.SetText("ABAB") && bench.Frame());
    CHECK(!bench.Drawn());
    REQUIRE(show(true));
    REQUIRE(bench.Drawn());
    CHECK(bench.Drawn()->VertexCount() == 16);
}

TEST(TextRenderComponent_WorksWithoutTheSubsystem) {
    TextBench bench;
    REQUIRE(StartDrawn(bench, {.withSubsystem = false}));
    REQUIRE(bench.Drawn() && bench.SetText("BA") && bench.Frame());
    CHECK(bench.Drawn() && bench.Size() == Vec3d(0.0, 26.0, 26.0));
}

// 게임은 기본 공급자의 언어를 따르고, 편집 World는 원문을 보인다.
TEST(TextRenderComponent_FollowsTheLanguageOfTheGame) {
    SwitchingTextProvider provider;
    TextContextProviderScope installed(&provider);
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        provider.context = TextContextSnapshot::Source();
        TextBench bench;
        REQUIRE(StartDrawn(bench, {.kind = kind}));
        REQUIRE(bench.Do([](TextRenderComponent& text) noexcept {
            text.SetText(Loc("TextRenderComponentTests.Sample", "ABC"));
        }));
        REQUIRE(bench.Frame());
        const double source = bench.Size().y;
        CHECK(source == 25.0 * PlainScale);
        REQUIRE(provider.UsePseudo());
        // 프레임 안에서는 언어가 섞이지 않는다.
        CHECK(bench.Size().y == source);
        REQUIRE(bench.Frame());
        CHECK((bench.Size().y > source) == (kind == WorldKind::Game));

        // 번역하지 않는 글은 언어가 바뀌어도 그대로다.
        REQUIRE(bench.SetText("ABC") && bench.Frame());
        const SharedPtr<SceneMesh> mesh = bench.Drawn();
        REQUIRE(mesh);
        const uint64 revision = mesh->VertexRevision();
        REQUIRE(provider.UsePseudo() && bench.Frame());
        CHECK(bench.Drawn() == mesh && mesh->VertexRevision() == revision);
    }
}

// 편집 World는 Tick하지 않아도 바뀐 글을 그린다.
TEST(TextRenderComponent_EditorWorldsShowChanges) {
    TextBench bench;
    REQUIRE(StartDrawn(bench, {.kind = WorldKind::Editor}));
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    CHECK(!bench.rig.world->SubsystemsWantEditorFrame());
    REQUIRE(bench.SetText("CB"));
    CHECK(bench.rig.world->SubsystemsWantEditorFrame());
    REQUIRE(bench.Frame());
    CHECK(bench.Drawn() == mesh && mesh->VertexRevision() == 1 &&
          !bench.rig.world->SubsystemsWantEditorFrame());
}

TEST(TextRenderComponent_RejectsNumbersThatAreNotFinite) {
    TextBench bench;
    REQUIRE(StartDrawn(bench));
    REQUIRE(bench.Do([](TextRenderComponent& text) noexcept {
        for (const float value : {Infinity, -Infinity, Infinity - Infinity}) {
            CHECK(text.SetXScale(value).Error() == ErrorCode::InvalidArgument);
            CHECK(text.SetYScale(value).Error() == ErrorCode::InvalidArgument);
            CHECK(text.SetWorldSize(value).Error() == ErrorCode::InvalidArgument);
            CHECK(text.SetHorizontalSpacing(value).Error() == ErrorCode::InvalidArgument);
            CHECK(text.SetVerticalSpacing(value).Error() == ErrorCode::InvalidArgument);
        }

        CHECK(text.WorldSize() == 26.0f && text.XScale() == 1.0f);
    }));
    CHECK(bench.Size() == Vec3d(0.0, 26.0, 26.0));
}

// 너무 커서 놓을 수 없는 글은 고칠 때까지 한 번만 알린다.
TEST(TextRenderComponent_ReportsTextThatDoesNotFit) {
    ProblemLogs logs;
    TextBench bench;
    // 높이는 유한해도 폭이 넘친다("ABC"는 25화소, 높이는 16화소다).
    REQUIRE(logs.ready && StartDrawn(bench) && bench.SetText("ABC"));
    const auto resize = [&](float size) noexcept {
        return bench.Do([&](TextRenderComponent& text) noexcept {
            CHECK(text.SetWorldSize(size));
        }) && bench.Frame();
    };
    REQUIRE(resize(NumericLimits<float>::Max()));
    CHECK(!bench.Drawn() && bench.Size() == Vec3d() && logs.Take() == 1);
    REQUIRE(bench.SetText("BAC") && bench.Frame());
    CHECK(logs.Take() == 0);
    REQUIRE(resize(26.0f));
    CHECK(bench.Drawn());
    REQUIRE(resize(NumericLimits<float>::Max()));
    CHECK(logs.Take() == 1);

    // 놓은 글은 유한해도 정렬한 자리가 넘치면 놓지 않는다. 경계는 늘 유한하다.
    REQUIRE(bench.SetText("AB") && resize(NumericLimits<float>::Max()));
    CHECK(bench.Drawn() && logs.Take() == 0);
    REQUIRE(bench.Do([](TextRenderComponent& text) noexcept {
        text.SetVerticalAlignment(TextRenderVerticalAlignment::QuadTop);
    }));
    REQUIRE(bench.Frame());
    CHECK(!bench.Drawn() && bench.Size() == Vec3d() && logs.Take() == 1);
    CHECK(bench.Bounds().origin == Vec3d() && bench.Bounds().boxExtent == Vec3d());
}

// 메모리가 모자라 그리지 못한 글도 다음 변경에서 되돌아온다.
TEST(TextRenderComponent_RecoversFromOutOfMemory) {
    for (usize attempt = 1;; ++attempt) {
        TextBench bench;
        REQUIRE(StartDrawn(bench));
        bench.rig.worldGate.FailOnAttempt(attempt);
        (void)bench.SetText("ABAB");
        (void)bench.Frame();
        const bool failed = bench.rig.worldGate.Attempts() >= attempt;
        bench.rig.worldGate.DisableFailure();
        REQUIRE(bench.SetText("BABA") && bench.Frame());
        CHECK(bench.Size() == Vec3d(0.0, 52.0, 26.0));
        REQUIRE(bench.Drawn());
        CHECK(bench.Drawn()->SectionCount() == 4);
        if (!failed) {
            CHECK(attempt > 3);
            break;
        }
    }
}

// 등록을 풀었다가 다시 해도 지금 글을 그린다.
TEST(TextRenderComponent_DestroyedTextLeavesNoRequests) {
    TextBench bench;
    REQUIRE(bench.Begin() && bench.SetFont(TestFonts::Plain) && bench.SetText("CB"));
    auto* const loader = bench.rig.world->GetSubsystem<ComponentAssetLoader>();
    REQUIRE(loader->HasPendingAssets());
    REQUIRE(bench.rig.world->DestroyActor(bench.actor) && bench.Frame());
    CHECK(!loader->HasPendingAssets());
    REQUIRE(bench.Settle());
    CHECK(bench.changes->adds.IsEmpty());
}

} // namespace text_render_component_tests_file
