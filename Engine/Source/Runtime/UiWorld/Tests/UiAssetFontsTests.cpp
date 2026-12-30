#include "../../Font/Tests/FontManagerRig.h"
#include "../../UiWindowHost/Tests/FontTextTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontTextShaper.h>
#include <UiWorld/UiAssetFonts.h>

// 글꼴 에셋을 읽어 FontText에 주는 소스의 시험이다(Docs/Design/UiToolkit 53.21.6절): 상주한 글꼴과
// 비동기 읽기, 새 판과 언어, 실패, 메모리 부족, 종료 순서. 끝의 시험만 실제 글꼴로 글자를 만들고
// 나머지의 원본은 아무 byte다.

namespace rocks::ui::ui_asset_fonts_tests {

using asset_test::FixedId;
using font_test::CookedAsset;
using font_test::CookFace;
using font_test::CookFont;
using font_test::FontAssetScene;
using font_test::FontManagerRig;
using font_test::FontRigOptions;
using font_test::SavedFonts;

constexpr uint64 KoreanFontPackage = 0x0f23;
constexpr uint64 MissingPackage = 0x0fff;

UiAssetKey KeyOf(uint64 package) noexcept {
    return UiAssetKey{FixedId(package).value};
}

const UiAssetKey FontKey = KeyOf(FontAssetScene::FontPackage);

// face 하나를 name으로 쓰는 글꼴이다. 원본은 패키지 안에 있다.
struct FontScene : FontAssetScene {
    explicit FontScene(StringView name = "Regular",
                       FontHinting hinting = FontHinting::Default) noexcept {
        if (ready) {
            EditFace().hinting = hinting;
            AddDefaultEntry(name);
        }
    }

    CookedAsset Face() noexcept {
        static constexpr uint8 Bytes[] = {1, 2, 3, 4, 5, 6, 7, 8};
        return CookFace(*this, Bytes, PackageBulkPlacement::Package);
    }
};

// 글꼴 소스가 남긴 Warning을 센다.
class FontWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == StringView("UiWorld.AssetFonts") &&
            event.level == LogLevel::Warning) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

struct FontWarnings {
    FontWarnings() noexcept : logs(allocator, Config()) {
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
    FontWarningSink sink;
    LogSystem logs;
    LogInstallScope installed{logs};
};

// 읽는 글꼴이 없을 때까지 호스트의 프레임을 돈다.
bool Finish(FontManagerRig& rig, UiAssetFonts& fonts) noexcept {
    constexpr uint32 MaxFrames = 20;
    for (uint32 frame = 0; frame < MaxFrames; ++frame) {
        if (!rig.rig.Settle()) {
            return false;
        }

        if (!fonts.Update()) {
            return true;
        }
    }

    return false;
}

bool IsReady(const UiFontState& state) noexcept {
    return state.status == UiAssetStatus::Ready && state.spec != nullptr;
}

const text::CompositeTypefaceEntry& FirstEntry(const UiFontState& state) noexcept {
    return state.spec->defaultTypeface[0];
}

bool SetCulture(FontManagerRig& rig, StringView name) noexcept {
    auto culture = CultureTag::Parse(name);
    return culture && rig.Manager().SetAssetCulture(culture.Value());
}

// 메모리에 있는 글꼴은 바로 준비되고, 새 판이 나올 수 없는 게임에서는 에셋을 붙잡지 않는다.
TEST(UiAssetFonts_AResidentFontIsReadyAtOnce) {
    FontScene scene;
    const CookedAsset assets[] = {scene.Face(), CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    UiAssetFonts fonts(rig.env.allocator, rig.Manager());
    CHECK(fonts.Find(FontKey).status == UiAssetStatus::Failed);
    {
        const AssetLease lease = rig.Load(FontAssetScene::FontPackage);
        REQUIRE(lease.IsValid());
        REQUIRE(fonts.Acquire(FontKey));
    }

    const UiFontState state = fonts.Find(FontKey);
    REQUIRE(IsReady(state));
    CHECK(FirstEntry(state).name == "Regular" && FirstEntry(state).face.data->ByteCount() == 8);
    CHECK(!fonts.Update() && fonts.Revision() == 0);
    REQUIRE(rig.Drain());
    CHECK(!rig.rig.IsLoaded(FontAssetScene::FontPackage));
    CHECK(!fonts.Update() && fonts.Find(FontKey).version == state.version);

    // 쓰는 이마다 센다. 놓았다가 다시 쓰면 다른 판이다.
    REQUIRE(fonts.Acquire(FontKey));
    fonts.Release(FontKey);
    CHECK(fonts.Find(FontKey).version == state.version && fonts.FontCount() == 1);
    fonts.Release(FontKey);
    CHECK(fonts.Find(FontKey).status == UiAssetStatus::Failed && fonts.FontCount() == 0);
    REQUIRE(fonts.Acquire(FontKey));
    CHECK(fonts.Find(FontKey).status == UiAssetStatus::Loading);
    CHECK(fonts.Find(FontKey).version != state.version);
}

// 읽은 것은 Update에서만 나타난다.
TEST(UiAssetFonts_LoadsInTheBackground) {
    FontScene scene;
    const CookedAsset assets[] = {scene.Face(), CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    UiAssetFonts fonts(rig.env.allocator, rig.Manager());
    REQUIRE(fonts.Acquire(FontKey));
    CHECK(fonts.IsLoading());
    const UiFontState loading = fonts.Find(FontKey);
    CHECK(loading.status == UiAssetStatus::Loading && loading.spec == nullptr);
    CHECK(fonts.Update() && fonts.Revision() == 0);

    REQUIRE(rig.rig.Settle());
    CHECK(fonts.Find(FontKey).version == loading.version && fonts.Revision() == 0);
    CHECK(fonts.IsLoading());
    CHECK(!fonts.Update() && fonts.Revision() == 1);
    const UiFontState ready = fonts.Find(FontKey);
    REQUIRE(IsReady(ready));
    CHECK(ready.version != loading.version && FirstEntry(ready).name == "Regular");
    CHECK(!fonts.Update() && fonts.Revision() == 1);

    // 다 읽기 전에 놓으면 읽기도 버린다.
    fonts.Release(FontKey);
    REQUIRE(rig.Drain());
    REQUIRE(fonts.Acquire(FontKey));
    fonts.Release(FontKey);
    REQUIRE(rig.Drain());
    CHECK(!fonts.Update() && fonts.FontCount() == 0 && fonts.Revision() == 1);
    CHECK(!rig.rig.IsLoaded(FontAssetScene::FontPackage));
}

// 글꼴을 다시 저장해도, 그 face만 다시 저장해도 새 판이 온다. 그때까지는 앞 판이다.
TEST(UiAssetFonts_FollowsNewVersions) {
    for (const uint64 changed : {FontAssetScene::FontPackage, FontAssetScene::FacePackage}) {
        FontScene first;
        const CookedAsset before[] = {first.Face(), CookFont(first)};
        FontScene second("Second", FontHinting::None);
        const CookedAsset after[] = {second.Face(), CookFont(second)};
        REQUIRE(first.ready && second.ready);
        // 저장한 패키지만 바뀐다.
        const bool wholeFont = changed == FontAssetScene::FontPackage;
        FontScene faceOnly("Regular", FontHinting::None);
        const CookedAsset afterFace[] = {faceOnly.Face(), CookFont(faceOnly)};
        REQUIRE(faceOnly.ready);
        SavedFonts saved;
        REQUIRE(saved.Cook(wholeFont ? Span<const CookedAsset>(after)
                                     : Span<const CookedAsset>(afterFace)));
        FontManagerRig rig;
        REQUIRE(rig.Start(before, FontRigOptions{.refreshable = true}));
        UiAssetFonts fonts(rig.env.allocator, rig.Manager());
        REQUIRE(fonts.Acquire(FontKey));
        REQUIRE(Finish(rig, fonts));
        const UiFontState old = fonts.Find(FontKey);
        REQUIRE(IsReady(old));
        CHECK(FirstEntry(old).face.hinting == text::FontHinting::Default);
        const uint64 revision = fonts.Revision();

        REQUIRE(rig.Refresh(saved, changed));
        CHECK(fonts.Update() && fonts.Revision() == revision);
        CHECK(IsReady(fonts.Find(FontKey)) && fonts.Find(FontKey).version == old.version);
        REQUIRE(Finish(rig, fonts));
        const UiFontState made = fonts.Find(FontKey);
        REQUIRE(IsReady(made));
        CHECK(made.version != old.version && fonts.Revision() == revision + 1);
        CHECK(FirstEntry(made).name == StringView(wholeFont ? "Second" : "Regular"));
        if (!wholeFont) {
            CHECK(FirstEntry(made).face.hinting == text::FontHinting::None);
        }
    }
}

// 에셋 언어를 바꾸면 그 언어의 글꼴을 읽는다.
TEST(UiAssetFonts_FollowsTheAssetCulture) {
    FontScene scene;
    REQUIRE(scene.ready);
    RootRef<Object> koreanPackage;
    ObjectHandle koreanFont;
    REQUIRE(scene.AddPackage(KoreanFontPackage, TypeIdOf<Font>(), koreanPackage, koreanFont));
    Font* const korean = asset_test::Pointer<Font>(scene.Registry(), koreanFont);
    REQUIRE(korean != nullptr);
    scene.AddEntry<Font>(koreanFont, korean->compositeFont.defaultTypeface, "Korean", scene.face);
    const CookedAsset assets[] = {scene.Face(), CookFont(scene),
                                  CookFont(scene, KoreanFontPackage, koreanPackage.Handle())};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets, FontRigOptions{.koreanFont = KoreanFontPackage}));
    UiAssetFonts fonts(rig.env.allocator, rig.Manager());
    REQUIRE(fonts.Acquire(FontKey));
    REQUIRE(Finish(rig, fonts));
    const UiFontState english = fonts.Find(FontKey);
    REQUIRE(IsReady(english));
    CHECK(FirstEntry(english).name == "Regular");

    REQUIRE(SetCulture(rig, "ko"));
    CHECK(fonts.Update() && fonts.Find(FontKey).version == english.version);
    REQUIRE(Finish(rig, fonts));
    const UiFontState translated = fonts.Find(FontKey);
    REQUIRE(IsReady(translated));
    CHECK(translated.version != english.version && FirstEntry(translated).name == "Korean");

    // 처음부터 메모리에 있던 언어별 판도 다시 읽지 않는다.
    fonts.Release(FontKey);
    const AssetLease lease = rig.Load(FontAssetScene::FontPackage);
    REQUIRE(lease.IsValid() && lease.Asset() == FixedId(KoreanFontPackage));
    REQUIRE(fonts.Acquire(FontKey));
    REQUIRE(IsReady(fonts.Find(FontKey)));
    CHECK(FirstEntry(fonts.Find(FontKey)).name == "Korean" && !fonts.Update());
}

// 없는 에셋과 글꼴이 아닌 에셋은 Failed이고 Warning은 한 번이다.
TEST(UiAssetFonts_ReportsWhatItCannotLoad) {
    FontWarnings logs;
    FontScene scene;
    const CookedAsset assets[] = {scene.Face(), CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    UiAssetFonts fonts(rig.env.allocator, rig.Manager());
    REQUIRE(fonts.Acquire(KeyOf(MissingPackage)));
    CHECK(fonts.Find(KeyOf(MissingPackage)).status == UiAssetStatus::Failed && logs.Count() == 1);

    // 읽고 나서야 글꼴이 아님을 안다.
    const UiAssetKey face = KeyOf(FontAssetScene::FacePackage);
    REQUIRE(fonts.Acquire(face));
    CHECK(fonts.Find(face).status == UiAssetStatus::Loading);
    REQUIRE(Finish(rig, fonts));
    CHECK(fonts.Find(face).status == UiAssetStatus::Failed && logs.Count() == 2);
    CHECK(fonts.Find(face).spec == nullptr && fonts.Revision() == 1);
    CHECK(!fonts.Update() && !fonts.Update() && logs.Count() == 2 && fonts.Revision() == 1);

    // 이미 메모리에 있으면 바로 안다.
    fonts.Release(face);
    const AssetLease lease = rig.Load(FontAssetScene::FacePackage);
    REQUIRE(lease.IsValid());
    REQUIRE(fonts.Acquire(face));
    CHECK(fonts.Find(face).status == UiAssetStatus::Failed && logs.Count() == 3);
}

// 새 판이 잘못되었으면 앞 판을 계속 쓰고, 고쳐 저장하면 그것을 쓴다.
TEST(UiAssetFonts_KeepsTheFontWhenANewVersionFails) {
    FontWarnings logs;
    FontScene first;
    const CookedAsset before[] = {first.Face(), CookFont(first)};
    FontScene broken("Broken");
    REQUIRE(first.ready && broken.ready);
    broken.EditFont().defaultSize = 0;
    const CookedAsset wrong[] = {broken.Face(), CookFont(broken)};
    FontScene fixed("Fixed");
    const CookedAsset after[] = {fixed.Face(), CookFont(fixed)};
    REQUIRE(broken.ready && fixed.ready);
    SavedFonts savedWrong;
    SavedFonts savedFixed;
    REQUIRE(savedWrong.Cook(wrong) && savedFixed.Cook(after));
    FontManagerRig rig;
    REQUIRE(rig.Start(before, FontRigOptions{.refreshable = true}));
    UiAssetFonts fonts(rig.env.allocator, rig.Manager());
    REQUIRE(fonts.Acquire(FontKey));
    REQUIRE(Finish(rig, fonts));
    const UiFontState old = fonts.Find(FontKey);
    REQUIRE(IsReady(old));
    const uint64 revision = fonts.Revision();

    REQUIRE(rig.Refresh(savedWrong, FontAssetScene::FontPackage));
    REQUIRE(Finish(rig, fonts));
    CHECK(fonts.Find(FontKey).version == old.version && fonts.Revision() == revision);
    REQUIRE(IsReady(fonts.Find(FontKey)));
    CHECK(FirstEntry(fonts.Find(FontKey)).name == "Regular" && logs.Count() == 1);

    REQUIRE(rig.Refresh(savedFixed, FontAssetScene::FontPackage));
    REQUIRE(Finish(rig, fonts));
    const UiFontState made = fonts.Find(FontKey);
    REQUIRE(IsReady(made));
    CHECK(made.version != old.version && FirstEntry(made).name == "Fixed" && logs.Count() == 1);
}

// 처음부터 잘못된 글꼴도 고쳐 저장하면 쓴다.
TEST(UiAssetFonts_RecoversWhenTheAssetIsFixed) {
    FontScene broken("Broken");
    REQUIRE(broken.ready);
    broken.EditFont().defaultSize = 0;
    const CookedAsset before[] = {broken.Face(), CookFont(broken)};
    FontScene fixed("Fixed");
    const CookedAsset after[] = {fixed.Face(), CookFont(fixed)};
    REQUIRE(broken.ready && fixed.ready);
    SavedFonts saved;
    REQUIRE(saved.Cook(after));
    FontManagerRig rig;
    REQUIRE(rig.Start(before, FontRigOptions{.refreshable = true}));
    UiAssetFonts fonts(rig.env.allocator, rig.Manager());
    REQUIRE(fonts.Acquire(FontKey));
    REQUIRE(Finish(rig, fonts));
    CHECK(fonts.Find(FontKey).status == UiAssetStatus::Failed);

    REQUIRE(rig.Refresh(saved, FontAssetScene::FontPackage));
    REQUIRE(Finish(rig, fonts));
    REQUIRE(IsReady(fonts.Find(FontKey)));
    CHECK(FirstEntry(fonts.Find(FontKey)).name == "Fixed");
}

// 호스트 기본 글꼴을 쓰라는 에셋이다.
TEST(UiAssetFonts_ADefaultStyleFontHasNoSpec) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    scene.EditFont().runtimeSource = FontRuntimeSource::DefaultStyle;
    const CookedAsset assets[] = {CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    UiAssetFonts fonts(rig.env.allocator, rig.Manager());
    REQUIRE(fonts.Acquire(FontKey));
    REQUIRE(Finish(rig, fonts));
    const UiFontState state = fonts.Find(FontKey);
    CHECK(state.status == UiAssetStatus::Ready && state.spec == nullptr);
}

// 어느 할당이 실패해도 글꼴을 잃지 않는다. Acquire는 오류를 돌려주고 Update는 다음에 다시 한다.
TEST(UiAssetFonts_SurvivesOutOfMemory) {
    constexpr uint64 MaxAttempts = 100;
    FontScene scene;
    const CookedAsset assets[] = {scene.Face(), CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    for (const bool resident : {false, true}) {
        uint64 failures = 0;
        for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
            REQUIRE(rig.Drain());
            AssetLease lease;
            if (resident) {
                lease = rig.Load(FontAssetScene::FontPackage);
                REQUIRE(lease.IsValid());
            }

            test::NFailAllocator failing(rig.env.allocator);
            UiAssetFonts fonts(failing, rig.Manager());
            failing.FailOnAttempt(attempt);
            const auto acquired = fonts.Acquire(FontKey);
            failing.DisableFailure();
            if (acquired) {
                break;
            }

            ++failures;
            CHECK(acquired.Error() == ErrorCode::OutOfMemory && fonts.FontCount() == 0);
            REQUIRE(fonts.Acquire(FontKey));
            REQUIRE(Finish(rig, fonts));
            CHECK(IsReady(fonts.Find(FontKey)));
        }

        CHECK(failures > 0 && failures < MaxAttempts);
    }

    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        REQUIRE(rig.Drain());
        test::NFailAllocator failing(rig.env.allocator);
        UiAssetFonts fonts(failing, rig.Manager());
        REQUIRE(fonts.Acquire(FontKey));
        REQUIRE(rig.rig.Settle());
        failing.FailOnAttempt(attempt);
        const bool loading = fonts.Update();
        failing.DisableFailure();
        if (!loading) {
            CHECK(IsReady(fonts.Find(FontKey)));
            break;
        }

        ++failures;
        CHECK(fonts.Find(FontKey).status == UiAssetStatus::Loading && fonts.Revision() == 0);
        CHECK(!fonts.Update() && IsReady(fonts.Find(FontKey)));
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

// 새 판을 요청하다 메모리가 모자라도 앞 판을 두고 다음에 다시 요청한다.
TEST(UiAssetFonts_RequestsAgainAfterOutOfMemory) {
    constexpr uint64 MaxAttempts = 100;
    FontScene first;
    const CookedAsset before[] = {first.Face(), CookFont(first)};
    FontScene second("Second");
    const CookedAsset after[] = {second.Face(), CookFont(second)};
    REQUIRE(first.ready && second.ready);
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        SavedFonts saved;
        REQUIRE(saved.Cook(after));
        FontManagerRig rig;
        REQUIRE(rig.Start(before, FontRigOptions{.refreshable = true}));
        test::NFailAllocator failing(rig.env.allocator);
        UiAssetFonts fonts(failing, rig.Manager());
        REQUIRE(fonts.Acquire(FontKey));
        REQUIRE(Finish(rig, fonts));
        const uint64 version = fonts.Find(FontKey).version;
        REQUIRE(rig.Refresh(saved, FontAssetScene::FontPackage));
        failing.FailOnAttempt(attempt);
        CHECK(fonts.Update());
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(IsReady(fonts.Find(FontKey)) && fonts.Find(FontKey).version == version);
        REQUIRE(Finish(rig, fonts));
        REQUIRE(IsReady(fonts.Find(FontKey)));
        CHECK(FirstEntry(fonts.Find(FontKey)).name == "Second");
        if (!failed) {
            break;
        }

        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

// 읽는 도중에도 끝낼 수 있고, 그 뒤에는 AssetManager를 부르지 않는다.
TEST(UiAssetFonts_ShutsDownBeforeTheAssets) {
    FontScene scene;
    const CookedAsset assets[] = {scene.Face(), CookFont(scene)};
    REQUIRE(scene.ready);
    for (const bool loaded : {false, true}) {
        FontManagerRig rig;
        REQUIRE(rig.Start(assets));
        UiAssetFonts fonts(rig.env.allocator, rig.Manager());
        REQUIRE(fonts.Acquire(FontKey));
        if (loaded) {
            REQUIRE(Finish(rig, fonts));
        }

        const uint64 revision = fonts.Revision();
        fonts.Shutdown();
        fonts.Shutdown();
        CHECK(fonts.Revision() == revision + 1 && fonts.FontCount() == 0);
        REQUIRE(rig.Manager().Shutdown());
        rig.rig.manager.Reset();
        const auto acquired = fonts.Acquire(FontKey);
        CHECK(!acquired && acquired.Error() == ErrorCode::Destroyed);
        CHECK(fonts.Find(FontKey).status == UiAssetStatus::Failed && !fonts.IsLoading());
        CHECK(!fonts.Update());
        fonts.Release(FontKey);
    }

    // 버린 읽기의 늦은 통지는 사라진 소스에 닿지 않는다.
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    {
        UiAssetFonts fonts(rig.env.allocator, rig.Manager());
        REQUIRE(fonts.Acquire(FontKey));
    }

    REQUIRE(rig.Drain());
    CHECK(!rig.rig.IsLoaded(FontAssetScene::FontPackage));
}

// 실제 글꼴로 글자를 만든다: 읽는 동안 기다리고, 읽으면 호스트 글꼴과 다른 face로 그린다.
TEST(UiAssetFonts_FontTextDrawsWithTheAsset) {
    SystemAllocator allocator;
    Array<uint8> roboto(allocator);
    REQUIRE(textlayouttest::ReadTestFile(fonttexttest::RobotoPath, roboto));
    FontAssetScene scene;
    REQUIRE(scene.ready);
    scene.AddDefaultEntry("Regular");
    // 쓸 때 sidecar에서 읽는다.
    const CookedAsset assets[] = {CookFace(scene, roboto.View(), PackageBulkPlacement::Sidecar),
                                  CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    UiAssetFonts fonts(allocator, rig.Manager());
    NullUiRenderer renderer(allocator);
    FontText text(allocator, renderer);
    REQUIRE(fonttexttest::InitializeRoboto(allocator, text));
    auto source = text.AddFontSource(fonts);
    REQUIRE(source);
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, text, source.Value());
    REQUIRE(shaper);
    const auto bind = [&](UiAssetKey key) noexcept {
        auto label = MakeStyledLabel(allocator, shaper.Value(), Text::FromValue("H"),
                                     {.size = 12.0f, .font = key});
        return label ? label.Value() : SharedPtr<TextLabel>{};
    };
    const auto faceOf = [](const TextLabel& label) noexcept {
        return label.ShapedGlyphs().Size() == 1 ? label.ShapedGlyphs()[0].glyph.source.face
                                                : text::FontFaceId{};
    };
    {
        const auto host = bind({});
        const auto label = bind(FontKey);
        REQUIRE(host && label);
        CHECK(label->IsTextPending() && fonts.FontCount() == 1);
        REQUIRE(Finish(rig, fonts));
        CHECK(text.BeginFrame());
        REQUIRE(label->RefreshText(TextContextSnapshot::Source()));
        CHECK(!label->IsTextPending() && rig.streamed.reads > 0);
        CHECK(!faceOf(*label).IsNull() && faceOf(*label) != faceOf(*host));
        // 이제 준비되어 있으므로 첫 셰이핑부터 그 글꼴이다.
        const auto second = bind(FontKey);
        REQUIRE(second);
        CHECK(!second->IsTextPending() && faceOf(*second) == faceOf(*label));
    }

    text.RemoveFontSource(source.Value());
    CHECK(fonts.FontCount() == 0 && fonts.AttachedTextCount() == 0);
    fonts.Shutdown();
    REQUIRE(rig.Manager().Shutdown());
    rig.rig.manager.Reset();
}

} // namespace rocks::ui::ui_asset_fonts_tests
