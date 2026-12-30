#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiWindowHost/Text/UiFontSettings.h>

// ui.font.distance_field_* 설정 시험이다(Docs/Design/UiToolkit 49.2절 UO1b1): 기본은 UE 기본(켜짐·
// Bitmap·2)이고, 모드는 enum 변수라 이름을 ASCII 대소문자 없이 받고 모르는 이름은 값을 바꾸지
// 않는다.

namespace ui_font_settings_tests_file {

using namespace rocks;

namespace {

// Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId UiFontSettingContext{0x5549464f4e545354, 1};
constexpr StringView EnableName = "ui.font.distance_field_enable";
constexpr StringView ModeName = "ui.font.distance_field_mode";
constexpr StringView LevelName = "ui.font.distance_field_level";
constexpr StringView UnloadName = "ui.font.unload_face_data_on_flush";
constexpr StringView AsyncName = "ui.font.async_lazy_load";
constexpr StringView HangulName = "ui.text.hangul_wrapping";

// 초기화한 설정 문맥 하나다. 소멸 순서: 문맥 → Registry → pool → 형식.
struct UiFontSettingScene {
    UiFontSettingScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, UiFontSettingContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~UiFontSettingScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    // 콘솔 층에 이름 대입을 넣고 Sync한 뒤 정책을 읽는다. 받지 않는 값(모르는 이름)은 대입이나
    // Sync가 거절하므로 대입 결과는 보지 않는다.
    text::FontRasterPolicy Assign(StringView name, StringView value) noexcept {
        (void)config->AddAssignment(config::ConfigLayer::Console, "test", name, value);
        CHECK(config->Sync());
        const cvar::SnapshotBinding bound{config->Acquire()};
        return ui::ReadUiFontRasterPolicy();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace

TEST(UiWindowHost_FontSettingsReadThePolicy) {
    UiFontSettingScene scene;
    REQUIRE(ui::RegisterUiFontSettings(*scene.config));
    REQUIRE(scene.config->Sync());
    {
        const cvar::SnapshotBinding bound{scene.config->Acquire()};
        CHECK((ui::ReadUiFontRasterPolicy() == text::FontRasterPolicy{}));
    }

    // 모드 이름은 대소문자를 가리지 않는다.
    CHECK(scene.Assign(ModeName, "msdf").mode == text::FontRasterMode::Msdf);
    CHECK(scene.Assign(ModeName, "SdfApproximation").mode ==
          text::FontRasterMode::SdfApproximation);
    // 모르는 이름은 값을 바꾸지 않는다(UE는 Warning 뒤 Bitmap — 20.12절).
    CHECK(scene.Assign(ModeName, "Vector").mode == text::FontRasterMode::SdfApproximation);

    const text::FontRasterPolicy level = scene.Assign(LevelName, "3");
    CHECK(level.level == text::HighFontDistanceFieldLevel && level.enabled);
    CHECK(!scene.Assign(EnableName, "false").enabled);
}

// ui.font.unload_face_data_on_flush의 기본은 참이다(UE Slate.UnloadFreeTypeDataOnFlush).
TEST(UiWindowHost_FontSettingsReadTheUnloadOnFlush) {
    UiFontSettingScene scene;
    REQUIRE(ui::RegisterUiFontSettings(*scene.config));
    REQUIRE(scene.config->Sync());
    const auto read = [&scene]() noexcept {
        const cvar::SnapshotBinding bound{scene.config->Acquire()};
        return ui::ReadUiFontUnloadFacesOnFlush();
    };
    CHECK(read());
    (void)scene.Assign(UnloadName, "false");
    CHECK(!read());
}

// ui.font.async_lazy_load의 기본은 거짓이다(UE Slate.Font.AsyncLazyLoad).
TEST(UiWindowHost_FontSettingsReadTheAsyncLazyLoad) {
    UiFontSettingScene scene;
    REQUIRE(ui::RegisterUiFontSettings(*scene.config));
    REQUIRE(scene.config->Sync());
    const auto read = [&scene]() noexcept {
        const cvar::SnapshotBinding bound{scene.config->Acquire()};
        return ui::ReadUiFontAsyncLazyLoad();
    };
    CHECK(!read());
    (void)scene.Assign(AsyncName, "true");
    CHECK(read());
}

// ui.text.hangul_wrapping: 기본은 단어 단위, 0만 음절 단위이고 다른 값은 UE처럼 단어 단위다.
TEST(UiWindowHost_FontSettingsReadTheHangulWrapping) {
    UiFontSettingScene scene;
    REQUIRE(ui::RegisterUiFontSettings(*scene.config));
    REQUIRE(scene.config->Sync());
    const auto read = [&scene]() noexcept {
        const cvar::SnapshotBinding bound{scene.config->Acquire()};
        return ui::ReadUiHangulWrapping();
    };
    CHECK(read() == text::HangulWrapping::Word);
    (void)scene.Assign(HangulName, "0");
    CHECK(read() == text::HangulWrapping::Syllable);
    (void)scene.Assign(HangulName, "7");
    CHECK(read() == text::HangulWrapping::Word);
}

} // namespace ui_font_settings_tests_file
