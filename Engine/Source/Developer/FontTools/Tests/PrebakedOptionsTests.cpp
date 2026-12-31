#include "../Private/Prebaked/PrebakedOptions.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <FontTools/PrebakedFontOptionIssue.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace prebaked_options_tests_file {

// 미리 구운 글꼴의 옵션이다(Docs/Design/Font 16.3·16.6·16.7절).

namespace {

using namespace rocks::prebaked_font;

// 기본값에서 change만 바꾼 옵션을 검사한다. settings는 나온 값이다.
template <class Change>
ErrorCode Resolve(Change&& change, BakeSettings& settings) noexcept {
    SystemAllocator allocator;
    PrebakedFontImportOptions options(allocator);
    change(options);
    auto resolved = ResolveSettings(options, settings);
    return resolved ? ErrorCode::None : resolved.Error();
}

template <class Change>
bool Accepts(Change&& change) noexcept {
    BakeSettings settings;
    return Resolve(change, settings) == ErrorCode::None;
}

// 칸 하나의 범위다. 양 끝은 받고 바로 밖은 거부한다.
struct IntegerRange {
    int32& (*field)(PrebakedFontImportOptions&) noexcept;
    int32 minimum;
    int32 maximum;
};

bool KeepsRange(const IntegerRange& range, bool distanceField) noexcept {
    const auto accepts = [&](int32 value) noexcept {
        return Accepts([&](PrebakedFontImportOptions& options) noexcept {
            options.distanceFieldAlpha = distanceField;
            range.field(options) = value;
        });
    };
    return accepts(range.minimum) && accepts(range.maximum) && !accepts(range.minimum - 1) &&
           !accepts(range.maximum + 1) && !accepts(NumericLimits<int32>::Min()) &&
           !accepts(NumericLimits<int32>::Max());
}

} // namespace

TEST(PrebakedOptions_Ranges) {
    using Options = PrebakedFontImportOptions;
    const IntegerRange ranges[] = {
        {[](Options& o) noexcept -> int32& { return o.subFaceIndex; }, 0, 65535},
        {[](Options& o) noexcept -> int32& { return o.height; }, 1, 1024},
        {[](Options& o) noexcept -> int32& { return o.pageWidth; }, 4, 8192},
        {[](Options& o) noexcept -> int32& { return o.pageMaxHeight; }, 4, 8192},
        {[](Options& o) noexcept -> int32& { return o.padding.x; }, 0, 256},
        {[](Options& o) noexcept -> int32& { return o.padding.y; }, 0, 256},
        {[](Options& o) noexcept -> int32& { return o.extendBox.top; }, 0, 1024},
        {[](Options& o) noexcept -> int32& { return o.extendBox.bottom; }, 0, 1024},
        {[](Options& o) noexcept -> int32& { return o.extendBox.left; }, 0, 1024},
        {[](Options& o) noexcept -> int32& { return o.extendBox.right; }, 0, 1024},
        {[](Options& o) noexcept -> int32& { return o.kerning; }, -1024, 1024},
    };
    for (const IntegerRange& range : ranges) {
        CHECK(KeepsRange(range, false));
    }

    CHECK(KeepsRange({[](Options& o) noexcept -> int32& { return o.distanceFieldScale; }, 2, 64},
                     true));
}

TEST(PrebakedOptions_FloatsAreFinite) {
    using Options = PrebakedFontImportOptions;
    float& (*const channels[])(Options&) noexcept = {
        [](Options& o) noexcept -> float& { return o.foregroundColor.r; },
        [](Options& o) noexcept -> float& { return o.foregroundColor.g; },
        [](Options& o) noexcept -> float& { return o.foregroundColor.b; },
        [](Options& o) noexcept -> float& { return o.foregroundColor.a; },
    };
    constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
    constexpr float Infinite = platform::PlatformMath::Infinity<float>();
    for (const auto channel : channels) {
        const auto accepts = [&](float value) noexcept {
            return Accepts([&](Options& options) noexcept { channel(options) = value; });
        };
        CHECK(accepts(0.0f) && accepts(1.0f));
        CHECK(!accepts(-0.01f) && !accepts(1.01f) && !accepts(NotANumber) && !accepts(Infinite) &&
              !accepts(-Infinite));
    }

    const auto acceptsRadius = [&](float value) noexcept {
        return Accepts([&](Options& options) noexcept {
            options.distanceFieldAlpha = true;
            options.distanceFieldScanRadiusScale = value;
        });
    };
    CHECK(acceptsRadius(0.0f) && acceptsRadius(4.0f));
    CHECK(!acceptsRadius(-0.01f) && !acceptsRadius(4.01f) && !acceptsRadius(NotANumber) &&
          !acceptsRadius(Infinite));
}

// 거리장을 껐으면 거리장의 칸은 보지 않는다. 모르는 문자 집합은 거부한다.
TEST(PrebakedOptions_IgnoresUnusedDistanceFieldValues) {
    CHECK(Accepts([](PrebakedFontImportOptions& options) noexcept {
        options.distanceFieldScale = -5;
        options.distanceFieldScanRadiusScale = platform::PlatformMath::QuietNaN<float>();
    }));
    CHECK(!Accepts([](PrebakedFontImportOptions& options) noexcept {
        options.characterSet = static_cast<FontImportCharacterSet>(3);
    }));
}

TEST(PrebakedOptions_Mask) {
    BakeSettings settings;
    REQUIRE(Resolve(
                [](PrebakedFontImportOptions& options) noexcept {
                    options.height = 24;
                    options.antialiasing = false;
                    options.pageWidth = 253;
                    options.pageMaxHeight = 8189;
                    options.padding.x = 0;
                    options.padding.y = 3;
                    options.characterSet = FontImportCharacterSet::Symbol;
                    options.alphaOnly = true;
                },
                settings) == ErrorCode::None);
    CHECK(settings.height == 24 && settings.scale == 1 && !settings.antialiasing &&
          settings.hinting && settings.symbolCharacters && settings.alphaOnly &&
          !settings.distanceField);
    // 4의 배수로 올린다. 간격은 준 대로다.
    CHECK(settings.pageWidth == 256 && settings.pageMaxHeight == 8192 && settings.paddingX == 0 &&
          settings.paddingY == 3 && settings.marginX == 0 && settings.marginY == 0 &&
          settings.distanceFieldRadius == 0.0f);

    // 그림자의 검정을 담을 채널이 필요하다.
    REQUIRE(Resolve(
                [](PrebakedFontImportOptions& options) noexcept {
                    options.alphaOnly = true;
                    options.dropShadow = true;
                },
                settings) == ErrorCode::None);
    CHECK(!settings.alphaOnly && settings.dropShadow);
}

TEST(PrebakedOptions_DistanceField) {
    struct Row {
        int32 height;
        int32 scale;
        float radiusScale;
        int32 usedScale;
        float radius;
    };
    for (const Row& row : {
             Row{32, 16, 1.0f, 16, 16.0f},
             // 2의 거듭제곱으로 올린다.
             Row{32, 3, 1.0f, 4, 16.0f},
             Row{32, 33, 0.5f, 64, 8.0f},
             // 반경은 1–32화소다.
             Row{32, 2, 0.0f, 2, 1.0f},
             Row{512, 8, 1.0f, 8, 32.0f},
             Row{64, 64, 1.0f, 64, 32.0f},
         }) {
        BakeSettings settings;
        REQUIRE(Resolve(
                    [&](PrebakedFontImportOptions& options) noexcept {
                        options.distanceFieldAlpha = true;
                        options.height = row.height;
                        options.distanceFieldScale = row.scale;
                        options.distanceFieldScanRadiusScale = row.radiusScale;
                        options.antialiasing = false;
                        options.dropShadow = true;
                        options.padding.x = 1;
                        options.padding.y = 9;
                    },
                    settings) == ErrorCode::None);
        CHECK(settings.scale == row.usedScale && settings.distanceFieldRadius == row.radius);
        CHECK(settings.antialiasing && !settings.hinting && settings.alphaOnly &&
              !settings.dropShadow && settings.distanceField);
        CHECK(settings.paddingX == 4 && settings.paddingY == 9 && settings.marginX == 2 &&
              settings.marginY == 4);
    }

    // 큰 그림의 em은 4,096 화소까지다.
    const auto accepts = [](int32 height, int32 scale) noexcept {
        return Accepts([&](PrebakedFontImportOptions& options) noexcept {
            options.distanceFieldAlpha = true;
            options.height = height;
            options.distanceFieldScale = scale;
        });
    };
    CHECK(accepts(64, 64) && !accepts(65, 64) && accepts(1024, 4) && !accepts(1024, 5));
}

// 편집기가 굽기 전에 보일 까닭이다. 처음 잘못 하나를 자리와 함께 준다.
TEST(PrebakedOptions_Check) {
    using Kind = PrebakedFontOptionIssue::Kind;
    SystemAllocator allocator;
    PrebakedFontImportOptions options(allocator);
    CHECK(CheckPrebakedFontOptions(options).kind == Kind::None);

    options.padding.y = 257;
    PrebakedFontOptionIssue issue = CheckPrebakedFontOptions(options);
    CHECK(issue.kind == Kind::OutOfRange && issue.option == "padding.y" && issue.value == 257.0 &&
          issue.minimum == 0 && issue.maximum == 256);
    options.padding.y = 1;

    options.characterSet = static_cast<FontImportCharacterSet>(3);
    CHECK(CheckPrebakedFontOptions(options).kind == Kind::UnknownCharacterSet);
    options.characterSet = FontImportCharacterSet::Default;

    // 배율은 64로 올라가고, 높이 100에는 32까지 쓸 수 있다.
    options.distanceFieldAlpha = true;
    options.height = 100;
    options.distanceFieldScale = 33;
    issue = CheckPrebakedFontOptions(options);
    CHECK(issue.kind == Kind::ScaleTooLarge && issue.option == "distanceFieldScale" &&
          issue.value == 64.0 && issue.maximum == 32);
    options.distanceFieldAlpha = false;
    CHECK(CheckPrebakedFontOptions(options).kind == Kind::None);

    REQUIRE(options.characters.TryAssign("\xC3"));
    CHECK(CheckPrebakedFontOptions(options).kind == Kind::InvalidCharacters);
    options.characters.Clear();

    REQUIRE(options.unicodeRanges.TryPushBack(FontCodePointRange(0x41, 0x41)));
    REQUIRE(options.unicodeRanges.TryPushBack(FontCodePointRange(0x10000, 0x10FFFF)));
    CHECK(CheckPrebakedFontOptions(options).kind == Kind::None);
    REQUIRE(options.unicodeRanges.TryPushBack(FontCodePointRange(0x42, 0x41)));
    issue = CheckPrebakedFontOptions(options);
    CHECK(issue.kind == Kind::InvalidRange && issue.item == 2);
    options.unicodeRanges[2] = FontCodePointRange(0x41, 0x110000);
    CHECK(CheckPrebakedFontOptions(options).kind == Kind::InvalidRange);
}

} // namespace prebaked_options_tests_file
