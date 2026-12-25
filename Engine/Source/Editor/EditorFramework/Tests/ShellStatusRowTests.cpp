#include "../Private/Shell/ShellStatusRow.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

// 상태 표시줄 줄 배치 시험이다(Docs/Design/RocksStrata 44.4.5 11).
using namespace rocks;

namespace shell_status_row_tests_file {

using editor::ShellStatusRow;

namespace {

constexpr float StatusRowHeight = 32.0f;
constexpr float DrawersWidth = 100.0f;
constexpr float StatusWidth = 40.0f;
constexpr float ToolBarWidth = 200.0f;
constexpr float ProgressWidth = 60.0f;
constexpr float FixedWidth = DrawersWidth + ProgressWidth;

struct StatusRowBench {
    SystemAllocator allocator;
    SharedPtr<ShellStatusRow> row;
    SharedPtr<ui::Frame> drawers;
    SharedPtr<ui::Frame> status;
    SharedPtr<ui::Frame> toolBar;
    SharedPtr<ui::Frame> progress;
    ui::Application app{allocator};

    ~StatusRowBench() noexcept {
        app.SetRoot({});
    }

    bool Make() noexcept {
        struct {
            SharedPtr<ui::Frame>* out;
            float width;
        } parts[] = {{&drawers, DrawersWidth},
                     {&status, StatusWidth},
                     {&toolBar, ToolBarWidth},
                     {&progress, ProgressWidth}};
        for (auto& part : parts) {
            auto made = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
            if (!made) {
                return false;
            }

            made.Value()->SetDesiredSize({part.width, StatusRowHeight});
            *part.out = made.Value();
        }

        auto made = SharedPtr<ShellStatusRow>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        row = made.Value();
        app.SetRoot(row);
        return static_cast<bool>(row->Initialize(
            {.drawers = drawers, .status = status, .toolBar = toolBar, .progress = progress}));
    }

    bool Layout(float width) noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(ui::Geometry::Root({width, StatusRowHeight}, {}), 1));
    }
};

float WidthOf(const SharedPtr<ui::Frame>& part) noexcept {
    return part->GetGeometry().size.x;
}

float LeftOf(const SharedPtr<ui::Frame>& part) noexcept {
    return part->GetGeometry().render.Apply({}).x;
}

} // namespace

// 넓으면 상태 글이 남는 폭을 받고, 좁아지면 상태 글, 도구 막대, 진행 영역 순으로 준다. 도구
// 막대는 일부만 남기지 않는다. 서랍 단추는 그대로다.
TEST(ShellStatusRow_ShrinksStatusToolBarThenProgress) {
    StatusRowBench bench;
    REQUIRE(bench.Make());
    CHECK(bench.row->Initialize({}).Error() == ErrorCode::AlreadyExists);

    constexpr float Wide = 800.0f;
    REQUIRE(bench.Layout(Wide));
    CHECK(WidthOf(bench.status) == Wide - FixedWidth - ToolBarWidth);
    CHECK(WidthOf(bench.toolBar) == ToolBarWidth);
    CHECK(LeftOf(bench.status) == DrawersWidth);
    CHECK(LeftOf(bench.progress) == Wide - ProgressWidth);

    // 상태 글이 남은 만큼만 받는다.
    constexpr float Left = 10.0f;
    REQUIRE(bench.Layout(FixedWidth + ToolBarWidth + Left));
    CHECK(WidthOf(bench.status) == Left);
    CHECK(WidthOf(bench.toolBar) == ToolBarWidth);

    // 그다음은 도구 막대가 빠지고 그 자리는 상태 글이 받는다. 진행 영역은 창 안에 남는다.
    constexpr float Narrow = FixedWidth + ToolBarWidth * 0.5f;
    REQUIRE(bench.Layout(Narrow));
    CHECK(WidthOf(bench.status) == ToolBarWidth * 0.5f);
    CHECK(WidthOf(bench.toolBar) == 0.0f);
    CHECK(WidthOf(bench.progress) == ProgressWidth);
    CHECK(LeftOf(bench.progress) == Narrow - ProgressWidth);

    // 마지막으로 진행 영역이 줄어 창 안에 남는다.
    constexpr float Narrowest = DrawersWidth + ProgressWidth * 0.5f;
    REQUIRE(bench.Layout(Narrowest));
    CHECK(WidthOf(bench.drawers) == DrawersWidth);
    CHECK(WidthOf(bench.status) == 0.0f);
    CHECK(WidthOf(bench.toolBar) == 0.0f);
    CHECK(WidthOf(bench.progress) == ProgressWidth * 0.5f);
    CHECK(LeftOf(bench.progress) == DrawersWidth);

    // 서랍보다 좁으면 진행 영역 폭은 0이다(음수가 되지 않는다).
    REQUIRE(bench.Layout(DrawersWidth * 0.5f));
    CHECK(WidthOf(bench.progress) == 0.0f);
}

// 서랍은 없을 수 있고 나머지 칸은 있어야 한다. 접힌 칸은 자리를 받지 않는다.
TEST(ShellStatusRow_SkipsMissingAndCollapsedParts) {
    StatusRowBench bench;
    REQUIRE(bench.Make());
    auto made = SharedPtr<ShellStatusRow>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(made);
    CHECK(made.Value()->Initialize({}).Error() == ErrorCode::InvalidArgument);
    CHECK(made.Value()->ChildCount() == 0);

    bench.progress->SetVisibility(ui::Visibility::Collapsed);
    constexpr float Width = 500.0f;
    REQUIRE(bench.Layout(Width));
    CHECK(WidthOf(bench.status) == Width - DrawersWidth - ToolBarWidth);
    CHECK(LeftOf(bench.toolBar) == Width - ToolBarWidth);
}

} // namespace shell_status_row_tests_file
