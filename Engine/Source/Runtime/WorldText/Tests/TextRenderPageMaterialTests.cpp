#include "../../WorldIntegration/Tests/RuntimeMaterialTestSupport.h"
#include "TextRenderBench.h"

#include <World/Materials/RenderMaterialScene.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>

// 글꼴 페이지마다의 머티리얼을 만들고 나눠 쓰고 놓는 시험이다(Docs/Design/Font 18.5절 "머티리얼").
namespace text_render_page_material_tests_file {

using namespace rocks;
using namespace rocks::text_render_test;
using rocks::test::runtime_material_test_support::ParentAsset;
using rocks::test::runtime_material_test_support::ParentMaterial;

namespace {

// "AB"를 ParentAsset 머티리얼로 그린 장면이다. 글자마다 페이지가 다르다.
struct PageBench {
    explicit PageBench(const TextBenchOptions& options = {}) noexcept
        : parent(allocator), wetness(parent.Named("Wetness")) {
        parent.Install(bench.rig.resources);
        ready = parent.ready && bench.Begin(options) && Prepare(bench.component) && bench.Settle();
    }

    // 글꼴과 머티리얼을 정한다.
    bool Prepare(ObjectHandle component) noexcept {
        bool done = false;
        SoftObjectRef<Font> font(allocator);
        font.asset = asset_test::FixedId(TestFonts::Plain);
        return With(component,
                    [&](TextRenderComponent& text) noexcept {
                        text.SetText(Text::FromValue("AB"));
                        done = text.SetFont(font).IsOk() && SetMaterial(text, ParentAsset);
                    }) &&
               done;
    }

    bool SetMaterial(TextRenderComponent& text, AssetId asset) noexcept {
        SoftObjectRef<MaterialBase> material(allocator);
        material.asset = asset;
        return text.SetTextMaterial(material).IsOk();
    }

    template <class Body>
    bool With(ObjectHandle component, Body&& body) noexcept {
        return bench.rig.world->With<TextRenderComponent>(component, body).IsOk();
    }

    SceneMaterialRef Section(ObjectHandle component, uint32 section) noexcept {
        SceneMaterialRef material;
        CHECK(With(component, [&](TextRenderComponent& text) noexcept {
            material = text.SectionMaterial(section);
        }));
        return material;
    }

    SceneMaterialRef Section(uint32 section) noexcept {
        return Section(bench.component, section);
    }

    RuntimeMaterialStore& Store() noexcept {
        return bench.rig.scene->RuntimeMaterials();
    }

    // material의 글꼴 페이지다(없으면 null).
    AssetId PageOf(const SceneMaterialRef& material) noexcept {
        const RuntimeMaterialStore::Record* const record = Store().Find(material.runtime);
        return record != nullptr && record->hasFontPage ? record->fontPage.texture.asset
                                                        : AssetId{};
    }

    double Wetness(const SceneMaterialRef& material) noexcept {
        const RuntimeMaterialValue* const value = Store().FindValue(material.runtime, wetness);
        return value != nullptr ? value->numbers[0] : -1.0;
    }

    // 글자에 런타임 머티리얼을 걸고 Wetness를 정한다.
    RuntimeMaterialId MakeWet(float value) noexcept {
        RuntimeMaterialId made;
        CHECK(bench.Do([&](TextRenderComponent& text) noexcept {
            if (auto created = text.CreateRuntimeMaterial(0)) {
                made = created.Value();
            }
        }));
        CHECK(Store().SetScalar(made, wetness, value));
        return made;
    }

    SystemAllocator allocator;
    // 부모 테이블은 장면보다 오래 산다.
    ParentMaterial parent;
    RuntimeMaterialParameter wetness;
    TextBench bench;
    bool ready = false;
};

} // namespace

// 페이지마다 하나이고, 저장하는 머티리얼은 슬롯 0 그대로다.
TEST(TextRenderPageMaterial_EveryPageHasItsOwn) {
    PageBench page;
    REQUIRE(page.ready);
    CHECK(page.Store().Count() == 2);
    const SceneMaterialRef first = page.Section(0);
    const SceneMaterialRef second = page.Section(1);
    REQUIRE(first.IsRuntime() && second.IsRuntime());
    CHECK(!(first == second));
    CHECK(page.Store().Find(first.runtime)->parent == ParentAsset);
    CHECK(page.PageOf(first) == asset_test::FixedId(TestFonts::PagePackage));
    CHECK(page.PageOf(second) == asset_test::FixedId(TestFonts::SecondPage));
    CHECK(page.bench.Do([](TextRenderComponent& text) noexcept {
        CHECK(text.OverrideMaterial(0) != nullptr &&
              text.OverrideMaterial(0)->asset == ParentAsset);
        CHECK(text.RenderMaterial(0) == SceneMaterialRef(ParentAsset));
    }));

    // 같은 페이지로 돌아온 구간은 같은 머티리얼을 쓴다.
    REQUIRE(page.bench.SetText("ABA") && page.bench.Frame());
    CHECK(page.Section(0) == first && page.Section(1) == second && page.Section(2) == first);
    CHECK(page.Store().Count() == 2);
}

// 머티리얼과 페이지가 같은 글자들은 하나를 나눠 쓰고, 마지막 글자가 놓으면 지운다.
TEST(TextRenderPageMaterial_TextsShareAndReleaseThem) {
    PageBench page;
    REQUIRE(page.ready);
    World& world = *page.bench.rig.world;
    const auto other = world.AddComponent<TextRenderComponent>(page.bench.actor);
    REQUIRE(other && page.Prepare(other.Value()) && page.bench.Settle());
    CHECK(page.Store().Count() == 2);
    CHECK(page.Section(other.Value(), 0) == page.Section(0) &&
          page.Section(other.Value(), 1) == page.Section(1));

    const auto show = [&](bool visible) noexcept {
        return page.bench.Do([&](TextRenderComponent& text) noexcept {
            text.SetVisibility(visible);
        }) && page.bench.Frame();
    };
    REQUIRE(show(false));
    CHECK(page.Store().Count() == 2);
    REQUIRE(world.DestroyComponent(other.Value()) && page.bench.Frame());
    CHECK(page.Store().Count() == 0);
    REQUIRE(show(true));
    CHECK(page.Store().Count() == 2);

    // 쓰지 않게 된 페이지만 지우고, 남은 것은 그대로 쓴다.
    const SceneMaterialRef first = page.Section(0);
    REQUIRE(page.bench.SetText("AC") && page.bench.Frame());
    CHECK(page.Store().Count() == 1 && page.Section(0) == first);
}

// 글자에 건 런타임 머티리얼은 고치지 않고, 그 값을 페이지마다 따라간다.
TEST(TextRenderPageMaterial_FollowsARuntimeMaterial) {
    PageBench page;
    REQUIRE(page.ready);
    const RuntimeMaterialId own = page.MakeWet(0.5f);
    // 직접 넣은 페이지는 글자의 페이지에 밀린다.
    REQUIRE(page.Store().SetFontPage(own, RuntimeMaterialTexture(ParentAsset)));
    REQUIRE(page.bench.Frame());
    CHECK(page.Store().Count() == 3);
    const SceneMaterialRef first = page.Section(0);
    CHECK(!(first.runtime == own) && page.PageOf(own) == ParentAsset);
    for (uint32 section = 0; section < 2; ++section) {
        CHECK(page.Wetness(page.Section(section)) == 0.5);
    }

    CHECK(page.PageOf(first) == asset_test::FixedId(TestFonts::PagePackage));

    // 값만 바꾸면 글자를 다시 보내지 않는다.
    REQUIRE(page.Store().SetScalar(own, page.wetness, 0.75f) && page.bench.Frame());
    CHECK(page.Section(0) == first && page.Wetness(first) == 0.75);
    CHECK(page.PageOf(first) == asset_test::FixedId(TestFonts::PagePackage));
    CHECK(page.bench.changes->adds.IsEmpty() && page.bench.changes->removes.IsEmpty());

    // 에셋으로 되돌리면 복사한 것까지 지운다.
    REQUIRE(page.bench.Do(
        [&](TextRenderComponent& text) noexcept { CHECK(page.SetMaterial(text, ParentAsset)); }));
    REQUIRE(page.bench.Frame());
    CHECK(page.Store().Count() == 2 && page.Wetness(page.Section(0)) == -1.0);
}

// 편집 World는 값이 바뀐 프레임만 부탁한다.
TEST(TextRenderPageMaterial_EditorWorldsFollowValues) {
    PageBench page({.kind = WorldKind::Editor});
    REQUIRE(page.ready);
    const RuntimeMaterialId own = page.MakeWet(0.5f);
    REQUIRE(page.bench.Frame());
    World& world = *page.bench.rig.world;
    CHECK(page.Wetness(page.Section(0)) == 0.5 && !world.SubsystemsWantEditorFrame());
    REQUIRE(page.Store().SetScalar(own, page.wetness, 0.75f));
    CHECK(world.SubsystemsWantEditorFrame());
    REQUIRE(page.bench.Frame());
    CHECK(page.Wetness(page.Section(1)) == 0.75 && !world.SubsystemsWantEditorFrame());
}

// 머티리얼이 없거나 TextRenderSubsystem이 없으면 슬롯 0의 것을 그대로 쓴다.
TEST(TextRenderPageMaterial_FallsBackToTheSlot) {
    PageBench page;
    REQUIRE(page.ready);
    REQUIRE(page.bench.Do(
        [&](TextRenderComponent& text) noexcept { CHECK(page.SetMaterial(text, AssetId{})); }));
    REQUIRE(page.bench.Frame());
    CHECK(page.Section(0).IsNull() && page.Store().Count() == 0);

    PageBench plain({.withSubsystem = false});
    REQUIRE(plain.ready);
    CHECK(plain.Section(1) == SceneMaterialRef(ParentAsset) && plain.Store().Count() == 0);
}

} // namespace text_render_page_material_tests_file
