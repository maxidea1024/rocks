#include "../../Font/Tests/FontManagerRig.h"
#include "../../TextLayoutBackend/Tests/TextLibrariesTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Font/TextLibraryData.generated.h>
#include <Font/TextLibraryData.h>
#include <GameFonts/GameFontService.h>
#include <Localization/CultureTag.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWindowHost/Text/UiFontSettings.h>

// 게임 글꼴 서비스의 시험이다(Docs/Design/Font 15.6절). 엔진 글꼴·ICU 자료와 같은 모양의 에셋을
// 쿠킹해 AssetManager로 읽는다. 어느 글꼴로 그렸는지는 글리프의 face 번호로 본다.
namespace rocks::ui::game_font_service_tests {

using asset_test::FixedId;
using font_test::CookedAsset;
using font_test::CookFace;
using font_test::CookFont;
using font_test::FontAssetScene;
using font_test::FontManagerRig;
using font_test::SavedFonts;

constexpr uint64 LibraryPackage = 0x0f30;
constexpr uint64 GameFacePackage = 0x0f31;
constexpr uint64 GameFontPackage = 0x0f32;
constexpr uint64 HangulFacePackage = 0x0f33;
constexpr uint64 ArabicFacePackage = 0x0f34;
constexpr uint64 KoreanFontPackage = 0x0f35;
constexpr uint64 MissingPackage = 0x0fff;
constexpr float ServiceFontSize = 12.0f;
// 새 판을 읽어 반영할 때까지 기다리는 프레임의 상한이다.
constexpr uint32 RefreshFrames = 64;

constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";
constexpr const char* NanumPath =
    "Engine/Source/ThirdParty/TestFontNanumGothic/google-fonts-06bfe0d62a98/ofl/nanumgothic/"
    "NanumGothic-Regular.ttf";
constexpr const char* NaskhPath =
    "Engine/Source/ThirdParty/TestFontNotoNaskhArabic/google-fonts-06bfe0d62a98/ofl/"
    "notonaskharabic/NotoNaskhArabic-wght.ttf";
constexpr const char* Hangul = "\xED\x95\x9C";
// 알리프다.
constexpr const char* Arabic = "\xD8\xA7";

// 글꼴 서비스가 남긴 Error와 글꼴 소스가 남긴 Warning을 센다.
class ServiceLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors += event.category == StringView("GameFonts") && event.level == LogLevel::Error;
        warnings +=
            event.category == StringView("UiWorld.AssetFonts") && event.level == LogLevel::Warning;
        return Result<void>::Success();
    }

    uint32 errors = 0;
    uint32 warnings = 0;
};

// 게임 스레드의 콘솔 변수다. 글꼴 서비스가 ui.font.*를 읽는다.
struct ServiceSettings {
    ServiceSettings() noexcept {
        if (!RegisterUiFontSettings(fixture.Context()) || !fixture.Context().Sync()) {
            platform::Fatal("The test font settings did not start");
        }
    }

    test::config::ConfigFixture fixture;
};

struct ServiceLogs {
    ServiceLogs() noexcept : logs(allocator, Config()) {
        if (!logs.Start() || !logs.AddSink(sink)) {
            platform::Fatal("The test log system did not start");
        }
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return sink.errors;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return sink.warnings;
    }

    SystemAllocator allocator;
    ServiceLogSink sink;
    LogSystem logs;
    LogInstallScope installed{logs};
};

// 쿠킹한 에셋이다. 엔진 글꼴은 Roboto(Regular·Bold)에 나눔고딕이 대체, 나스흐가 아랍 문자의 보조
// typeface다. 게임 글꼴은 자료가 따로인 Roboto(Regular) 하나이고, resaved면 나눔고딕으로 바꿔
// 저장한 판이다. 한국어 글꼴은 나눔고딕 하나다. 원본은 모두 sidecar에 있어 쓸 때 읽는다.
struct GameFontScene {
    explicit GameFontScene(bool resaved = false) noexcept {
        if (!scene.ready || !textlayouttest::ReadTestFile(RobotoPath, roboto) ||
            !textlayouttest::ReadTestFile(NanumPath, nanum) ||
            !textlayouttest::ReadTestFile(NaskhPath, naskh) ||
            !textlayouttest::ReadTestFile(textlayouttest::IcuDataPath, icu) ||
            !scene.AddPackage(LibraryPackage, TypeIdOf<TextLibraryData>(), packages[0], library) ||
            !scene.AddPackage(GameFacePackage, TypeIdOf<FontFace>(), packages[1], gameFace) ||
            !scene.AddPackage(GameFontPackage, TypeIdOf<Font>(), packages[2], gameFont) ||
            !scene.AddPackage(HangulFacePackage, TypeIdOf<FontFace>(), packages[3], hangulFace) ||
            !scene.AddPackage(ArabicFacePackage, TypeIdOf<FontFace>(), packages[4], arabicFace) ||
            !scene.AddPackage(KoreanFontPackage, TypeIdOf<Font>(), packages[5], koreanFont)) {
            return;
        }

        scene.AddDefaultEntry("Regular");
        scene.AddDefaultEntry("Bold");
        scene.AddEntry<Font>(scene.font, scene.EditFont().compositeFont.fallbackTypeface.typeface,
                             "Regular", hangulFace);
        Font& game = *asset_test::Pointer<Font>(scene.Registry(), gameFont);
        scene.AddEntry<Font>(gameFont, game.compositeFont.defaultTypeface, "Regular",
                             resaved ? hangulFace : gameFace);
        Font& korean = *asset_test::Pointer<Font>(scene.Registry(), koreanFont);
        scene.AddEntry<Font>(koreanFont, korean.compositeFont.defaultTypeface, "Regular",
                             hangulFace);
        const ObjectHandle arabic = scene.AddSub("Arabic");
        if (!scene.ready) {
            return;
        }

        FontSubTypeface& sub = scene.EditSub(arabic);
        scene.AddEntry<FontSubTypeface>(arabic, sub.typeface, "Regular", arabicFace);
        ready = scene.ready && sub.characterRanges.TryPushBack(FontCodePointRange(0x0600, 0x06FF));
    }

    // 모든 에셋을 쿠킹한다. icuData와 engineFace는 ICU 자료와 엔진 글꼴의 Regular·Bold의 원본이다.
    bool Cook(Array<CookedAsset>& out, Span<const uint8> icuData,
              Span<const uint8> engineFace) noexcept {
        constexpr PackageBulkPlacement Placement = PackageBulkPlacement::Sidecar;
        return ready && out.TryPushBack(CookLibrary(icuData)) &&
               out.TryPushBack(CookFace(scene, engineFace, Placement)) &&
               out.TryPushBack(CookFont(scene)) &&
               out.TryPushBack(CookFace(scene, GameFacePackage, packages[1].Handle(), gameFace,
                                        roboto.View(), Placement)) &&
               out.TryPushBack(CookFont(scene, GameFontPackage, packages[2].Handle())) &&
               out.TryPushBack(CookFace(scene, HangulFacePackage, packages[3].Handle(), hangulFace,
                                        nanum.View(), Placement)) &&
               out.TryPushBack(CookFace(scene, ArabicFacePackage, packages[4].Handle(), arabicFace,
                                        naskh.View(), Placement)) &&
               out.TryPushBack(CookFont(scene, KoreanFontPackage, packages[5].Handle())) && ready &&
               scene.ready;
    }

    bool Cook(Array<CookedAsset>& out) noexcept {
        return Cook(out, icu.View(), roboto.View());
    }

    CookedAsset CookLibrary(Span<const uint8> bytes) noexcept {
        Allocator& allocator = scene.env.allocator;
        asset_test::TestBulkSource bulk;
        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = &bulk;
        asset_test::Pointer<TextLibraryData>(scene.Registry(), library)->data =
            bytes.IsEmpty() ? BulkDataRef{} : bulk.Add(1, bytes);
        CookedAsset cooked(allocator);
        cooked.id = LibraryPackage;
        cooked.package =
            asset_test::Write(allocator, scene.Registry(), packages[0].Handle(), options);
        ready = ready && !cooked.package.IsEmpty();
        return cooked;
    }

    FontAssetScene scene;
    Array<uint8> roboto{scene.env.allocator};
    Array<uint8> nanum{scene.env.allocator};
    Array<uint8> naskh{scene.env.allocator};
    Array<uint8> icu{scene.env.allocator};
    RootRef<Object> packages[6];
    ObjectHandle library{};
    ObjectHandle gameFace{};
    ObjectHandle gameFont{};
    ObjectHandle hangulFace{};
    ObjectHandle arabicFace{};
    ObjectHandle koreanFont{};
    bool ready = false;
};

GameFontAssets ServiceAssets(uint64 defaultFont = 0) noexcept {
    return {.defaultFont = defaultFont != 0 ? FixedId(defaultFont) : AssetId{},
            .engineFont = FixedId(FontAssetScene::FontPackage),
            .textLibraryData = FixedId(LibraryPackage)};
}

UiAssetKey ServiceKey(uint64 package) noexcept {
    return UiAssetKey{FixedId(package).value};
}

text::FontFaceId FaceOf(const TextLabel& label) noexcept {
    return label.ShapedGlyphs().Size() == 1 ? label.ShapedGlyphs()[0].glyph.source.face
                                            : text::FontFaceId{};
}

// text를 셰이핑한 글리프의 face다. 준비되지 않았거나 글리프가 하나가 아니면 null이다.
text::FontFaceId ShapeFace(GameFontService& fonts, Allocator& allocator, StringView text,
                           const FontStyle& style = {.size = ServiceFontSize}) noexcept {
    TextLabel label(allocator);
    return fonts.Shaper()->ShapeStyled(label, text, style) ? FaceOf(label) : text::FontFaceId{};
}

// 다시 셰이핑하라고 할 때까지 호스트의 프레임을 돈다.
bool WaitForShaping(FontManagerRig& rig, GameFontService& fonts) noexcept {
    for (uint32 frame = 0; frame < RefreshFrames && rig.rig.Settle(); ++frame) {
        if (fonts.BeginFrame().shaping) {
            return true;
        }
    }

    return false;
}

// 엔진 에셋만으로 글자를 만들고, 부순 뒤 다시 만들 수 있다.
TEST(GameFontService_DrawsWithTheEngineFont) {
    SystemAllocator allocator;
    ServiceSettings settings;
    GameFontScene source;
    Array<CookedAsset> assets(allocator);
    REQUIRE(source.Cook(assets));
    FontManagerRig rig;
    REQUIRE(rig.Start(assets.View()));
    NullUiRenderer renderer(allocator);
    ServiceLogs logs;
    for (uint32 round = 0; round < 2; ++round) {
        GameFontService fonts(allocator);
        CHECK(!fonts.Shaper() && !fonts.IsLoading() && fonts.Upload());
        const GameFontService::Changes idle = fonts.BeginFrame();
        CHECK(!idle.shaping && !idle.glyphs && idle.error == ErrorCode::None);

        REQUIRE(fonts.Load(renderer, rig.Manager(), ServiceAssets()));
        REQUIRE(fonts.Shaper());
        CHECK(!fonts.IsLoading());
        CHECK(fonts.Load(renderer, rig.Manager(), ServiceAssets()).Error() == ErrorCode::Busy);

        const text::FontFaceId latin = ShapeFace(fonts, allocator, "H");
        const text::FontFaceId hangul = ShapeFace(fonts, allocator, Hangul);
        const text::FontFaceId arabic = ShapeFace(fonts, allocator, Arabic);
        CHECK(!latin.IsNull() && !hangul.IsNull() && !arabic.IsNull());
        CHECK(latin != hangul && latin != arabic && hangul != arabic);
        // 위젯이 엔진 글꼴을 직접 골라도 첫 글자부터 보인다.
        CHECK(ShapeFace(fonts, allocator, "H",
                        {.size = ServiceFontSize,
                         .font = ServiceKey(FontAssetScene::FontPackage)}) == latin);
        const GameFontService::Changes changes = fonts.BeginFrame();
        CHECK(!changes.shaping && changes.error == ErrorCode::None);
        CHECK(fonts.Upload());
    }

    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(rig.Manager().Shutdown());
}

// 프로젝트의 기본 글꼴은 글꼴을 고르지 않은 글자에만, 첫 글자부터 쓰인다.
TEST(GameFontService_UsesTheDefaultFontOfTheProject) {
    SystemAllocator allocator;
    ServiceSettings settings;
    GameFontScene source;
    Array<CookedAsset> assets(allocator);
    REQUIRE(source.Cook(assets));
    FontManagerRig rig;
    REQUIRE(rig.Start(assets.View()));
    NullUiRenderer renderer(allocator);
    ServiceLogs logs;
    {
        GameFontService fonts(allocator);
        REQUIRE(fonts.Load(renderer, rig.Manager(), ServiceAssets(GameFontPackage)));
        CHECK(!fonts.IsLoading());
        const text::FontFaceId unset = ShapeFace(fonts, allocator, "H");
        const auto faceOf = [&](uint64 package) noexcept {
            return ShapeFace(fonts, allocator, "H",
                             {.size = ServiceFontSize, .font = ServiceKey(package)});
        };
        CHECK(!unset.IsNull() && unset == faceOf(GameFontPackage));
        CHECK(unset != faceOf(FontAssetScene::FontPackage));
    }

    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(rig.Manager().Shutdown());
}

// 다시 저장한 프로젝트 글꼴로 바꾸고, 다시 셰이핑하라고 알린다. 엔진 글꼴의 글자는 그대로다.
TEST(GameFontService_FollowsAResavedDefaultFont) {
    SystemAllocator allocator;
    ServiceSettings settings;
    GameFontScene source;
    GameFontScene resaved(true);
    Array<CookedAsset> before(allocator);
    REQUIRE(source.Cook(before));
    Array<CookedAsset> after(allocator);
    REQUIRE(resaved.Cook(after));
    SavedFonts saved;
    REQUIRE(saved.Cook(after.View()));
    FontManagerRig rig;
    REQUIRE(rig.Start(before.View(), {.refreshable = true}));
    NullUiRenderer renderer(allocator);
    ServiceLogs logs;
    {
        GameFontService fonts(allocator);
        REQUIRE(fonts.Load(renderer, rig.Manager(), ServiceAssets(GameFontPackage)));
        const FontStyle engineStyle{.size = ServiceFontSize,
                                    .font = ServiceKey(FontAssetScene::FontPackage)};
        const text::FontFaceId old = ShapeFace(fonts, allocator, "H");
        const text::FontFaceId engine = ShapeFace(fonts, allocator, "H", engineStyle);
        CHECK(!old.IsNull() && !engine.IsNull() && !fonts.BeginFrame().shaping);

        REQUIRE(rig.Refresh(saved, GameFontPackage));
        CHECK(WaitForShaping(rig, fonts));
        const text::FontFaceId made = ShapeFace(fonts, allocator, "H");
        CHECK(!made.IsNull() && made != old);
        CHECK(ShapeFace(fonts, allocator, "H", engineStyle) == engine);
    }

    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(rig.Manager().Shutdown());
}

// 에셋 언어를 바꾸면 프로젝트 글꼴의 그 언어 판을 쓴다. 여기서는 게임 글꼴이 엔진 글꼴 노릇을 한다.
TEST(GameFontService_TheDefaultFontFollowsTheAssetCulture) {
    SystemAllocator allocator;
    ServiceSettings settings;
    GameFontScene source;
    Array<CookedAsset> assets(allocator);
    REQUIRE(source.Cook(assets));
    FontManagerRig rig;
    REQUIRE(rig.Start(assets.View(), {.koreanFont = KoreanFontPackage}));
    NullUiRenderer renderer(allocator);
    ServiceLogs logs;
    {
        GameFontAssets use = ServiceAssets(FontAssetScene::FontPackage);
        use.engineFont = FixedId(GameFontPackage);
        GameFontService fonts(allocator);
        REQUIRE(fonts.Load(renderer, rig.Manager(), use));
        const text::FontFaceId old = ShapeFace(fonts, allocator, "H");
        CHECK(!old.IsNull() && !fonts.BeginFrame().shaping);

        auto korean = CultureTag::Parse("ko");
        REQUIRE(korean && rig.Manager().SetAssetCulture(korean.Value()));
        CHECK(WaitForShaping(rig, fonts));
        const text::FontFaceId made = ShapeFace(fonts, allocator, "H");
        CHECK(!made.IsNull() && made != old);
        CHECK(made != ShapeFace(fonts, allocator, "H",
                                {.size = ServiceFontSize, .font = ServiceKey(GameFontPackage)}));
    }

    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
    REQUIRE(rig.Manager().Shutdown());
}

// 읽지 못한 프로젝트 글꼴은 한 번 알리고 엔진 글꼴이 된다.
TEST(GameFontService_AMissingDefaultFontUsesTheEngineFont) {
    SystemAllocator allocator;
    ServiceSettings settings;
    GameFontScene source;
    Array<CookedAsset> assets(allocator);
    REQUIRE(source.Cook(assets));
    FontManagerRig rig;
    REQUIRE(rig.Start(assets.View()));
    NullUiRenderer renderer(allocator);
    ServiceLogs logs;
    {
        GameFontService fonts(allocator);
        REQUIRE(fonts.Load(renderer, rig.Manager(), ServiceAssets(MissingPackage)));
        CHECK(!fonts.IsLoading() && logs.Warnings() == 1);
        const text::FontFaceId engine =
            ShapeFace(fonts, allocator, "H",
                      {.size = ServiceFontSize, .font = ServiceKey(FontAssetScene::FontPackage)});
        CHECK(!engine.IsNull() && ShapeFace(fonts, allocator, "H") == engine);
        CHECK(!fonts.BeginFrame().shaping && logs.Warnings() == 1 && logs.Errors() == 0);
    }

    REQUIRE(rig.Manager().Shutdown());
}

// 엔진 에셋이 없거나 손상되었으면 시작할 때 알린다. 실패한 서비스는 다시 부를 수 있다.
TEST(GameFontService_ReportsUnusableEngineAssets) {
    SystemAllocator allocator;
    ServiceSettings settings;
    GameFontScene source;
    REQUIRE(source.ready);
    Array<uint8> oldLibrary(source.scene.env.allocator);
    REQUIRE(oldLibrary.TryAppend(source.icu.View()));
    // 마지막 byte만 달라도 이미 시작한 라이브러리의 자료가 아니다.
    oldLibrary[oldLibrary.Size() - 1] ^= 0xFF;
    const uint8 notAFont[] = {1, 2, 3, 4, 5, 6, 7, 8};

    struct Case {
        Span<const uint8> library;
        Span<const uint8> face;
        ErrorCode error;
    };
    const Case cases[] = {
        // 서버용으로 쿠킹해 자료가 비었다.
        {{}, source.roboto.View(), ErrorCode::InvalidArgument},
        {oldLibrary.View(), source.roboto.View(), ErrorCode::InvalidArgument},
        {source.icu.View(), notAFont, ErrorCode::InvalidArgument},
    };
    REQUIRE(textlayouttest::EnsureTextLibraries());
    NullUiRenderer renderer(allocator);
    for (const Case& row : cases) {
        Array<CookedAsset> assets(allocator);
        REQUIRE(source.Cook(assets, row.library, row.face));
        FontManagerRig rig;
        REQUIRE(rig.Start(assets.View()));
        ServiceLogs logs;
        {
            GameFontService fonts(allocator);
            CHECK(fonts.Load(renderer, rig.Manager(), ServiceAssets()).Error() == row.error);
            CHECK(!fonts.Shaper() && logs.Errors() == 1);
        }

        REQUIRE(rig.Manager().Shutdown());
    }

    Array<CookedAsset> assets(allocator);
    REQUIRE(source.Cook(assets));
    FontManagerRig rig;
    REQUIRE(rig.Start(assets.View()));
    ServiceLogs logs;
    {
        GameFontService fonts(allocator);
        GameFontAssets missingLibrary = ServiceAssets();
        missingLibrary.textLibraryData = FixedId(MissingPackage);
        CHECK(fonts.Load(renderer, rig.Manager(), missingLibrary).Error() == ErrorCode::NotFound);
        GameFontAssets missingFont = ServiceAssets();
        missingFont.engineFont = FixedId(MissingPackage);
        CHECK(fonts.Load(renderer, rig.Manager(), missingFont).Error() == ErrorCode::NotFound);
        CHECK(!fonts.Shaper() && logs.Errors() == 2);
        REQUIRE(fonts.Load(renderer, rig.Manager(), ServiceAssets()));
        CHECK(fonts.Shaper() && logs.Errors() == 2);
    }

    REQUIRE(rig.Manager().Shutdown());
}

} // namespace rocks::ui::game_font_service_tests
