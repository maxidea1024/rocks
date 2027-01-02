#include "../../WorldIntegration/Tests/EngineContentTestSupport.h"
#include "../../WorldIntegration/Tests/RuntimeMaterialTestSupport.h"
#include "../Private/TextRenderPageMaterials.h"
#include "TextRenderBench.h"

#include <Material/EngineMaterialIds.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Materials/RenderMaterialScene.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>

// 글꼴 페이지마다의 머티리얼을 만들고 나눠 쓰고 놓는 시험이다(Docs/Design/Font 18.5절 "머티리얼").
namespace text_render_page_material_tests_file {

using namespace rocks;
using namespace rocks::text_render_test;
using rocks::test::runtime_material_test_support::FindAdd;
using rocks::test::runtime_material_test_support::ParentAsset;
using rocks::test::runtime_material_test_support::ParentMaterial;

namespace {

// "AB"를 ParentAsset 머티리얼로 그린 장면이다. 글자마다 페이지가 다르다.
struct PageBench {
    explicit PageBench(const TextBenchOptions& options = {}) noexcept
        : parent(allocator), wetness(parent.Named("Wetness")) {
        parent.Install(bench.rig.resources);
        bench.rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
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

    // 이 프레임에 더한 프리미티브 하나의 구간 머티리얼이다. 하나가 아니면 null이다.
    render::RenderMaterialId Added(usize section) noexcept {
        const render::SceneChangeList& changes = *bench.changes;
        return changes.adds.Size() == 1 && section < changes.adds[0].desc.sectionMaterials.Size()
                   ? changes.adds[0].desc.sectionMaterials[section]
                   : render::RenderMaterialId{};
    }

    bool Show(bool visible) noexcept {
        return bench.Do([&](TextRenderComponent& text) noexcept { text.SetVisibility(visible); });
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
    // 장면은 페이지마다 다른 머티리얼로 그린다.
    REQUIRE(page.bench.changes->adds.Size() == 1);
    CHECK(page.bench.changes->adds[0].desc.sectionMaterials.Size() == 2);
    CHECK(!(page.Added(0) == page.Added(1)));
    CHECK(FindAdd(page.bench.frame, page.Added(0)) != nullptr &&
          FindAdd(page.bench.frame, page.Added(1)) != nullptr);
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

    REQUIRE(page.Show(false) && page.bench.Frame());
    CHECK(page.Store().Count() == 2);
    REQUIRE(world.DestroyComponent(other.Value()) && page.bench.Frame());
    CHECK(page.Store().Count() == 0);
    REQUIRE(page.Show(true) && page.bench.Frame());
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
    const render::RenderMaterialId before = page.Added(0);
    const RuntimeMaterialId own = page.MakeWet(0.5f);
    // 직접 넣은 페이지는 글자의 페이지에 밀린다.
    REQUIRE(page.Store().SetFontPage(own, RuntimeMaterialTexture(ParentAsset)));
    REQUIRE(page.bench.Frame());
    CHECK(page.Store().Count() == 3);
    const SceneMaterialRef first = page.Section(0);
    // 머티리얼만 바꿔도 장면이 새 것으로 그린다.
    REQUIRE(page.bench.changes->adds.Size() == 1);
    CHECK(!(page.Added(0) == before) && FindAdd(page.bench.frame, page.Added(0)) != nullptr);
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
    // 일시정지 중에도 따라간다.
    page.bench.rig.world->SetPaused(true);
    REQUIRE(page.Store().SetScalar(own, page.wetness, 0.25f) && page.bench.Frame());
    CHECK(page.Wetness(first) == 0.25);
    page.bench.rig.world->SetPaused(false);

    // 에셋으로 되돌리면 복사한 것까지 지운다.
    REQUIRE(page.bench.Do(
        [&](TextRenderComponent& text) noexcept { CHECK(page.SetMaterial(text, ParentAsset)); }));
    REQUIRE(page.bench.Frame());
    CHECK(page.Store().Count() == 2 && page.Wetness(page.Section(0)) == -1.0);
}

// 편집 World는 값이 바뀌었거나 쓰지 않게 된 머티리얼이 있는 프레임만 부탁한다.
TEST(TextRenderPageMaterial_EditorWorldsFollowValues) {
    PageBench page({.kind = WorldKind::Editor});
    REQUIRE(page.ready);
    const RuntimeMaterialId own = page.MakeWet(0.5f);
    REQUIRE(page.bench.Frame());
    World& world = *page.bench.rig.world;
    // 앞 머티리얼은 이 프레임의 끝에 놓였으므로 다음 프레임이 지운다.
    CHECK(page.Wetness(page.Section(0)) == 0.5 && page.Store().Count() == 5);
    CHECK(world.SubsystemsWantEditorFrame());
    REQUIRE(page.bench.Frame());
    CHECK(page.Store().Count() == 3 && !world.SubsystemsWantEditorFrame());
    REQUIRE(page.Store().SetScalar(own, page.wetness, 0.75f));
    CHECK(world.SubsystemsWantEditorFrame());
    REQUIRE(page.bench.Frame());
    CHECK(page.Wetness(page.Section(1)) == 0.75 && !world.SubsystemsWantEditorFrame());
}

// 머티리얼을 비우면 엔진의 글자 머티리얼을 부모로 페이지마다 만든다.
TEST(TextRenderPageMaterial_UsesTheEngineMaterialByDefault) {
    PageBench page;
    REQUIRE(page.ready);
    REQUIRE(page.bench.Do([&](TextRenderComponent& text) noexcept {
        CHECK(page.SetMaterial(text, AssetId{}));
        CHECK(text.RenderMaterial(0) == SceneMaterialRef(EngineTextMaterialId));
        CHECK(text.RenderMaterial(1).IsNull());
    }));
    REQUIRE(page.bench.Frame());
    const SceneMaterialRef first = page.Section(0);
    const SceneMaterialRef second = page.Section(1);
    REQUIRE((first.IsRuntime() && second.IsRuntime()));
    CHECK(first != second);
    CHECK(page.Store().Find(first.runtime)->parent == EngineTextMaterialId);
    CHECK(!page.PageOf(first).IsNull() && page.PageOf(first) != page.PageOf(second));
}

// 코드의 고정 id가 필수 콘텐츠 목록과 같다. 어긋나면 쿠킹한 게임에서 기본 글자가 보이지 않는다.
TEST(TextRenderPageMaterial_EngineMaterialIsAlwaysCooked) {
    CHECK(engine_content_test::IsRequiredEngineAsset("/Engine/Materials/M_TextOpaque",
                                                     EngineTextMaterialId));
}

// TextRenderSubsystem이 없으면 슬롯 0의 것을 그대로 쓴다.
TEST(TextRenderPageMaterial_FallsBackToTheSlot) {
    PageBench plain({.withSubsystem = false});
    REQUIRE(plain.ready);
    CHECK(plain.Section(1) == SceneMaterialRef(ParentAsset) && plain.Store().Count() == 0);
}

// 페이지가 같은 글꼴로 바꾸면 머티리얼도 그대로 쓴다.
TEST(TextRenderPageMaterial_FontsWithTheSamePagesShareThem) {
    PageBench page;
    REQUIRE(page.ready);
    const SceneMaterialRef first = page.Section(0);
    REQUIRE(page.bench.SetFont(TestFonts::Tall) && page.bench.Settle());
    CHECK(page.bench.Size() == Vec3d(0.0, 13.0, 26.0));
    CHECK(page.Section(0) == first && page.Store().Count() == 2);
    REQUIRE(page.bench.SetFont(0) && page.bench.Frame());
    CHECK(page.Store().Count() == 0);
}

// 연결을 떼었다가 붙이면 장면이 같은 머티리얼들로 다시 그린다.
TEST(TextRenderPageMaterial_SurviveALostConnection) {
    PageBench page;
    REQUIRE(page.ready);
    RenderSceneSubsystem& scene = *page.bench.rig.scene;
    REQUIRE(scene.AttachConnection(nullptr));
    REQUIRE(page.bench.rig.world->Tick(1.0 / 60.0));
    REQUIRE(scene.AttachConnection(page.bench.rig.connection.Get()));
    REQUIRE(page.bench.Frame());
    CHECK(page.Store().Count() == 2 && page.Section(0).IsRuntime());
    REQUIRE(page.bench.changes->adds.Size() == 1);
    CHECK(!(page.Added(0) == page.Added(1)));
}

// 메모리가 모자라 그리지 못한 글자는 값을 다시 바꾸지 않아도 다음 프레임에 그린다.
TEST(TextRenderPageMaterial_DrawsAgainAfterOutOfMemory) {
    ProblemLogs logs;
    REQUIRE(logs.ready);
    uint32 undrawn = 0;
    for (usize attempt = 1;; ++attempt) {
        PageBench page;
        REQUIRE(page.ready && page.Show(false) && page.bench.Frame());
        // 숨은 동안 글도 바꿔 배치부터 다시 하게 한다.
        REQUIRE(page.Store().Count() == 0 && page.bench.SetText("BA"));
        (void)logs.Take();
        test::NFailAllocator& gate = page.bench.rig.worldGate;
        gate.FailOnAttempt(attempt);
        (void)page.Show(true);
        (void)page.bench.Frame();
        const bool failed = gate.Attempts() >= attempt;
        gate.DisableFailure();
        // 다른 모듈이 실패한 자리는 여기서 보지 않는다.
        if (logs.Take() != 0) {
            ++undrawn;
            usize added = page.bench.changes != nullptr ? page.bench.changes->adds.Size() : 0;
            REQUIRE(page.bench.Frame());
            added += page.bench.changes->adds.Size();
            CHECK(page.Store().Count() == 2 && page.Section(0).IsRuntime() &&
                  page.Section(1).IsRuntime());
            CHECK(page.bench.Drawn() && added != 0);
            CHECK(logs.Take() == 0);
        }

        if (!failed) {
            break;
        }
    }

    // 글, 메시, 페이지 머티리얼에서 적어도 한 번씩 실패했다.
    CHECK(undrawn >= 3);
}

// 부모가 먼저 지워지면 마지막 값으로 남고, 지워진 부모로는 만들지 못한다.
TEST(TextRenderPageMaterial_OutlivesItsParent) {
    SystemAllocator allocator;
    ParentMaterial parent(allocator);
    REQUIRE(parent.ready);
    const RuntimeMaterialParameter wetness = parent.Named("Wetness");
    RuntimeMaterialStore store(allocator);
    detail::TextRenderPageMaterials pages(allocator);
    auto own = store.Create(ParentAsset);
    REQUIRE(own);
    REQUIRE(store.SetScalar(own.Value(), wetness, 0.5f));
    const detail::TextRenderPageKey key{own.Value(), asset_test::FixedId(1)};
    auto made = pages.Acquire(store, key);
    REQUIRE(made);
    REQUIRE(store.Release(own.Value()));
    CHECK(!pages.NeedsUpdate(store));
    pages.Update(store);
    const RuntimeMaterialValue* const value = store.FindValue(made.Value(), wetness);
    REQUIRE(value != nullptr);
    CHECK(value->numbers[0] == 0.5 && store.Count() == 1);
    auto late = pages.Acquire(store, {own.Value(), asset_test::FixedId(2)});
    REQUIRE(!late);
    CHECK(late.Error() == ErrorCode::NotFound && store.Count() == 1);

    pages.Release(key);
    CHECK(pages.NeedsUpdate(store));
    pages.Update(store);
    CHECK(store.Count() == 0 && !pages.NeedsUpdate(store));
}

// 할당이 실패하면 아무것도 남기지 않고, 복사하지 못한 값은 다음 Update가 복사한다.
TEST(TextRenderPageMaterial_AllocationFailureLeavesNothing) {
    SystemAllocator allocator;
    ParentMaterial parent(allocator);
    REQUIRE(parent.ready);
    const RuntimeMaterialParameter wetness = parent.Named("Wetness");
    const RuntimeMaterialParameter tint = parent.Named("Tint");
    usize acquireFailures = 0;
    usize updateFailures = 0;
    for (usize attempt = 1;; ++attempt) {
        test::NFailAllocator gate(allocator);
        RuntimeMaterialStore store(gate);
        detail::TextRenderPageMaterials pages(gate);
        auto own = store.Create(ParentAsset);
        REQUIRE((own && store.SetScalar(own.Value(), wetness, 0.5f)));
        const detail::TextRenderPageKey key{own.Value(), asset_test::FixedId(1)};
        gate.FailOnAttempt(attempt);
        auto made = pages.Acquire(store, key);
        gate.DisableFailure();
        if (!made) {
            ++acquireFailures;
            CHECK(made.Error() == ErrorCode::OutOfMemory && store.Count() == 1);
            CHECK(!pages.NeedsUpdate(store));
            made = pages.Acquire(store, key);
            REQUIRE(made);
        }

        const auto numberOf = [&](const RuntimeMaterialParameter& parameter) noexcept {
            const RuntimeMaterialValue* const value = store.FindValue(made.Value(), parameter);
            return value != nullptr ? value->numbers[0] : -1.0;
        };
        const auto hasPage = [&]() noexcept {
            const RuntimeMaterialStore::Record* const record = store.Find(made.Value());
            return record->hasFontPage && record->fontPage.texture.asset == asset_test::FixedId(1);
        };
        CHECK(numberOf(wetness) == 0.5 && hasPage());

        REQUIRE(store.SetScalar(own.Value(), wetness, 0.75f));
        REQUIRE(store.SetVector(own.Value(), tint, LinearColor(0.25f, 0.0f, 0.0f, 1.0f)));
        gate.FailOnAttempt(attempt);
        pages.Update(store);
        const bool updateFailed = gate.Attempts() >= attempt;
        gate.DisableFailure();
        if (updateFailed) {
            ++updateFailures;
            CHECK(numberOf(wetness) == 0.5 && numberOf(tint) == -1.0 && hasPage());
            CHECK(pages.NeedsUpdate(store));
            pages.Update(store);
        }

        CHECK(numberOf(wetness) == 0.75 && numberOf(tint) == 0.25 && hasPage());
        CHECK(!pages.NeedsUpdate(store));
        if (attempt > acquireFailures && !updateFailed) {
            break;
        }
    }

    CHECK(acquireFailures >= 2 && updateFailures >= 1);
}

} // namespace text_render_page_material_tests_file
