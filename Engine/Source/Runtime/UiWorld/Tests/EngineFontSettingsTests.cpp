#include "../../AssetRuntime/Tests/ManagerTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Font/EngineFontAssets.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <UiWorld/EngineFontSettings.generated.h>
#include <UiWorld/EngineFontSettings.h>

// 게임의 기본 글꼴과 용도별 엔진 글꼴의 설정 시험이다(Docs/Design/Font 15.5절). 경로는 장면의
// "/Game/P<번호>"다. 에셋의 타입은 보지 않으므로 아무 패키지나 쓴다.
namespace rocks::engine_font_settings_tests {

using asset_test::FixedId;

constexpr uint64 BodyPackage = 1;
constexpr uint64 CodePackage = 2;

constexpr EngineFontKind AllKinds[] = {EngineFontKind::Tiny,     EngineFontKind::Small,
                                       EngineFontKind::Medium,   EngineFontKind::Large,
                                       EngineFontKind::Subtitle, EngineFontKind::Monospace};

class SettingWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == StringView("UiWorld.EngineFonts") &&
            event.level == LogLevel::Warning) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

struct SettingWarnings {
    SettingWarnings() noexcept : logs(allocator, Config()) {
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

    uint32 Count() noexcept {
        (void)logs.Pump();
        return sink.warnings;
    }

    SystemAllocator allocator;
    SettingWarningSink sink;
    LogSystem logs;
    LogInstallScope installed{logs};
};

// 에셋 둘이 있는 AssetManager와 Game 층 하나를 읽은 설정 문맥이다.
struct EngineFontBench {
    explicit EngineFontBench(StringView text) noexcept : rig(env) {
        rig.scene.Add(BodyPackage);
        rig.scene.Add(CodePackage);
        ready = env.Ready() && rig.Cook() && rig.Start() &&
                GeneratedType<EngineFontEntry>::Register(config.types).IsOk() &&
                GeneratedType<EngineFontSettings>::Register(config.types).IsOk() &&
                RegisterEngineFontSettings(config.Context()).IsOk() &&
                config.Context()
                    .AddLayerText(config::ConfigLayer::Project, "Game.json", "Game", "<test>", text)
                    .IsOk() &&
                config.Context().Sync().IsOk();
    }

    const EngineFontSettings* Settings() noexcept {
        return FindEngineFontSettings(&config.Context());
    }

    AssetManager& Assets() noexcept {
        return *rig.manager;
    }

    asset_test::AssetEnv env;
    asset_test::ManagerRig rig;
    test::config::ConfigFixture config;
    bool ready = false;
};

ui::FontStyle DefaultStyleOf(EngineFontKind kind) noexcept {
    switch (kind) {
    case EngineFontKind::Tiny:
        return {.typeface = ui::Typeface::Light, .size = 8.0f};
    case EngineFontKind::Monospace:
        return {.typeface = ui::Typeface::Mono, .size = 10.0f};
    default:
        return {.typeface = ui::Typeface::Regular, .size = 10.0f};
    }
}

// 정하지 않은 설정과 등록하지 않은 문맥은 엔진 글꼴의 기본값이다.
TEST(EngineFontSettings_DefaultsMatchTheEngineFont) {
    SettingWarnings logs;
    EngineFontBench bench("{}");
    REQUIRE(bench.ready && bench.Settings() != nullptr);
    test::config::ConfigFixture unregistered;
    CHECK(FindEngineFontSettings(nullptr) == nullptr);
    CHECK(FindEngineFontSettings(&unregistered.Context()) == nullptr);
    const EngineFontSettings* const choices[] = {bench.Settings(), nullptr};
    for (const EngineFontSettings* const settings : choices) {
        CHECK(DefaultGameFont(settings, bench.Assets()) == EngineFontId);
        for (const EngineFontKind kind : AllKinds) {
            CHECK(EngineFontStyle(settings, kind, bench.Assets()) == DefaultStyleOf(kind));
        }

        CHECK(AdditionalFontStyle(settings, 0, bench.Assets()).Error() == ErrorCode::NotFound);
    }

    CHECK(logs.Count() == 0);
}

// 정한 칸만 바뀌고, 용도마다 자기 칸을 읽는다.
TEST(EngineFontSettings_ReadsEveryEntry) {
    SettingWarnings logs;
    EngineFontBench bench(R"({ "EngineFonts": {
        "defaultFont": "/Game/P1",
        "tiny": { "size": 1 },
        "small": { "size": 2, "typeface": "bold" },
        "medium": { "size": 3 },
        "large": { "size": 4 },
        "subtitle": { "font": "/Game/P1", "typeface": "Handwriting", "size": 5 },
        "monospace": { "font": "/Game/P2" },
        "additional": [ {}, { "font": "/Game/P2", "typeface": "Light", "size": 30 } ] } })");
    REQUIRE(bench.ready);
    const EngineFontSettings* const settings = bench.Settings();
    AssetManager& assets = bench.Assets();
    const ui::UiAssetKey body{FixedId(BodyPackage).value};
    const ui::UiAssetKey code{FixedId(CodePackage).value};
    auto handwriting = ui::FindOrAddTypeface("Handwriting");
    REQUIRE(handwriting);
    CHECK(DefaultGameFont(settings, assets) == FixedId(BodyPackage));
    CHECK((EngineFontStyle(settings, EngineFontKind::Tiny, assets) ==
           ui::FontStyle{.typeface = ui::Typeface::Light, .size = 1.0f}));
    CHECK((EngineFontStyle(settings, EngineFontKind::Small, assets) ==
           ui::FontStyle{.typeface = ui::Typeface::Bold, .size = 2.0f}));
    CHECK(
        (EngineFontStyle(settings, EngineFontKind::Medium, assets) == ui::FontStyle{.size = 3.0f}));
    CHECK(
        (EngineFontStyle(settings, EngineFontKind::Large, assets) == ui::FontStyle{.size = 4.0f}));
    CHECK((EngineFontStyle(settings, EngineFontKind::Subtitle, assets) ==
           ui::FontStyle{.typeface = handwriting.Value(), .size = 5.0f, .font = body}));
    CHECK((EngineFontStyle(settings, EngineFontKind::Monospace, assets) ==
           ui::FontStyle{.typeface = ui::Typeface::Mono, .size = 10.0f, .font = code}));

    auto plain = AdditionalFontStyle(settings, 0, assets);
    auto chosen = AdditionalFontStyle(settings, 1, assets);
    REQUIRE(plain && chosen);
    CHECK(plain.Value() == DefaultStyleOf(EngineFontKind::Small));
    CHECK((chosen.Value() ==
           ui::FontStyle{.typeface = ui::Typeface::Light, .size = 30.0f, .font = code}));
    CHECK(AdditionalFontStyle(settings, 2, assets).Error() == ErrorCode::NotFound);
    CHECK(logs.Count() == 0);
}

// 없는 글꼴은 알리고 그 칸만 기본값이 된다.
TEST(EngineFontSettings_MissingFontsUseTheDefault) {
    SettingWarnings logs;
    EngineFontBench bench(R"({ "EngineFonts": {
        "defaultFont": "/Game/P99",
        "large": { "font": "/Game/P99", "typeface": "Bold", "size": 40 } } })");
    REQUIRE(bench.ready);
    CHECK(DefaultGameFont(bench.Settings(), bench.Assets()) == EngineFontId);
    CHECK(logs.Count() == 1);
    CHECK((EngineFontStyle(bench.Settings(), EngineFontKind::Large, bench.Assets()) ==
           ui::FontStyle{.typeface = ui::Typeface::Bold, .size = 40.0f}));
    CHECK(logs.Count() == 2);
}

// 음수 크기는 알리고 기본 크기를 쓴다.
TEST(EngineFontSettings_ANegativeSizeUsesTheDefault) {
    SettingWarnings logs;
    EngineFontBench bench(R"({ "EngineFonts": { "tiny": { "size": -4 } } })");
    REQUIRE(bench.ready && bench.Settings() != nullptr);
    CHECK(bench.Settings()->tiny.size < 0.0f);
    CHECK(EngineFontStyle(bench.Settings(), EngineFontKind::Tiny, bench.Assets()) ==
          DefaultStyleOf(EngineFontKind::Tiny));
    CHECK(logs.Count() == 1);
}

} // namespace rocks::engine_font_settings_tests
