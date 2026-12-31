#include "FontAssetScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 글꼴 에셋의 검사 시험이다(Docs/Design/Font 4.3.1절). 규칙마다 바른 경계 값과 잘못된 값을 본다.
using namespace rocks;
namespace font_validation_tests_file {

namespace {

using font_test::FontAssetScene;
using Kind = FontIssue::Kind;
using Part = FontIssue::Part;

const float Infinity = NumericLimits<float>::Max() * 2.0f;

bool Same(const Array<FontIssue>& issues, Span<const FontIssue> expected) noexcept {
    if (issues.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (!(issues[index] == expected[index])) {
            return false;
        }
    }

    return true;
}

template <usize Count>
bool IssuesAre(FontAssetScene& scene, const FontIssue (&expected)[Count]) noexcept {
    return Same(scene.Issues(), Span<const FontIssue>(expected, Count));
}

bool HasNoIssues(FontAssetScene& scene) noexcept {
    return scene.Issues().IsEmpty();
}

// face 수를 알고 "Regular" entry 하나가 있는, 잘못이 없는 글꼴이다.
struct ValidFont : FontAssetScene {
    ValidFont() noexcept {
        if (ready) {
            EditFace().subFaceCount = 2;
            AddDefaultEntry("Regular");
        }
    }
};

} // namespace

TEST(FontValidation_EmptyFontNeedsADefaultTypeface) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    CHECK(IssuesAre(scene, {{Kind::EmptyDefaultTypeface, Part::DefaultTypeface}}));
    // 엔진 기본 글꼴을 쓰면 이 에셋의 조합을 보지 않는다.
    scene.EditFont().runtimeSource = FontRuntimeSource::DefaultStyle;
    CHECK(HasNoIssues(scene));
    scene.EditFont().runtimeSource = FontRuntimeSource::Asset;
    scene.EditFont().cacheType = FontCacheType::Prebaked;
    CHECK(HasNoIssues(scene));
    CHECK(scene.ready);
}

TEST(FontValidation_EntriesNeedDistinctNamesAndReadableFaces) {
    ValidFont scene;
    REQUIRE(scene.ready);
    CHECK(HasNoIssues(scene));
    // 마지막 번호는 바르다.
    scene.AddDefaultEntry("Bold", 1);
    CHECK(HasNoIssues(scene));
    scene.AddDefaultEntry("Regular", 0);
    scene.AddDefaultEntry("Italic", 2);
    scene.AddDefaultEntry("Light", -1);
    scene.AddEntry<Font>(scene.font, scene.EditFont().compositeFont.defaultTypeface, "Thin", {});
    CHECK(IssuesAre(scene, {{Kind::RepeatedEntryName, Part::DefaultTypeface, 0, 2},
                            {Kind::SubFaceOutOfRange, Part::DefaultTypeface, 0, 3},
                            {Kind::SubFaceOutOfRange, Part::DefaultTypeface, 0, 4},
                            {Kind::UnreadableFace, Part::DefaultTypeface, 0, 5}}));
    CHECK(scene.ready);
}

// 수를 모르면 검사하지 못했다고 알린다. 음수는 그래도 잘못이다.
TEST(FontValidation_UnknownFaceCountIsANotice) {
    ValidFont scene;
    REQUIRE(scene.ready);
    scene.EditFace().subFaceCount = 0;
    scene.AddDefaultEntry("Bold", -1);
    CHECK(IssuesAre(scene, {{Kind::SubFaceCountUnknown, Part::DefaultTypeface, 0, 0},
                            {Kind::SubFaceOutOfRange, Part::DefaultTypeface, 0, 1}}));
    CHECK(!IsFontError(Kind::SubFaceCountUnknown));
    CHECK(IsFontError(Kind::SubFaceOutOfRange));
    CHECK(scene.ready);
}

TEST(FontValidation_FallbackMayBeEmptyButNotBroken) {
    ValidFont scene;
    REQUIRE(scene.ready);
    FallbackFontDesc& fallback = scene.EditFont().compositeFont.fallbackTypeface;
    for (float scaling : {0.0f, -1.0f, Infinity, Infinity - Infinity}) {
        fallback.scalingFactor = scaling;
        CHECK(IssuesAre(scene, {{Kind::ScalingNotPositive, Part::FallbackTypeface}}));
    }

    fallback.scalingFactor = NumericLimits<float>::Min();
    scene.AddEntry<Font>(scene.font, fallback.typeface, "Regular", {});
    // 이름은 typeface마다 따로 본다.
    CHECK(IssuesAre(scene, {{Kind::UnreadableFace, Part::FallbackTypeface, 0, 0}}));
    CHECK(scene.ready);
}

TEST(FontValidation_SubTypefaces) {
    ValidFont scene;
    REQUIRE(scene.ready);
    const ObjectHandle good = scene.AddSub("Good");
    const ObjectHandle bad = scene.AddSub("Bad");
    REQUIRE(scene.ready);
    scene.AddEntry<FontSubTypeface>(good, scene.EditSub(good).typeface, "Regular", scene.face);
    REQUIRE(scene.EditSub(good).characterRanges.TryPushBack(FontCodePointRange(0, 0x10FFFF)));
    REQUIRE(scene.EditSub(good).characterRanges.TryPushBack(FontCodePointRange(0x41, 0x41)));
    REQUIRE(scene.EditSub(good).cultures.TryPushBack(scene.Intern("ko")));
    REQUIRE(scene.EditSub(good).cultures.TryPushBack(scene.Intern("ja")));

    FontSubTypeface& sub = scene.EditSub(bad);
    sub.scalingFactor = 0.0f;
    REQUIRE(sub.characterRanges.TryPushBack(FontCodePointRange(2, 1)));
    REQUIRE(sub.characterRanges.TryPushBack(FontCodePointRange(0, 0x110000)));
    REQUIRE(sub.cultures.TryPushBack(scene.Intern("ko")));
    REQUIRE(sub.cultures.TryPushBack(Name()));
    REQUIRE(sub.cultures.TryPushBack(scene.Intern("ko")));
    // 가리키는 객체가 없는 칸이다.
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(asset_test::WithBorrow<Font>(registry, scene.font, [&](Font& font) noexcept {
        return registry
            .AddReference(registry.OwnerAccess(), scene.font, font.compositeFont.subTypefaces,
                          ObjectHandle())
            .IsOk();
    }));
    CHECK(IssuesAre(scene, {{Kind::EmptySubTypeface, Part::SubTypeface, 1, 0},
                            {Kind::ScalingNotPositive, Part::SubTypeface, 1, 0},
                            {Kind::InvalidCharacterRange, Part::SubTypeface, 1, 0},
                            {Kind::InvalidCharacterRange, Part::SubTypeface, 1, 1},
                            {Kind::EmptyCulture, Part::SubTypeface, 1, 1},
                            {Kind::RepeatedCulture, Part::SubTypeface, 1, 2},
                            {Kind::EmptySubTypeface, Part::SubTypeface, 2, 0}}));
    CHECK(scene.ready);
}

TEST(FontValidation_DefaultSizeStaysInRange) {
    ValidFont scene;
    REQUIRE(scene.ready);
    for (int32 size : {1, 1000}) {
        scene.EditFont().defaultSize = size;
        CHECK(HasNoIssues(scene));
    }

    for (int32 size : {0, 1001, -9}) {
        scene.EditFont().defaultSize = size;
        CHECK(IssuesAre(scene, {{Kind::DefaultSizeOutOfRange, Part::Font}}));
    }

    CHECK(scene.ready);
}

TEST(FontValidation_PrebakedTables) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    scene.AddPage(scene.page);
    REQUIRE(scene.ready);
    Font& font = scene.EditFont();
    font.cacheType = FontCacheType::Prebaked;
    FontCharacter character;
    character.verticalOffset = -3;
    REQUIRE(font.prebaked.characters.TryPushBack(character));
    REQUIRE(font.prebaked.codePointMap.Insert(uint32{0x10FFFF}, uint16{0}));
    CHECK(HasNoIssues(scene));

    scene.AddPage({});
    font.scalingFactor = 0.0f;
    font.prebaked.leading = Infinity;
    character.pageIndex = 2;
    REQUIRE(font.prebaked.characters.TryPushBack(character));
    character.pageIndex = 1;
    character.sizeV = -1;
    REQUIRE(font.prebaked.characters.TryPushBack(character));
    REQUIRE(font.prebaked.codePointMap.Insert(uint32{0x41}, uint16{3}));
    REQUIRE(font.prebaked.codePointMap.Insert(uint32{0x110000}, uint16{0}));
    CHECK(IssuesAre(scene, {{Kind::ScalingNotPositive, Part::Font},
                            {Kind::MetricNotFinite, Part::Prebaked},
                            {Kind::UnreadablePage, Part::Prebaked, 0, 1},
                            {Kind::CharacterPageOutOfRange, Part::Prebaked, 0, 1},
                            {Kind::NegativeCharacterBox, Part::Prebaked, 0, 2},
                            {Kind::InvalidCodePointMapping, Part::Prebaked, 0, 0x41},
                            {Kind::InvalidCodePointMapping, Part::Prebaked, 0, 0x110000}}));
    // OnDemand로 바꾸면 이 칸들을 보지 않는다.
    font.cacheType = FontCacheType::OnDemand;
    CHECK(IssuesAre(scene, {{Kind::EmptyDefaultTypeface, Part::DefaultTypeface}}));
    CHECK(scene.ready);
}

TEST(FontValidation_FaceSettings) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    const ObjectAccessContext& access = scene.Registry().OwnerAccess();
    const auto issuesAre = [&](Span<const FontFaceIssue> expected) noexcept {
        Array<FontFaceIssue> issues(scene.env.allocator);
        if (!ValidateFontFace(scene.Registry(), access, scene.face, issues) ||
            issues.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (issues[index] != expected[index]) {
                return false;
            }
        }

        return true;
    };
    FontFace& face = scene.EditFace();
    CHECK(issuesAre({}));
    face.ascentOverride = 100;
    face.descentOverride = -100;
    face.strikeHeightPercent = 0;
    face.distanceField.sdfPpem = FontDistanceFieldPpem(8, 8, 256);
    CHECK(issuesAre({}));

    // 꺼진 재정의와 거리장도 본다.
    face.ascentOverride = -101;
    face.descentOverride = 101;
    face.strikeHeightPercent = 101;
    face.distanceField.msdfPpem.high = 257;
    const FontFaceIssue all[] = {FontFaceIssue::AscentOutOfRange, FontFaceIssue::DescentOutOfRange,
                                 FontFaceIssue::StrikeHeightOutOfRange,
                                 FontFaceIssue::InvalidDistanceField};
    CHECK(issuesAre(all));
    face.ascentOverride = 0;
    face.descentOverride = 0;
    face.strikeHeightPercent = -1;
    face.distanceField.msdfPpem.high = 56;
    face.distanceField.modeOverride.sdf = static_cast<FontRasterMode>(4);
    const FontFaceIssue two[] = {FontFaceIssue::StrikeHeightOutOfRange,
                                 FontFaceIssue::InvalidDistanceField};
    CHECK(issuesAre(two));
}

// 다른 타입이나 없는 객체는 잘못 목록이 아니라 오류다. 목록은 끝에 더해진다.
TEST(FontValidation_ReportsUnreadableTargetsAsErrors) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    const ObjectAccessContext& access = scene.Registry().OwnerAccess();
    Array<FontIssue> issues(scene.env.allocator);
    auto wrongType = ValidateFont(scene.Registry(), access, scene.face, issues);
    CHECK(!wrongType && wrongType.Error() == ErrorCode::TypeMismatch);
    CHECK(!ValidateFont(scene.Registry(), access, {}, issues));
    CHECK(issues.IsEmpty());
    Array<FontFaceIssue> faceIssues(scene.env.allocator);
    auto wrongFace = ValidateFontFace(scene.Registry(), access, scene.font, faceIssues);
    CHECK(!wrongFace && wrongFace.Error() == ErrorCode::TypeMismatch);
    CHECK(faceIssues.IsEmpty());

    REQUIRE(ValidateFont(scene.Registry(), access, scene.font, issues));
    REQUIRE(ValidateFont(scene.Registry(), access, scene.font, issues));
    CHECK(issues.Size() == 2);
}

// 파괴된 대상은 잘못으로 알리고 검사는 끝까지 간다.
TEST(FontValidation_DestroyedTargetsAreIssues) {
    ValidFont scene;
    REQUIRE(scene.ready);
    const ObjectHandle doomed = scene.AddSub("Doomed");
    REQUIRE(scene.ready);
    scene.AddEntry<FontSubTypeface>(doomed, scene.EditSub(doomed).typeface, "Regular", scene.face);
    scene.AddPage(scene.page);
    CHECK(scene.ready && HasNoIssues(scene));

    ObjectRegistry& registry = scene.Registry();
    REQUIRE(registry.Discard(registry.OwnerAccess(), doomed));
    CHECK(IssuesAre(scene, {{Kind::EmptySubTypeface, Part::SubTypeface, 0, 0}}));
    REQUIRE(registry.Discard(registry.OwnerAccess(), scene.face));
    CHECK(IssuesAre(scene, {{Kind::UnreadableFace, Part::DefaultTypeface, 0, 0},
                            {Kind::EmptySubTypeface, Part::SubTypeface, 0, 0}}));
    scene.EditFont().cacheType = FontCacheType::Prebaked;
    CHECK(HasNoIssues(scene));
    REQUIRE(registry.Discard(registry.OwnerAccess(), scene.page));
    CHECK(IssuesAre(scene, {{Kind::UnreadablePage, Part::Prebaked, 0, 0}}));
    CHECK(scene.ready);
}

// 문자 칸이 구운 페이지 안에 있는지 본다. 끝에 딱 맞는 칸은 바르고, 큰 값도 넘치지 않는다.
TEST(FontValidation_CharactersStayInsideTheirPage) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    scene.AddPage(scene.page, 32, 16);
    REQUIRE(scene.ready);
    PrebakedFontData& prebaked = scene.EditFont().prebaked;
    scene.EditFont().cacheType = FontCacheType::Prebaked;
    const auto add = [&](int32 startU, int32 startV, int32 sizeU, int32 sizeV) noexcept {
        FontCharacter character;
        character.startU = startU;
        character.startV = startV;
        character.sizeU = sizeU;
        character.sizeV = sizeV;
        REQUIRE(prebaked.characters.TryPushBack(character));
    };
    add(30, 10, 2, 6);
    add(0, 0, 0, 0);
    prebaked.characters[0].horizontalOffset = -4;
    prebaked.characters[0].advance = -1.0f;
    CHECK(HasNoIssues(scene));

    add(30, 0, 3, 1);
    add(0, 10, 1, 7);
    add(NumericLimits<int32>::Max(), 0, NumericLimits<int32>::Max(), 1);
    prebaked.characters[1].advance = Infinity;
    CHECK(IssuesAre(scene, {{Kind::CharacterMetricNotFinite, Part::Prebaked, 0, 1},
                            {Kind::CharacterOutsidePage, Part::Prebaked, 0, 2},
                            {Kind::CharacterOutsidePage, Part::Prebaked, 0, 3},
                            {Kind::CharacterOutsidePage, Part::Prebaked, 0, 4}}));
    // 페이지의 크기를 모르면 자리는 보지 않는다.
    prebaked.pageInfos.Clear();
    CHECK(IssuesAre(scene, {{Kind::PageInfoMismatch, Part::Prebaked},
                            {Kind::CharacterMetricNotFinite, Part::Prebaked, 0, 1}}));
    CHECK(scene.ready);
}

TEST(FontValidation_PageSizesAndDistanceFieldRadius) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    scene.AddPage(scene.page, 1, 1);
    scene.AddPage(scene.page, 4, 0);
    scene.AddPage(scene.page, 0, 4);
    REQUIRE(scene.ready);
    Font& font = scene.EditFont();
    font.cacheType = FontCacheType::Prebaked;
    CHECK(IssuesAre(scene, {{Kind::PageInfoMismatch, Part::Prebaked, 0, 1},
                            {Kind::PageInfoMismatch, Part::Prebaked, 0, 2}}));
    font.prebaked.pageInfos[1].height = 4;
    font.prebaked.pageInfos[2].width = 4;
    font.prebaked.distanceFieldRadius = 32.0f;
    CHECK(HasNoIssues(scene));
    for (const float radius : {-0.5f, Infinity, Infinity - Infinity}) {
        font.prebaked.distanceFieldRadius = radius;
        CHECK(IssuesAre(scene, {{Kind::InvalidDistanceFieldRadius, Part::Prebaked}}));
    }

    CHECK(scene.ready);
}

#if ROCKS_WITH_EDITOR_DATA
// 페이지를 함께 쓰는 다른 글꼴을 다시 구웠거나 페이지를 손질한 것을 알아낸다(16.3절).
TEST(FontValidation_NoticesPagesChangedAfterTheBake) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    scene.AddPage(scene.page, 8, 4);
    REQUIRE(scene.ready);
    Font& font = scene.EditFont();
    font.cacheType = FontCacheType::Prebaked;
    Texture2D& page = *asset_test::Pointer<Texture2D>(scene.Registry(), scene.page);
    page.source.sizeX = 8;
    page.source.sizeY = 4;
    page.source.bulk.hash.bytes[0] = 1;
    // 해시를 모르는 글꼴은 견줄 것이 없다.
    CHECK(HasNoIssues(scene));
    font.prebaked.pageInfos[0].sourceHash.bytes[0] = 1;
    CHECK(HasNoIssues(scene));

    page.source.bulk.hash.bytes[0] = 2;
    CHECK(IssuesAre(scene, {{Kind::PageContentChanged, Part::Prebaked, 0, 0}}));
    CHECK(!IsFontError(Kind::PageContentChanged));
    page.source.sizeY = 8;
    CHECK(IssuesAre(scene, {{Kind::PageSizeChanged, Part::Prebaked, 0, 0}}));
    CHECK(IsFontError(Kind::PageSizeChanged));
    // 원본이 없는 텍스처(쿠킹한 것)는 보지 않는다.
    page.source.sizeX = 0;
    CHECK(HasNoIssues(scene) && scene.ready);
}
#endif

// 몇 번째 잘못을 적다가 메모리가 모자라도 그 오류를 돌려준다.
TEST(FontValidation_ReportsOutOfMemoryAtEveryIssue) {
    ValidFont scene;
    REQUIRE(scene.ready);
    scene.AddDefaultEntry("Regular", 5);
    CompositeFontDesc& composite = scene.EditFont().compositeFont;
    composite.fallbackTypeface.scalingFactor = 0.0f;
    scene.AddEntry<Font>(scene.font, composite.fallbackTypeface.typeface, "Regular", {});
    FontSubTypeface& sub = scene.EditSub(scene.AddSub("Wrong"));
    sub.scalingFactor = 0.0f;
    REQUIRE(sub.characterRanges.TryPushBack(FontCodePointRange(2, 1)));
    REQUIRE(sub.cultures.TryPushBack(Name()));
    scene.AddPage({});
    Font& font = scene.EditFont();
    font.defaultSize = 0;
    font.scalingFactor = 0.0f;
    font.prebaked.ascent = Infinity;
    FontCharacter character;
    character.pageIndex = 9;
    character.sizeU = -1;
    REQUIRE(font.prebaked.characters.TryPushBack(character));
    REQUIRE(font.prebaked.codePointMap.Insert(uint32{0x41}, uint16{9}));
    REQUIRE(scene.ready);

    const ObjectAccessContext& access = scene.Registry().OwnerAccess();
    test::NFailAllocator failing(scene.env.allocator);
    for (FontCacheType cacheType : {FontCacheType::OnDemand, FontCacheType::Prebaked}) {
        font.cacheType = cacheType;
        const usize count = scene.Issues().Size();
        CHECK(count >= 7);
        for (usize room = 0; room < count; ++room) {
            Array<FontIssue> issues(failing);
            REQUIRE(issues.TryReserve(room));
            REQUIRE(issues.Capacity() == room);
            failing.FailFromAttempt(1);
            auto checked = ValidateFont(scene.Registry(), access, scene.font, issues);
            failing.DisableFailure();
            CHECK(!checked && checked.Error() == ErrorCode::OutOfMemory);
        }
    }
}

TEST(FontValidation_EveryIssueHasAnEnglishText) {
    const StringView unknown = "unknown problem";
    for (uint8 kind = 0; kind <= static_cast<uint8>(Kind::PageContentChanged); ++kind) {
        CHECK(StringView(DescribeFontIssue(static_cast<Kind>(kind))) != unknown);
    }

    CHECK(StringView(DescribeFontIssue(static_cast<Kind>(255))) == unknown);
    for (uint8 part = 0; part <= static_cast<uint8>(Part::Prebaked); ++part) {
        CHECK(StringView(FontIssuePartName(static_cast<Part>(part))) != "unknown part");
    }

    for (uint8 issue = 0; issue <= static_cast<uint8>(FontFaceIssue::InvalidDistanceField);
         ++issue) {
        CHECK(StringView(DescribeFontFaceIssue(static_cast<FontFaceIssue>(issue))) != unknown);
    }
}

} // namespace font_validation_tests_file
