#include "ToolElementsTestShaper.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <ToolElements/Controls/Timeline.h>
#include <ToolElements/Inputs/TransformInputBox.h>
#include <UiCore/PaintList.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Tests/BasicsBench.h>

// 경로 표시·변환 입력·시간 막대의 여백·반경은 테마 키를 따른다(Docs/Design/UiToolkit 42.7절
// UWS3a3). ToolElements 앱처럼 EditorStyle을 활성 집합으로 두고 그 집합에 값을 넣는다.

namespace rocks::ui {

namespace {

constexpr float EditorPartTestFontSize = 10.0f;
// 변환 입력 세 행이 제 폭을 받는 시험 화면이다(기본 100x100은 좁다).
constexpr Vec2 EditorPartTestView{640, 200};

struct ThemeBench {
    explicit ThemeBench(const SharedPtr<StyleRegistry>& registry) noexcept {
        bench.app.SetStyleRegistry(registry);
    }

    bool Frame() noexcept {
        bench.app.BeginFrame();
        return static_cast<bool>(
            bench.app.UpdatePaintCache(Geometry::Root(EditorPartTestView, {}), 1));
    }

    BasicsBench bench;
};

} // namespace

TEST(ToolElements_BreadcrumbButtonPaddingFollowsTheme) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(shaper && registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    auto trail = SharedPtr<Breadcrumb>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(trail);
    ThemeBench theme(registry.Value());
    REQUIRE(theme.bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(trail.Value()->Initialize(EditorPartTestFontSize));
    REQUIRE(trail.Value()->PushCrumb("All", 1));
    REQUIRE(theme.bench.Make(trail.Value()));
    REQUIRE(theme.Frame());
    const Vec4 padding = DefaultMetricValue(BreadcrumbButtonPaddingMetric);
    CHECK(trail.Value()->CrumbButton(0)->GetContentPadding() == padding);
    REQUIRE(editor->Set<Vec4>(BreadcrumbButtonPaddingMetric.name, Vec4(6, 1, 6, 1)));
    REQUIRE(theme.Frame());
    // 있던 조각도, 뒤에 더한 조각도 새 값이다.
    CHECK(trail.Value()->CrumbButton(0)->GetContentPadding() == Vec4(6, 1, 6, 1));
    REQUIRE(trail.Value()->PushCrumb("Content", 2));
    CHECK(trail.Value()->CrumbButton(1)->GetContentPadding() == Vec4(6, 1, 6, 1));
    theme.bench.app.Shutdown();
}

TEST(ToolElements_TransformInputSpacingFollowsTheme) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(shaper && registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    auto box = SharedPtr<TransformInputBox>::TryMake(allocator, allocator, shaper, Platform{});
    REQUIRE(box);
    ThemeBench theme(registry.Value());
    REQUIRE(theme.bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(box.Value()->Initialize({.fontSize = EditorPartTestFontSize}));
    REQUIRE(theme.bench.Make(box.Value()));
    REQUIRE(theme.Frame());
    const auto top = [&box](TransformRow row) noexcept {
        return box.Value()->RowValue(row)->Parent()->GetGeometry().render.Apply({}).y;
    };
    const auto bottom = [&box](TransformRow row) noexcept {
        const Element& line = *box.Value()->RowValue(row)->Parent();
        return line.GetGeometry().render.Apply({}).y + line.GetGeometry().size.y;
    };
    const auto left = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x;
    };
    // 행 사이는 모두 같은 간격이다(첫 행 위에는 없다).
    const float gap = DefaultMetricValue(TransformInputBoxRowGapMetric);
    CHECK(top(TransformRow::Rotation) - bottom(TransformRow::Location) == gap);
    CHECK(top(TransformRow::Scale) - bottom(TransformRow::Rotation) == gap);
    CHECK(left(*box.Value()->RowValue(TransformRow::Location)->Parent()) ==
          left(*box.Value()->RowValue(TransformRow::Scale)->Parent()));
    const float valueLeft = left(*box.Value()->RowValue(TransformRow::Location));
    const Vec4 name = DefaultMetricValue(TransformInputBoxNamePaddingMetric);
    REQUIRE(editor->Set<float>(TransformInputBoxRowGapMetric.name, 5.0f));
    REQUIRE(editor->Set<Vec4>(TransformInputBoxNamePaddingMetric.name,
                              Vec4(name.x, name.y, name.z + 4, name.w)));
    REQUIRE(theme.Frame());
    CHECK(top(TransformRow::Rotation) - bottom(TransformRow::Location) == 5.0f);
    CHECK(top(TransformRow::Scale) - bottom(TransformRow::Rotation) == 5.0f);
    // 이름 칸 오른쪽 +4는 값 칸 왼쪽 +4다.
    CHECK(left(*box.Value()->RowValue(TransformRow::Location)) == valueLeft + 4);
    theme.bench.app.Shutdown();
}

TEST(ToolElements_TimelineRadiusAndMarkGapFollowTheme) {
    SystemAllocator allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    auto timeline = SharedPtr<Timeline>::TryMake(allocator, allocator);
    REQUIRE(timeline);
    ThemeBench theme(registry.Value());
    REQUIRE(theme.bench.app.SetAppStyle(EditorStyleName));
    const TimelineMark marks[] = {{0.5f, LinearColor{1, 0, 0, 1}}};
    REQUIRE(timeline.Value()->SetMarks(marks));
    REQUIRE(theme.bench.Make(timeline.Value()));
    REQUIRE(theme.Frame());
    // 바탕은 첫 상자, 표지는 눈금 그림의 마지막 상자다.
    const auto paint = [&]() noexcept {
        PaintList background(allocator);
        PaintList ruler(allocator);
        const bool painted = timeline.Value()->OnPaint(background, 0) &&
                             timeline.Value()->ChildAt(0)->OnPaint(ruler, 0);
        struct Shot {
            bool painted;
            Vec4 radius;
            float markTop;
        };
        if (!painted || background.Boxes().IsEmpty() || ruler.Boxes().IsEmpty()) {
            return Shot{false, {}, 0};
        }

        const PaintBox& mark = ruler.Boxes()[ruler.Boxes().Size() - 1];
        return Shot{true, background.Boxes()[0].cornerRadius, mark.geometry.render.Apply({}).y};
    };
    const auto before = paint();
    REQUIRE(before.painted);
    const float radius = DefaultMetricValue(TimelineCornerRadiusMetric);
    CHECK(before.radius == Vec4(radius, radius, radius, radius));
    REQUIRE(editor->Set<float>(TimelineCornerRadiusMetric.name, radius + 3));
    REQUIRE(editor->Set<float>(TimelineMarkGapMetric.name,
                               DefaultMetricValue(TimelineMarkGapMetric) + 2));
    REQUIRE(theme.Frame());
    const auto after = paint();
    REQUIRE(after.painted);
    CHECK(after.radius == Vec4(radius + 3, radius + 3, radius + 3, radius + 3));
    CHECK(after.markTop == before.markTop + 2);
    theme.bench.app.Shutdown();
}

} // namespace rocks::ui
