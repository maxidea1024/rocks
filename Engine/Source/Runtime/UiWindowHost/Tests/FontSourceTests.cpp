#include "../../TextLayout/Tests/FontSourceTestSupport.h"
#include "FontTextTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextContext.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Assets/UiFontSource.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>

// FontText에 붙인 글꼴 소스다(Docs/Design/UiToolkit 53.21.5절): 준비, 실패, 새 판, 메모리 부족 뒤
// 다시 하기, 사용권, 소스마다 따로 세는 세대, 떼기와 종료 순서. 어느 글꼴로 그렸는지는 글리프의
// face 번호로 본다 — 자료가 따로인 글꼴은 face도 따로다.

namespace rocks::ui::font_source_tests {

using fonttexttest::InitializeRoboto;

constexpr float SourceFontSize = 12.0f;
constexpr UiAssetKey TitleFont{Guid{0x5321, 1}};
constexpr UiAssetKey BodyFont{Guid{0x5321, 2}};
// 할당을 하나씩 실패시켜 볼 때의 상한이다(이보다 많이 할당하지 않는다).
constexpr uint64 MaxFailedAttempts = 200;

// 시험이 상태를 정하는 글꼴 소스다. 시험이 바꾼 상태는 Publish가 한꺼번에 드러낸다.
class FakeFontSource final : public UiFontSource {
public:
    struct Entry {
        UiAssetKey key;
        uint32 uses = 0;
        UiFontState state;
        text::CompositeTypefaceEntry regular[1];
        text::CompositeTypefaceEntry japanese[1];
        text::CompositeSubTypeface sub[1];
        text::CompositeFontSpec spec;
    };

    static constexpr usize MaxEntries = 2;

    explicit FakeFontSource(Allocator& allocator) noexcept : allocator_(allocator) {
        entries[0].key = TitleFont;
        entries[1].key = BodyFont;
    }

    Result<void> Acquire(UiAssetKey key) noexcept override {
        Entry* const entry = At(key);
        if (acquireError != ErrorCode::None || entry == nullptr) {
            return Result<void>::Failure(entry == nullptr ? ErrorCode::NotFound : acquireError);
        }

        ++entry->uses;
        return Result<void>::Success();
    }

    void Release(UiAssetKey key) noexcept override {
        Entry* const entry = At(key);
        if (entry == nullptr || entry->uses == 0) {
            platform::Fatal("A test font was released more often than it was acquired");
        }

        --entry->uses;
    }

    UiFontState Find(UiAssetKey key) const noexcept override {
        for (const Entry& entry : entries) {
            if (entry.key == key && entry.uses != 0) {
                return entry.state;
            }
        }

        return {.status = UiAssetStatus::Failed};
    }

    uint64 Revision() const noexcept override {
        return revision;
    }

    Entry* At(UiAssetKey key) noexcept {
        for (Entry& entry : entries) {
            if (entry.key == key) {
                return &entry;
            }
        }

        return nullptr;
    }

    // key를 새 자료의 글꼴로 준비시킨다. 부를 때마다 다른 자료라 face도 다르다.
    bool SetReady(UiAssetKey key, bool withJapanese = false) noexcept {
        Array<uint8> bytes(allocator_);
        if (!textlayouttest::ReadTestFile(fonttexttest::RobotoPath, bytes)) {
            return false;
        }

        auto data = text::FontFaceData::TryCreate(allocator_, bytes.View());
        auto japanese = text::FontFaceData::TryCreate(allocator_, bytes.View());
        if (!data || !japanese) {
            return false;
        }

        Entry& entry = *At(key);
        entry.regular[0] = {.name = "Regular", .face = {.data = Move(data.Value())}};
        entry.spec = {.defaultTypeface = entry.regular};
        if (withJapanese) {
            entry.japanese[0] = {.name = "Regular", .face = {.data = Move(japanese.Value())}};
            entry.sub[0] = {.typeface = entry.japanese, .ranges = Letters, .cultures = Japanese};
            entry.spec.subTypefaces = entry.sub;
        }

        SetState(key, UiAssetStatus::Ready, &entry.spec);
        return true;
    }

    void SetState(UiAssetKey key, UiAssetStatus status,
                  const text::CompositeFontSpec* spec = nullptr) noexcept {
        Entry& entry = *At(key);
        entry.state = {.status = status, .spec = spec, .version = entry.state.version + 1};
        ++revision;
    }

    Entry entries[MaxEntries];
    uint64 revision = 0;
    ErrorCode acquireError = ErrorCode::None;

private:
    static constexpr text::CodePointRange Letters[] = {{'A', 'z'}};
    static constexpr StringView Japanese[] = {"ja"};

    Allocator& allocator_;
};

// UiWindowHost 범주의 Warning 수를 센다.
class HostWarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == StringView("UiWindowHost") && event.level == LogLevel::Warning) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

struct HostWarnings {
    HostWarnings() noexcept : logs(allocator, Config()) {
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
    HostWarningSink sink;
    LogSystem logs;
    LogInstallScope installed{logs};
};

// 소스 하나를 붙인 글꼴이다. 소스가 FontText보다 오래 산다.
struct SourceBench {
    SystemAllocator allocator;
    test::NFailAllocator fontAllocator{allocator};
    NullUiRenderer renderer{allocator};
    FakeFontSource source{allocator};
    FontText font{fontAllocator, renderer};
    UiFontSourceId id = UiFontSourceId::None;
    SharedPtr<FontTextShaper> shaper;
    // 소스 없는 셰이퍼다(에디터 셸).
    SharedPtr<FontTextShaper> plain;

    bool Build() noexcept {
        if (!InitializeRoboto(allocator, font)) {
            return false;
        }

        auto added = font.AddFontSource(source);
        if (!added) {
            return false;
        }

        id = added.Value();
        auto made = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font, id);
        auto other = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, font);
        if (!made || !other) {
            return false;
        }

        shaper = made.Value();
        plain = other.Value();
        return true;
    }

    SharedPtr<TextLabel> Bind(StringView text, UiAssetKey key) noexcept {
        auto label = MakeStyledLabel(allocator, shaper, Text::FromValue(text),
                                     {.size = SourceFontSize, .font = key});
        return label ? label.Value() : SharedPtr<TextLabel>{};
    }

    // 호스트 기본 글꼴로 그린 글자의 face다.
    text::FontFaceId HostFace() noexcept {
        TextLabel label(allocator);
        return font.SetText(label, "H", FontStyle{.size = SourceFontSize}) ? FaceOf(label)
                                                                           : text::FontFaceId{};
    }

    static text::FontFaceId FaceOf(const TextLabel& label, usize glyph = 0) noexcept {
        return glyph < label.ShapedGlyphs().Size() ? label.ShapedGlyphs()[glyph].glyph.source.face
                                                   : text::FontFaceId{};
    }
};

Result<void> Refresh(TextLabel& label) noexcept {
    return label.RefreshText(TextContextSnapshot::Source());
}

// 읽는 동안 기다리다가 BeginFrame에서 준비된다. 그 앞에 셰이핑한 다른 글자가 상태를 먼저 바꾸지
// 않으며, 다른 셰이퍼의 세대는 그대로다.
TEST(UiWindowHost_AssetFontArrivesAtTheFrameStart) {
    SourceBench bench;
    REQUIRE(bench.Build());
    const text::FontFaceId host = bench.HostFace();
    REQUIRE(!host.IsNull());
    const auto label = bench.Bind("H", TitleFont);
    REQUIRE(label);
    CHECK(label->IsTextPending() && label->GetText() == "H");
    CHECK(bench.source.entries[0].uses == 1 && bench.source.entries[1].uses == 0);
    CHECK(!bench.font.BeginFrame());

    const uint64 generation = bench.shaper->ShapingGeneration();
    const uint64 plain = bench.plain->ShapingGeneration();
    REQUIRE(bench.source.SetReady(TitleFont));
    const auto early = bench.Bind("H", TitleFont);
    REQUIRE(early);
    CHECK(early->IsTextPending() && bench.shaper->ShapingGeneration() == generation);

    const uint64 resources = bench.font.ResourceRevision();
    CHECK(bench.font.BeginFrame());
    CHECK(bench.shaper->ShapingGeneration() == generation + 1);
    CHECK(bench.plain->ShapingGeneration() == plain && bench.font.ShapingGeneration() == plain);
    // 놓을 옛 글꼴이 없으므로 글리프를 비우지 않는다.
    CHECK(bench.font.ResourceRevision() == resources);
    REQUIRE(Refresh(*label) && Refresh(*early));
    CHECK(!label->IsTextPending() && !early->IsTextPending());
    const text::FontFaceId face = SourceBench::FaceOf(*label);
    CHECK(!face.IsNull() && face != host && SourceBench::FaceOf(*early) == face);
    CHECK(bench.source.entries[0].uses == 1 && bench.font.AssetFontCount() == 1);
    CHECK(!bench.font.BeginFrame());

    // 이미 준비된 에셋은 첫 셰이핑에 바로 쓴다.
    REQUIRE(bench.source.SetReady(BodyFont));
    const auto resident = bench.Bind("H", BodyFont);
    REQUIRE(resident);
    CHECK(!resident->IsTextPending() && SourceBench::FaceOf(*resident) != face);
    CHECK(!bench.font.BeginFrame());
}

// 읽지 못한 글꼴, 만들 수 없는 기술, 소스 없는 셰이퍼는 호스트 기본 글꼴로 보이고 키마다 한 번
// 알린다. DefaultStyle 에셋(기술이 null)은 알리지 않는다.
TEST(UiWindowHost_UnusableAssetFontFallsBackToTheHostFont) {
    HostWarnings logs;
    SourceBench bench;
    REQUIRE(bench.Build());
    const text::FontFaceId host = bench.HostFace();
    const uint32 before = logs.Count();
    bench.source.SetState(TitleFont, UiAssetStatus::Failed);
    const auto first = bench.Bind("H", TitleFont);
    const auto second = bench.Bind("HH", TitleFont);
    REQUIRE(first && second);
    CHECK(SourceBench::FaceOf(*first) == host && SourceBench::FaceOf(*second) == host);
    CHECK(logs.Count() == before + 1);

    // 준비되면 그 글꼴로 바뀌고, 다시 실패하면 또 알린다.
    REQUIRE(bench.source.SetReady(TitleFont));
    CHECK(bench.font.BeginFrame());
    REQUIRE(Refresh(*first));
    CHECK(SourceBench::FaceOf(*first) != host && logs.Count() == before + 1);
    // face가 하나도 없는 기술이다.
    const text::CompositeFontSpec broken;
    bench.source.SetState(TitleFont, UiAssetStatus::Ready, &broken);
    CHECK(bench.font.BeginFrame());
    REQUIRE(Refresh(*first));
    CHECK(SourceBench::FaceOf(*first) == bench.HostFace() && logs.Count() == before + 2);

    bench.source.SetState(BodyFont, UiAssetStatus::Ready);
    const auto standard = bench.Bind("H", BodyFont);
    REQUIRE(standard);
    CHECK(SourceBench::FaceOf(*standard) == bench.HostFace() && logs.Count() == before + 2);

    TextLabel sourceless(bench.allocator);
    for (const UiAssetKey key : {TitleFont, TitleFont, BodyFont}) {
        REQUIRE(bench.font.SetText(sourceless, "H", {.size = SourceFontSize, .font = key}));
        CHECK(SourceBench::FaceOf(sourceless) == bench.HostFace());
    }

    CHECK(logs.Count() == before + 4);
}

// 준비된 글꼴의 파일을 끝내 읽지 못하면 그 글자를 호스트 기본 글꼴로 보인다. 준비 중이던 편집
// 글자도 풀려 입력을 받는다.
TEST(UiWindowHost_UnreadableAssetFontFilesUseTheHostFont) {
    const uint8 bytes[] = {1, 2, 3};
    textlayouttest::FontReadGate gate(bytes);
    SourceBench bench;
    REQUIRE(bench.Build());
    const text::FontFaceId host = bench.HostFace();
    const auto data = textlayouttest::GatedFontSource::MakeDeferred(bench.allocator, gate);
    REQUIRE(data);
    const text::CompositeTypefaceEntry entries[] = {{.name = "Regular", .face = {.data = data}}};
    const text::CompositeFontSpec spec{.defaultTypeface = entries};
    bench.font.SetAsyncFaceLoading(true);
    bench.source.SetState(TitleFont, UiAssetStatus::Ready, &spec);
    const auto label = bench.Bind("H", TitleFont);
    REQUIRE(label);
    TextLabel mixed(bench.allocator);
    const FontStyle title{.size = SourceFontSize, .font = TitleFont};
    const FontStyle plain{.size = SourceFontSize};
    const TextShapeRun runs[] = {{.byteEnd = 1, .font = plain}, {.byteEnd = 2, .font = title}};
    const auto shapeMixed = [&]() noexcept {
        return bench.shaper->ShapeRuns(bench.allocator, mixed, "HH", runs, {.defaultFont = plain});
    };
    REQUIRE(shapeMixed());
    CHECK(label->IsTextPending() && mixed.IsTextPending() && gate.begun == 1);

    gate.CompleteAll(ErrorCode::IoError);
    REQUIRE(bench.font.BeginFrame());
    REQUIRE(Refresh(*label) && shapeMixed());
    CHECK(!label->IsTextPending() && SourceBench::FaceOf(*label) == host);
    CHECK(!mixed.IsTextPending() && SourceBench::FaceOf(mixed) == host);
    CHECK(SourceBench::FaceOf(mixed, 1) == host && !bench.font.IsLoadingFaces());
    // 비동기가 꺼져 있어도 같다.
    bench.font.SetAsyncFaceLoading(false);
    TextLabel direct(bench.allocator);
    REQUIRE(bench.font.SetText(direct, "H", title, bench.id));
    CHECK(SourceBench::FaceOf(direct) == host && gate.begun == 1);
}

// 새 판이 준비되면 글리프를 비우고 옛 face를 닫는다. 읽는 동안에는 앞 판이 보인다.
TEST(UiWindowHost_NewFontVersionFlushesTheOldFaces) {
    SourceBench bench;
    REQUIRE(bench.Build() && bench.source.SetReady(TitleFont));
    const auto label = bench.Bind("H", TitleFont);
    REQUIRE(label);
    const text::FontFaceId old = SourceBench::FaceOf(*label);
    REQUIRE(!old.IsNull());
    const uint64 generation = bench.shaper->ShapingGeneration();
    const uint64 resources = bench.font.ResourceRevision();
    // 다른 키가 바뀐 것은 이 글꼴과 상관없다.
    bench.source.SetState(BodyFont, UiAssetStatus::Loading);
    CHECK(!bench.font.BeginFrame() && bench.shaper->ShapingGeneration() == generation);

    REQUIRE(bench.source.SetReady(TitleFont));
    CHECK(bench.font.BeginFrame());
    CHECK(bench.font.ResourceRevision() == resources + 1);
    CHECK(bench.shaper->ShapingGeneration() > generation);
    // 옛 face의 글리프는 더 그리지 않는다.
    auto gone = bench.font.Resolve(label->ShapedGlyphs()[0].glyph.source, 1.0f, {});
    REQUIRE(gone);
    CHECK(gone.Value().resource.IsNull());
    REQUIRE(Refresh(*label));
    CHECK(SourceBench::FaceOf(*label) != old && !SourceBench::FaceOf(*label).IsNull());
}

// 조합 글꼴을 만들 메모리가 없으면 지금 상태를 두고 다음 프레임에 다시 한다.
TEST(UiWindowHost_AssetFontRetriesAfterRunningOutOfMemory) {
    SourceBench bench;
    REQUIRE(bench.Build());
    const auto label = bench.Bind("H", TitleFont);
    REQUIRE(label && bench.source.SetReady(TitleFont));
    const uint64 generation = bench.shaper->ShapingGeneration();
    bench.fontAllocator.FailFromAttempt(1);
    CHECK(!bench.font.BeginFrame());
    bench.fontAllocator.DisableFailure();
    CHECK(bench.shaper->ShapingGeneration() == generation && label->IsTextPending());
    CHECK(bench.font.BeginFrame());
    REQUIRE(Refresh(*label));
    const text::FontFaceId first = SourceBench::FaceOf(*label);
    CHECK(!first.IsNull());

    // 새 판도 같다. 그동안 앞 판으로 셰이핑한다.
    REQUIRE(bench.source.SetReady(TitleFont));
    const uint64 resources = bench.font.ResourceRevision();
    bench.fontAllocator.FailFromAttempt(1);
    CHECK(!bench.font.BeginFrame());
    bench.fontAllocator.DisableFailure();
    const auto meanwhile = bench.Bind("HH", TitleFont);
    REQUIRE(meanwhile);
    CHECK(SourceBench::FaceOf(*meanwhile) == first);
    CHECK(bench.font.BeginFrame() && bench.font.ResourceRevision() == resources + 1);
    REQUIRE(Refresh(*label));
    CHECK(SourceBench::FaceOf(*label) != first);
}

// 기다리던 레이블이 준비된 뒤의 셰이핑에 실패하면 다음 프레임이 다시 부른다. 앞 글자가 보이는
// 레이블의 실패는 세대를 올리지 않는다.
TEST(UiWindowHost_PendingLabelIsShapedAgainAfterAFailure) {
    SourceBench bench;
    REQUIRE(bench.Build());
    const auto label = bench.Bind("H", TitleFont);
    REQUIRE(label && bench.source.SetReady(TitleFont) && bench.font.BeginFrame());
    const uint64 generation = bench.shaper->ShapingGeneration();
    bench.fontAllocator.FailFromAttempt(1);
    CHECK(Refresh(*label).Error() == ErrorCode::OutOfMemory);
    bench.fontAllocator.DisableFailure();
    CHECK(label->IsTextPending() && bench.shaper->ShapingGeneration() == generation);
    CHECK(bench.font.BeginFrame());
    CHECK(bench.shaper->ShapingGeneration() == generation + 1);
    REQUIRE(Refresh(*label));
    CHECK(!label->IsTextPending());

    bench.fontAllocator.FailFromAttempt(1);
    CHECK(bench.shaper->ShapeStyled(*label, "HH", {.size = SourceFontSize, .font = TitleFont})
              .Error() == ErrorCode::OutOfMemory);
    bench.fontAllocator.DisableFailure();
    CHECK(label->GetText() == "H" && !bench.font.BeginFrame());
    CHECK(bench.shaper->ShapingGeneration() == generation + 1);

    // 소스가 거부한 첫 사용은 기록을 남기지 않는다.
    bench.source.acquireError = ErrorCode::OutOfMemory;
    TextLabel refused(bench.allocator);
    const FontStyle body{.size = SourceFontSize, .font = BodyFont};
    CHECK(bench.shaper->ShapeStyled(refused, "H", body).Error() == ErrorCode::OutOfMemory);
    CHECK(bench.font.AssetFontCount() == 1);
    bench.source.acquireError = ErrorCode::None;
    REQUIRE(bench.shaper->ShapeStyled(refused, "H", body));
    CHECK(refused.IsTextPending() && bench.font.AssetFontCount() == 2);
}

// 글꼴이 섞인 문단은 어느 할당이 실패해도 다시 하기를 부탁한다. 소스를 주지 않은 셰이퍼와 뗀
// 소스의 부탁은 다른 소스의 세대를 건드리지 않는다.
TEST(UiWindowHost_PendingParagraphIsShapedAgainAfterAnyFailure) {
    SourceBench bench;
    REQUIRE(bench.Build());
    const FontStyle style{.size = SourceFontSize, .font = TitleFont};
    const TextShapeRun runs[] = {{.byteEnd = 1, .font = {.size = SourceFontSize}},
                                 {.byteEnd = 2, .font = style}};
    TextLabel label(bench.allocator);
    const auto shape = [&]() noexcept {
        return bench.shaper->ShapeRuns(bench.allocator, label, "HH", runs, {.defaultFont = style});
    };
    REQUIRE(shape());
    REQUIRE(label.IsTextPending() && bench.source.SetReady(TitleFont) && bench.font.BeginFrame());

    uint32 failures = 0;
    bool ready = false;
    for (uint64 attempt = 1; !ready && attempt < MaxFailedAttempts; ++attempt) {
        const uint64 generation = bench.shaper->ShapingGeneration();
        bench.fontAllocator.FailOnAttempt(attempt);
        ready = static_cast<bool>(shape());
        bench.fontAllocator.DisableFailure();
        if (!ready) {
            ++failures;
            CHECK(label.IsTextPending());
            CHECK(bench.font.BeginFrame());
            CHECK(bench.shaper->ShapingGeneration() > generation);
        }
    }

    CHECK(ready && failures > 0 && !label.IsTextPending());

    const uint64 generation = bench.shaper->ShapingGeneration();
    const uint64 plain = bench.plain->ShapingGeneration();
    bench.plain->RequestReshape();
    CHECK(bench.font.BeginFrame());
    CHECK(bench.plain->ShapingGeneration() == plain + 1);
    CHECK(bench.shaper->ShapingGeneration() == generation && !bench.font.BeginFrame());
}

// 글꼴은 그것을 쓰는 레이블이 하나도 없을 때만 놓인다. 화면에 없는 레이블, 묶지 않은 레이블,
// 기다리는 레이블, 가림 글자와 빈 칸도 쓰는 것이다.
TEST(UiWindowHost_LabelsKeepTheirAssetFonts) {
    SourceBench bench;
    REQUIRE(bench.Build() && bench.source.SetReady(TitleFont));
    const auto uses = [&bench](usize entry) noexcept { return bench.source.entries[entry].uses; };
    auto hidden = bench.Bind("H", TitleFont);
    REQUIRE(hidden);
    auto waiting = bench.Bind("H", BodyFont);
    REQUIRE(waiting && waiting->IsTextPending());
    bench.font.ReleaseUnusedFonts();
    bench.font.RequestFlush();
    REQUIRE(bench.font.BeginFrame());
    CHECK(uses(0) == 1 && uses(1) == 1);

    // 없어진 레이블의 글꼴은 다음 비움이 놓는다.
    waiting = {};
    CHECK(!bench.font.BeginFrame() && uses(1) == 1);
    bench.font.RequestFlush();
    REQUIRE(bench.font.BeginFrame());
    CHECK(uses(0) == 1 && uses(1) == 0);

    // 묶지 않은 글자다. 호스트 글꼴로 바꾸면 사용권이 없어진다.
    TextLabel loose(bench.allocator);
    const FontStyle title{.size = SourceFontSize, .font = TitleFont};
    REQUIRE(bench.shaper->ShapeStyled(loose, "H", title));
    hidden = {};
    bench.font.ReleaseUnusedFonts();
    CHECK(uses(0) == 1);
    REQUIRE(bench.shaper->ShapeStyled(loose, "H", {.size = SourceFontSize}));
    const uint64 resources = bench.font.ResourceRevision();
    bench.font.ReleaseUnusedFonts();
    CHECK(uses(0) == 0 && bench.font.AssetFontCount() == 0);
    CHECK(bench.font.BeginFrame() && bench.font.ResourceRevision() == resources + 1);

    // 편집 칸은 임시 레이블에 셰이핑한 글리프와 줄 높이를 옮긴다.
    for (const bool password : {false, true}) {
        for (const StringView text : {StringView("pw"), StringView()}) {
            auto editor = SharedPtr<EditableText>::TryMake(bench.allocator, bench.allocator,
                                                           bench.shaper, Platform{}, false);
            REQUIRE(editor && editor.Value()->SetPassword(password));
            REQUIRE(editor.Value()->Initialize(text, title));
            CHECK(!editor.Value()->IsTextPending());
            bench.font.ReleaseUnusedFonts();
            CHECK(uses(0) == 1);
            editor.Value() = {};
            bench.font.ReleaseUnusedFonts();
            CHECK(uses(0) == 0);
        }
    }
}

// 한 문단의 글꼴이 모두 준비되어야 보이고, 기다리는 동안에도 모두 읽기 시작한다. run마다 자기
// 글꼴로 그린다.
TEST(UiWindowHost_MixedParagraphWaitsForEveryAssetFont) {
    SourceBench bench;
    REQUIRE(bench.Build());
    const text::FontFaceId host = bench.HostFace();
    const FontStyle plain{.size = SourceFontSize};
    const FontStyle title{.size = SourceFontSize, .font = TitleFont};
    const FontStyle body{.size = SourceFontSize, .font = BodyFont};
    const TextShapeRun runs[] = {{.byteEnd = 1, .font = plain},
                                 {.byteEnd = 2, .font = title},
                                 {.byteEnd = 3, .font = body},
                                 {.byteEnd = 4, .font = title}};
    TextLabel label(bench.allocator);
    const auto shape = [&](const FontStyle& paragraph) noexcept {
        return bench.shaper->ShapeRuns(bench.allocator, label, "HHHH", runs,
                                       {.defaultFont = paragraph});
    };

    REQUIRE(shape(plain));
    CHECK(label.IsTextPending());
    CHECK(bench.source.entries[0].uses == 1 && bench.source.entries[1].uses == 1);
    REQUIRE(bench.source.SetReady(TitleFont) && bench.font.BeginFrame());
    REQUIRE(shape(plain));
    CHECK(label.IsTextPending());
    REQUIRE(bench.source.SetReady(BodyFont) && bench.font.BeginFrame());
    // 문단의 기본 글꼴이 에셋이어도 글꼴을 고르지 않은 run은 호스트 글꼴이다.
    for (const FontStyle& paragraph : {plain, title}) {
        REQUIRE(shape(paragraph));
        REQUIRE(!label.IsTextPending() && label.ShapedGlyphs().Size() == 4);
        const text::FontFaceId second = SourceBench::FaceOf(label, 1);
        const text::FontFaceId third = SourceBench::FaceOf(label, 2);
        CHECK(SourceBench::FaceOf(label, 0) == host && SourceBench::FaceOf(label, 3) == second);
        CHECK(second != host && third != host && second != third);
    }

    bench.font.ReleaseUnusedFonts();
    CHECK(bench.font.AssetFontCount() == 2);
}

// 소스 둘이 같은 키를 다르게 풀 수 있고, 한쪽이 준비되어도 다른 쪽의 세대는 그대로다.
TEST(UiWindowHost_FontSourcesAreIndependent) {
    SourceBench bench;
    REQUIRE(bench.Build() && bench.source.SetReady(TitleFont));
    FakeFontSource other(bench.allocator);
    auto added = bench.font.AddFontSource(other);
    REQUIRE(added);
    CHECK(added.Value() != bench.id);
    auto shaper = SharedPtr<FontTextShaper>::TryMake(bench.allocator, bench.allocator, bench.font,
                                                     added.Value());
    REQUIRE(shaper);
    const FontStyle title{.size = SourceFontSize, .font = TitleFont};
    TextLabel first(bench.allocator);
    TextLabel second(bench.allocator);
    REQUIRE(bench.shaper->ShapeStyled(first, "H", title));
    REQUIRE(shaper.Value()->ShapeStyled(second, "H", title));
    CHECK(!first.IsTextPending() && second.IsTextPending());

    const uint64 firstGeneration = bench.shaper->ShapingGeneration();
    const uint64 secondGeneration = shaper.Value()->ShapingGeneration();
    REQUIRE(other.SetReady(TitleFont) && bench.font.BeginFrame());
    CHECK(bench.shaper->ShapingGeneration() == firstGeneration);
    CHECK(shaper.Value()->ShapingGeneration() == secondGeneration + 1);
    REQUIRE(shaper.Value()->ShapeStyled(second, "H", title));
    CHECK(SourceBench::FaceOf(first) != SourceBench::FaceOf(second));
    bench.font.RemoveFontSource(added.Value());
}

// 기본 글꼴을 정한 셰이퍼는 글꼴을 고르지 않은 글자에만 그 글꼴을 쓴다. 어느 함수로 셰이핑해도
// 같다.
TEST(UiWindowHost_DefaultAssetFontFillsUnsetFonts) {
    SourceBench bench;
    REQUIRE(bench.Build());
    auto made = SharedPtr<FontTextShaper>::TryMake(bench.allocator, bench.allocator, bench.font,
                                                   bench.id, TitleFont);
    REQUIRE(made);
    FontTextShaper& shaper = *made.Value();
    const FontStyle unset{.size = SourceFontSize};
    const FontStyle body{.size = SourceFontSize, .font = BodyFont};
    const TextShapeRun runs[] = {{.byteEnd = 1, .font = unset}, {.byteEnd = 2, .font = body}};
    TextLabel sized(bench.allocator);
    TextLabel styled(bench.allocator);
    TextLabel chosen(bench.allocator);
    TextLabel mixed(bench.allocator);
    TextLabel empty(bench.allocator);
    const auto shape = [&]() noexcept {
        return shaper.Shape(sized, Text::FromValue("H"), SourceFontSize) &&
               shaper.ShapeStyled(styled, "H", unset) && shaper.ShapeStyled(chosen, "H", body) &&
               shaper.ShapeRuns(bench.allocator, mixed, "HH", runs, {.defaultFont = unset}) &&
               shaper.ShapeEmptyLine(bench.allocator, empty, unset);
    };
    // 기본 글꼴도 읽는 동안 기다린다.
    REQUIRE(shape());
    CHECK(sized.IsTextPending() && styled.IsTextPending() && mixed.IsTextPending() &&
          empty.IsTextPending());

    REQUIRE(bench.source.SetReady(TitleFont) && bench.source.SetReady(BodyFont));
    REQUIRE(bench.font.BeginFrame());
    REQUIRE(shape());
    const text::FontFaceId title = SourceBench::FaceOf(sized);
    CHECK(!title.IsNull() && title != bench.HostFace());
    CHECK(SourceBench::FaceOf(styled) == title && SourceBench::FaceOf(mixed) == title);
    CHECK(SourceBench::FaceOf(chosen) != title);
    CHECK(SourceBench::FaceOf(mixed, 1) == SourceBench::FaceOf(chosen));
    CHECK(!empty.IsTextPending() && empty.LineHeight() > 0);

    // 읽지 못한 기본 글꼴은 호스트 글꼴이다.
    bench.source.SetState(TitleFont, UiAssetStatus::Failed);
    REQUIRE(bench.font.BeginFrame());
    REQUIRE(shaper.ShapeStyled(styled, "H", unset));
    CHECK(SourceBench::FaceOf(styled) == bench.HostFace());
}

// 기본 글꼴을 넣은 문단은 할당이 실패하면 그 오류를 돌려주고, 다음 프레임에 다시 셰이핑하게 한다.
TEST(UiWindowHost_DefaultAssetFontParagraphSurvivesOutOfMemory) {
    SourceBench bench;
    REQUIRE(bench.Build() && bench.source.SetReady(TitleFont));
    test::NFailAllocator failing(bench.allocator);
    auto made = SharedPtr<FontTextShaper>::TryMake(bench.allocator, bench.allocator, bench.font,
                                                   bench.id, TitleFont);
    REQUIRE(made);
    const TextShapeRun runs[] = {{.byteEnd = 1, .font = {.size = SourceFontSize}}};
    const ParagraphShapeOptions options{.defaultFont = {.size = SourceFontSize}};
    TextLabel label(bench.allocator);
    const uint64 generation = made.Value()->ShapingGeneration();
    failing.FailOnAttempt(1);
    CHECK(made.Value()->ShapeRuns(failing, label, "H", runs, options).Error() ==
          ErrorCode::OutOfMemory);
    failing.DisableFailure();
    REQUIRE(bench.font.BeginFrame());
    CHECK(made.Value()->ShapingGeneration() == generation + 1);
    REQUIRE(made.Value()->ShapeRuns(failing, label, "H", runs, options));
    CHECK(!label.IsTextPending() && SourceBench::FaceOf(label) != bench.HostFace());
}

// 한 소스를 두 FontText가 쓰면 사용 수를 따로 센다. FontText가 먼저 없어지면 스스로 뗀다.
TEST(UiWindowHost_FontSourceIsSharedByTwoTexts) {
    SourceBench bench;
    REQUIRE(bench.Build() && bench.source.SetReady(TitleFont));
    const auto label = bench.Bind("H", TitleFont);
    REQUIRE(label);
    TextLabel survivor(bench.allocator);
    {
        FontText second(bench.allocator, bench.renderer);
        CHECK(second.AddFontSource(bench.source).Error() == ErrorCode::NotReady);
        REQUIRE(InitializeRoboto(bench.allocator, second));
        auto id = second.AddFontSource(bench.source);
        REQUIRE(id && bench.source.AttachedTextCount() == 2);
        REQUIRE(
            second.SetText(survivor, "H", {.size = SourceFontSize, .font = TitleFont}, id.Value()));
        CHECK(bench.source.entries[0].uses == 2);
    }

    // 레이블이 사용권을 쥐고 있어도 글꼴은 놓였다.
    CHECK(bench.source.AttachedTextCount() == 1 && bench.source.entries[0].uses == 1);
    CHECK(survivor.GetText() == "H");
}

// 뗀 소스의 번호로는 에셋 글꼴을 쓸 수 없고, 번호를 다시 쓰지 않는다. 호스트 글꼴의 글자는
// 그대로다.
TEST(UiWindowHost_RemovedFontSourceIsDestroyed) {
    SourceBench bench;
    REQUIRE(bench.Build() && bench.source.SetReady(TitleFont));
    const auto label = bench.Bind("H", TitleFont);
    REQUIRE(label);
    const uint64 generation = bench.shaper->ShapingGeneration();
    bench.font.RemoveFontSource(bench.id);
    CHECK(bench.source.AttachedTextCount() == 0 && bench.source.entries[0].uses == 0);
    CHECK(bench.font.AssetFontCount() == 0);
    CHECK(bench.shaper->ShapingGeneration() == generation);

    TextLabel after(bench.allocator);
    const FontStyle title{.size = SourceFontSize, .font = TitleFont};
    CHECK(bench.shaper->ShapeStyled(after, "H", title).Error() == ErrorCode::Destroyed);
    CHECK(Refresh(*label));
    CHECK(label->GetText() == "H" && !label->ShapedGlyphs().IsEmpty());
    REQUIRE(bench.shaper->ShapeStyled(after, "H", {.size = SourceFontSize}));
    bench.font.RemoveFontSource(bench.id);
    bench.font.RemoveFontSource(UiFontSourceId::None);
    CHECK(bench.source.AttachedTextCount() == 0);

    auto again = bench.font.AddFontSource(bench.source);
    REQUIRE(again);
    CHECK(again.Value() != bench.id && bench.source.AttachedTextCount() == 1);
    // 놓은 글꼴의 글리프는 다음 프레임에 비운다.
    CHECK(bench.font.BeginFrame());
    CHECK(bench.font.SetText(after, "H", title, static_cast<UiFontSourceId>(99)).Error() ==
          ErrorCode::InvalidArgument);
}

// 글꼴 언어는 호스트 글꼴과 에셋 글꼴이 함께 바뀐다. 표를 만들다 실패하면 하나도 바뀌지 않는다.
TEST(UiWindowHost_AssetFontsFollowTheFontLanguage) {
    SourceBench bench;
    REQUIRE(bench.Build() && bench.source.SetReady(TitleFont, true));
    const auto label = bench.Bind("H", TitleFont);
    REQUIRE(label);
    const text::FontFaceId standard = SourceBench::FaceOf(*label);
    bool changed = false;
    for (uint64 attempt = 1; attempt < MaxFailedAttempts && !changed; ++attempt) {
        const uint64 generation = bench.shaper->ShapingGeneration();
        bench.fontAllocator.FailOnAttempt(attempt);
        const auto set = bench.font.SetCulture("ja");
        bench.fontAllocator.DisableFailure();
        changed = static_cast<bool>(set);
        if (!changed) {
            CHECK(set.Error() == ErrorCode::OutOfMemory && bench.font.Culture().IsEmpty());
            CHECK(bench.shaper->ShapingGeneration() == generation);
            TextLabel same(bench.allocator);
            REQUIRE(
                bench.shaper->ShapeStyled(same, "H", {.size = SourceFontSize, .font = TitleFont}));
            CHECK(SourceBench::FaceOf(same) == standard);
        }
    }

    REQUIRE(changed);
    REQUIRE(Refresh(*label));
    const text::FontFaceId japanese = SourceBench::FaceOf(*label);
    CHECK(!japanese.IsNull() && japanese != standard);

    // 뒤에 준비된 글꼴도 지금 언어로 만든다.
    REQUIRE(bench.source.SetReady(BodyFont, true));
    const auto later = bench.Bind("H1", BodyFont);
    REQUIRE(later && later->ShapedGlyphs().Size() == 2);
    CHECK(SourceBench::FaceOf(*later, 0) != SourceBench::FaceOf(*later, 1));
}

} // namespace rocks::ui::font_source_tests
