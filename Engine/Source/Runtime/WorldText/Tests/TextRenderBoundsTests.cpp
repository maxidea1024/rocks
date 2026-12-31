#include "TextRenderBench.h"

#include <Font/Font.generated.h>
#include <Font/FontBoundsData.h>
#include <Font/PrebakedFontReading.h>
#include <World/ComponentAssetBoundsSource.h>

// 글꼴을 읽기 전에 월드 글자의 크기를 셈하는 시험이다(Docs/Design/Font 18.5절 "경계").
namespace text_render_bounds_tests_file {

using namespace rocks;
using namespace rocks::text_render_test;

namespace {

// 글꼴 하나의 값을 아는 곳이다. 레벨 저장이 에셋을 읽는 자리다.
class FontSource final : public ComponentAssetBoundsSource {
public:
    explicit FontSource(Allocator& allocator) noexcept : allocator_(allocator), data_(allocator) {
    }

    // fonts의 글꼴 id를 읽는다.
    bool Know(TestFonts& fonts, uint64 id) noexcept {
        asset_ = asset_test::FixedId(id);
        auto problem = ReadPrebakedFontMetrics(fonts.Registry(), fonts.Registry().OwnerAccess(),
                                               fonts.FontObject(id), allocator_, data_.metrics);
        return problem.IsOk();
    }

    bool Find(const AssetId&, ComponentBounds&) noexcept override {
        return false;
    }

    const AssetBoundsData* FindData(const AssetId& asset, TypeId type) noexcept override {
        ++asked;
        CHECK(type == GeneratedType<Font>::Id());
        return asset == asset_ ? &data_ : nullptr;
    }

    uint32 asked = 0;

private:
    Allocator& allocator_;
    AssetId asset_;
    FontBoundsData data_;
};

bool FindBounds(TextBench& bench, ComponentAssetBoundsSource& source,
                ComponentBounds& bounds) noexcept {
    bool found = false;
    return bench.Do([&](TextRenderComponent& text) noexcept {
        found = text.TryWorldBoundsFromAssets(source, bounds);
    }) && found;
}

} // namespace

// 읽기 전에 셈한 상자가 읽은 뒤의 상자와 bit까지 같다. 읽은 뒤에는 묻지 않는다.
TEST(TextRenderBounds_MatchTheLoadedFont) {
    TextBench bench;
    REQUIRE(bench.Begin() && bench.SetFont(TestFonts::Plain) && bench.SetText("AB\nxA"));
    REQUIRE(bench.Do([](TextRenderComponent& text) noexcept {
        text.SetHorizontalAlignment(TextRenderHorizontalAlignment::Center);
        text.SetVerticalAlignment(TextRenderVerticalAlignment::TextCenter);
        CHECK(text.SetXScale(-2.0f) && text.SetRelativeScale(Vec3d(1.0, 0.5, 3.0)));
    }));
    CHECK(bench.Bounds().boxExtent == Vec3d());

    FontSource source(bench.rig.allocator);
    REQUIRE(source.Know(bench.fonts, TestFonts::Plain));
    ComponentBounds before;
    REQUIRE(FindBounds(bench, source, before));
    CHECK(before.boxExtent.y > 0.0 && before.boxExtent.z > 0.0 && source.asked == 1);

    // 다른 자리에 놓은 상자도 같다.
    const Transform moved(Quatd::Identity(), Vec3d(100.0, 20.0, -5.0), Vec3d(1.0, 2.0, 1.0));
    ComponentBounds movedBefore;
    REQUIRE(bench.Do([&](TextRenderComponent& text) noexcept {
        CHECK(text.TryBoundsFromAssets(moved, source, movedBefore));
    }));

    REQUIRE(bench.Settle());
    const ComponentBounds after = bench.Bounds();
    CHECK(before.origin == after.origin && before.boxExtent == after.boxExtent &&
          before.sphereRadius == after.sphereRadius);
    source.asked = 0;
    CHECK(!FindBounds(bench, source, before) && source.asked == 0);
    REQUIRE(bench.Do([&](TextRenderComponent& text) noexcept {
        const ComponentBounds movedAfter = text.CalcBounds(moved);
        CHECK(movedBefore.origin == movedAfter.origin &&
              movedBefore.boxExtent == movedAfter.boxExtent);
    }));
}

// 글꼴을 바꾸는 동안에는 새 글꼴의 크기를 묻는다. 화면은 아직 앞 글꼴이다.
TEST(TextRenderBounds_AskForTheFontBeingLoaded) {
    TextBench bench;
    REQUIRE(bench.Begin() && bench.SetFont(TestFonts::Plain) && bench.Settle());
    const ComponentBounds plain = bench.Bounds();
    REQUIRE(bench.SetFont(TestFonts::Tall));
    CHECK(bench.Bounds().boxExtent == plain.boxExtent);

    FontSource source(bench.rig.allocator);
    REQUIRE(source.Know(bench.fonts, TestFonts::Tall));
    ComponentBounds tall;
    REQUIRE(FindBounds(bench, source, tall));
    CHECK(!(tall.boxExtent == plain.boxExtent));
    REQUIRE(bench.Settle());
    CHECK(bench.Bounds().boxExtent == tall.boxExtent);
}

// 글꼴이 없거나 모르는 글꼴이면 거짓이고 자리의 점이다. 그릴 수 없는 글꼴의 크기는 0이다.
TEST(TextRenderBounds_UnknownFontsHaveNoSize) {
    TextBench bench;
    REQUIRE(bench.Begin());
    FontSource source(bench.rig.allocator);
    REQUIRE(source.Know(bench.fonts, TestFonts::Broken));
    ComponentBounds bounds;
    CHECK(!FindBounds(bench, source, bounds) && source.asked == 0);

    REQUIRE(bench.SetFont(TestFonts::Plain));
    CHECK(!FindBounds(bench, source, bounds) && source.asked == 1);

    REQUIRE(bench.SetFont(TestFonts::Broken));
    REQUIRE(FindBounds(bench, source, bounds));
    CHECK(bounds.boxExtent == Vec3d());
}

} // namespace text_render_bounds_tests_file
