#include "../Private/Home/HomeTile.h"
#include "ShellNotificationTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Geometry.h>

// 홈 화면과 New Project 창이 함께 쓰는 타일 시험이다(Docs/Design/RocksStrata 43.4.1절 6·43.4.3절
// 2): 엔진 버전 줄의 자리, 버전이 없는 템플릿 타일, 타일 다시 쓰기.
namespace home_tile_tests_file {

using namespace rocks;
using namespace rocks::editor;
using shell_notification_test::NotificationTestShaper;

namespace {

// 이름 칸 안쪽 자리다(바깥 여백 2 + 그림 102 + 안 여백 3, 아래 그림자 자리 5).
constexpr float NameTop = 107.0f;
constexpr float NameBottom = HomeTileHeight - 10.0f;

struct Bench {
    Bench() noexcept {
        auto shaper = SharedPtr<NotificationTestShaper>::TryMake(allocator, allocator);
        REQUIRE(shaper);
        auto made = SharedPtr<HomeTile>::TryMake(allocator, allocator,
                                                 SharedPtr<ui::TextShaper>(shaper.Value()));
        REQUIRE(made);
        tile = made.Value();
        REQUIRE(tile->Initialize());
    }

    bool Bind(StringView name, StringView version) noexcept {
        HomeTile::Content content;
        content.name = Text::FromValue(name);
        if (!version.IsEmpty()) {
            content.version = Text::FromValue(version);
        }

        return tile->Bind({.key = 1}, content).IsOk() && tile->Prepass(1).IsOk() &&
               tile->ArrangeIfNeeded(ui::Geometry::Root({HomeTileWidth, HomeTileHeight}, {}))
                   .IsOk();
    }

    Box2<float> Bounds(const ui::TextLabel& label) const noexcept {
        auto bounds = label.GetGeometry().WindowBounds();
        CHECK(bounds);
        return bounds ? bounds.Value() : Box2<float>{};
    }

    SystemAllocator allocator;
    SharedPtr<HomeTile> tile;
};

} // namespace

TEST(HomeTile_VersionSitsAtTheBottomOfTheNameArea) {
    Bench bench;
    REQUIRE(bench.Bind("Harbor", "1.0"));
    CHECK(bench.tile->VersionLabel()->GetText() == "1.0");
    CHECK(bench.tile->VersionLabel()->GetVisibility() == ui::Visibility::HitTestInvisible);
    const Box2<float> name = bench.Bounds(*bench.tile->NameLabel());
    const Box2<float> version = bench.Bounds(*bench.tile->VersionLabel());
    CHECK(name.min.y == NameTop);
    CHECK(version.max.y == NameBottom);
    CHECK(version.min.y > name.max.y);
}

TEST(HomeTile_TemplateTileHasNoVersionLine) {
    Bench bench;
    // 템플릿 타일은 버전이 없다. 묶기가 실패하면 창의 화면이 통째로 멈춘다.
    REQUIRE(bench.Bind("Foundation", {}));
    CHECK(bench.tile->NameLabel()->GetText() == "Foundation");
    CHECK(bench.tile->VersionLabel()->GetVisibility() == ui::Visibility::Collapsed);

    // 여러 줄 이름은 버전 줄과 그 위 여백까지 쓴다.
    const StringView longName = "One Two Three Four Five Six Seven Eight Nine Ten Eleven Twelve";
    REQUIRE(bench.Bind(longName, {}));
    CHECK(bench.Bounds(*bench.tile->NameLabel()).max.y == NameBottom);
    REQUIRE(bench.Bind(longName, "1.0"));
    CHECK(bench.Bounds(*bench.tile->NameLabel()).max.y <
          bench.Bounds(*bench.tile->VersionLabel()).min.y);
}

TEST(HomeTile_ReusedTileTakesTheNewVersion) {
    Bench bench;
    REQUIRE(bench.Bind("Harbor", "1.0"));
    REQUIRE(bench.Bind("Foundation", {}));
    CHECK(bench.tile->VersionLabel()->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(bench.Bind("Harbor", "2.0"));
    CHECK(bench.tile->VersionLabel()->GetVisibility() == ui::Visibility::HitTestInvisible);
    CHECK(bench.tile->VersionLabel()->GetText() == "2.0");
    CHECK(bench.Bounds(*bench.tile->VersionLabel()).max.y == NameBottom);
}

} // namespace home_tile_tests_file
