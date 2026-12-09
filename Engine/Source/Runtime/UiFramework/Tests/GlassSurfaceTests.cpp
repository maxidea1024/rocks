#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Effects/GlassSurface.h>

// GlassSurface 요소 시험이다(Docs/Design/UiToolkit 43.6절 — LQ2): 앱 스타일 "Glass" 등록과 거부,
// 테마 스타일 따르기·명시 스타일·테마로 돌아가기, 반경 기록, lowQuality 대체 brush, 상속 불투명도
// 0, 잘못된 값 거부. 화소는 UiDemo self-test(VerifyGlassQuality)와 갤러리 스냅샷이 본다.

namespace rocks::ui {

namespace {

constexpr Vec4 SurfaceRadius{10, 10, 10, 10};
constexpr Vec2 SurfaceViewportSize{120, 60};

// 테마 쪽 스타일(기본과 색조·분산이 다르다)이다.
GlassStyle ThemedGlass() noexcept {
    GlassStyle style;
    style.tint = {0.2f, 0.4f, 1.0f, 0.3f};
    style.dispersion = 0.1f;
    return style;
}

// 명시 스타일(흐림 없음)이다.
GlassStyle ClearGlass() noexcept {
    GlassStyle style;
    style.blurStrength = 0;
    style.tint.a = 0;
    return style;
}

// 앱 하나에 유리 판을 뿌리로 두고 그린 batch를 읽는 틀이다.
struct GlassBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<GlassSurface> surface;
    SharedPtr<StyleRegistry> registry;
    StyleSet* core = nullptr;
    DrawBatch batch{allocator};

    bool Setup(bool withRegistry) noexcept {
        auto made = SharedPtr<GlassSurface>::TryMake(allocator, allocator);
        if (!made || !made.Value()->SetCornerRadius(SurfaceRadius)) {
            return false;
        }

        surface = made.Value();
        if (withRegistry) {
            auto styles = CreateStandardStyleRegistry(allocator);
            if (!styles) {
                return false;
            }

            registry = styles.Value();
            core = registry->FindSet(CoreStyleName).Get();
            app.SetStyleRegistry(registry);
            if (!core || !app.SetAppStyle(CoreStyleName)) {
                return false;
            }
        }

        app.SetRoot(surface);
        return true;
    }

    // 한 프레임을 그리고 batch를 갱신한다.
    bool Paint() noexcept {
        app.BeginFrame();
        auto frame = app.UpdatePaintCache(Geometry::Root(SurfaceViewportSize, {}), 1);
        return frame && batch.Update(*frame.Value());
    }

    // 그린 유리가 정확히 하나면 그 값이다.
    const GlassDraw* OnlyGlass() const noexcept {
        return batch.Glass().Size() == 1 && batch.Glass()[0].shapeCount == 1 ? &batch.Glass()[0]
                                                                             : nullptr;
    }

    ~GlassBench() {
        app.Shutdown();
    }
};

} // namespace

// 핵심 집합은 "Glass"를 기본값으로 등록하고, 그릴 수 없는 스타일은 거부해 그대로 둔다.
TEST(UiFramework_GlassStyleRegisteredInCoreSet) {
    SystemAllocator allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core);
    const GlassStyle* registered = core->Find<GlassStyle>(GlassStyleName);
    REQUIRE(registered);
    CHECK(*registered == GlassStyle{});
    GlassStyle bad;
    bad.refractiveIndex = 0.5f;
    CHECK(core->Set<GlassStyle>(GlassStyleName, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(*core->Find<GlassStyle>(GlassStyleName) == GlassStyle{});
    REQUIRE(core->Set<GlassStyle>(GlassStyleName, ThemedGlass()));
    CHECK(*core->Find<GlassStyle>(GlassStyleName) == ThemedGlass());
}

// 등록부가 없으면 기본 스타일과 반경으로 자기 사각형에 유리 하나를 그린다.
TEST(UiFramework_GlassSurfacePaintsDefaultWithoutRegistry) {
    GlassBench bench;
    REQUIRE(bench.Setup(false));
    REQUIRE(bench.Paint());
    const GlassDraw* glass = bench.OnlyGlass();
    REQUIRE(glass);
    CHECK(glass->style == GlassStyle{});
    CHECK(glass->shapes[0].cornerRadius == SurfaceRadius);
    CHECK(glass->shapes[0].rect == Box2<float>({0, 0}, SurfaceViewportSize));
    CHECK(glass->shapes[0].opacity == 1);
    CHECK(bench.surface->IsThemeStyle());
}

// 테마 유리는 활성 "Glass"를 따르고 항목이 바뀌면 다음 프레임에 따른다. 명시 스타일은 테마 변경을
// 무시하고, UseThemeStyle은 다시 테마로 돌아간다.
TEST(UiFramework_GlassSurfaceFollowsThemeUntilExplicit) {
    GlassBench bench;
    REQUIRE(bench.Setup(true));
    REQUIRE(bench.core->Set<GlassStyle>(GlassStyleName, ThemedGlass()));
    REQUIRE(bench.Paint());
    REQUIRE(bench.OnlyGlass());
    CHECK(bench.OnlyGlass()->style == ThemedGlass());
    CHECK(bench.surface->GetStyle() == ThemedGlass());

    GlassStyle warmer = ThemedGlass();
    warmer.tint = {1.0f, 0.6f, 0.2f, 0.25f};
    REQUIRE(bench.core->Set<GlassStyle>(GlassStyleName, warmer));
    REQUIRE(bench.Paint());
    REQUIRE(bench.OnlyGlass());
    CHECK(bench.OnlyGlass()->style == warmer);

    REQUIRE(bench.surface->SetStyle(ClearGlass()));
    CHECK(!bench.surface->IsThemeStyle());
    REQUIRE(bench.core->Set<GlassStyle>(GlassStyleName, ThemedGlass()));
    REQUIRE(bench.Paint());
    REQUIRE(bench.OnlyGlass());
    CHECK(bench.OnlyGlass()->style == ClearGlass());

    bench.surface->UseThemeStyle();
    CHECK(bench.surface->IsThemeStyle());
    REQUIRE(bench.Paint());
    REQUIRE(bench.OnlyGlass());
    CHECK(bench.OnlyGlass()->style == ThemedGlass());
}

// lowQuality면 유리 대신 대체 brush를 그리고, 끄면 유리로 돌아온다. 상속 불투명도 0이면 아무것도
// 그리지 않는다.
TEST(UiFramework_GlassSurfaceLowQualityAndZeroOpacity) {
    GlassBench bench;
    REQUIRE(bench.Setup(false));
    const Brush fallback = Brush::RoundedBox({0.3f, 0.3f, 0.35f, 0.9f}, SurfaceRadius, {}, 0);
    REQUIRE(bench.surface->SetLowQualityFallbackBrush(fallback));
    bench.surface->SetLowQuality(true);
    REQUIRE(bench.Paint());
    CHECK(bench.batch.Glass().IsEmpty());
    REQUIRE(!bench.batch.Commands().IsEmpty());
    for (const DrawCommand& command : bench.batch.Commands()) {
        CHECK(command.operation == PaintOperation::Draw);
    }

    bench.surface->SetLowQuality(false);
    REQUIRE(bench.Paint());
    CHECK(bench.OnlyGlass());

    REQUIRE(bench.surface->SetRenderOpacity(0));
    REQUIRE(bench.Paint());
    CHECK(bench.batch.Glass().IsEmpty());
    CHECK(bench.batch.Commands().IsEmpty());
}

// 잘못된 반경·스타일·brush는 InvalidArgument이고 이전 값을 지킨다.
TEST(UiFramework_GlassSurfaceRejectsInvalidValues) {
    SystemAllocator allocator;
    GlassSurface surface(allocator);
    REQUIRE(surface.SetCornerRadius(SurfaceRadius));
    CHECK(surface.SetCornerRadius({1, -1, 1, 1}).Error() == ErrorCode::InvalidArgument);
    CHECK(surface.GetCornerRadius() == SurfaceRadius);
    GlassStyle bad;
    bad.rimWidth = -1;
    CHECK(surface.SetStyle(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(surface.IsThemeStyle());
    CHECK(surface.GetStyle() == GlassStyle{});
    Brush broken = Brush::RoundedBox({1, 1, 1, 1}, 4);
    broken.outline.width = -2;
    CHECK(surface.SetLowQualityFallbackBrush(broken).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
