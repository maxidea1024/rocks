#include "../../TextLayout/Tests/FontSourceTestSupport.h"
#include "TextLibrariesTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

using namespace rocks;
namespace font_stream_tests_file {

// 필요한 범위만 읽는 face의 시험이다(Docs/Design/Font 13.4·13.8절 B). FreeType과 HarfBuzz는 읽기
// 오류를 다 알리지 않으므로, 읽기 하나하나를 모두 실패시켜 성공했다고 한 호출의 결과가 메모리
// face와 같은지 본다.

namespace {

using textlayouttest::FontSourceLog;
using textlayouttest::LoggedFontSource;

constexpr float TestSize = 24.0f;
constexpr usize StepCount = 9;

struct FontCase {
    const char* path;
    int32 subFace;
    // shaping할 글과 그 방향, 래스터할 글자다.
    StringView text;
    bool rightToLeft;
    uint32 codePoint;
};

constexpr FontCase FontCases[] = {
    {"Engine/Source/ThirdParty/TestFontRoboto/roboto-3-classic-v3.016/hinted/static/"
     "Roboto-Regular.ttf",
     0, "AV office", false, 'g'},
    {"Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/Roboto-Ascii.otf", 0,
     "AV office", false, 'g'},
    {"Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/Roboto-NotoNaskhArabic.ttc",
     1, "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85", true, 0x0633},
    {"Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/NotoColorEmoji-U1F600.ttf", 0,
     "\xF0\x9F\x98\x80", false, 0x1F600},
    {"Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/Roboto-Regular.woff", 0,
     "AV office", false, 'g'},
    {"Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/Roboto-Regular.woff2", 0,
     "AV office", false, 'g'},
};

// 앞의 네 파일은 압축하지 않은 글꼴이다. 압축한 글꼴은 열 때마다 전체를 풀어 느리다.
constexpr usize PlainFontCaseCount = 4;

// face 호출 하나의 결과다.
struct Outcome {
    ErrorCode error = ErrorCode::None;
    uint64 value = 0;

    friend bool operator==(const Outcome&, const Outcome&) noexcept = default;
};

uint64 Mix(uint64 hash, float value) noexcept {
    return HashCombine(hash, platform::BitCast<uint32>(value));
}

struct Scene {
    explicit Scene(const FontCase& font) noexcept : font(font), bytes(allocator) {
        if (!textlayouttest::EnsureTextLibraries() ||
            !textlayouttest::ReadTestFile(font.path, bytes)) {
            return;
        }

        if (auto created = text::CreateTextBackend({.allocator = &allocator}); created) {
            backend = Move(created.Value());
        }
    }

    SharedPtr<text::FontFaceData> Stream(FontSourceLog& log, usize cacheBlocks) noexcept {
        auto made = text::FontFaceData::TryCreateStream(
            allocator, LoggedFontSource::Make(allocator, bytes.View(), log), cacheBlocks);
        return made ? Move(made.Value()) : SharedPtr<text::FontFaceData>();
    }

    Result<UniquePtr<text::BackendFace>>
    Open(const SharedPtr<const text::FontFaceData>& data) noexcept {
        return backend->OpenFace({.data = data, .subFaceIndex = font.subFace});
    }

    Outcome Shape(text::BackendFace& face, bool full) noexcept {
        Array<text::ShapedGlyph> glyphs(allocator);
        // 앞에 있던 글리프는 실패해도 그대로다.
        if (!glyphs.TryPushBack({.glyphIndex = 77})) {
            return {ErrorCode::OutOfMemory};
        }

        const text::ShapeRunRequest request{.text = font.text,
                                            .size = TestSize,
                                            .rightToLeft = font.rightToLeft,
                                            .fullShaping = full};
        const Result<void> shaped = face.Shape(request, glyphs);
        if (!shaped) {
            return {shaped.Error(), glyphs.Size() == 1 && glyphs[0].glyphIndex == 77 ? 0u : 1u};
        }

        Outcome outcome;
        for (const text::ShapedGlyph& glyph : glyphs) {
            outcome.value = HashCombine(outcome.value, glyph.glyphIndex);
            outcome.value = HashCombine(outcome.value, glyph.cluster);
            outcome.value =
                Mix(Mix(Mix(outcome.value, glyph.advance), glyph.offsetX), glyph.offsetY);
        }

        return outcome;
    }

    Outcome Rasterize(text::BackendFace& face, uint32 glyph, float outline) noexcept {
        text::GlyphBitmap bitmap(allocator);
        const Result<void> made = face.Rasterize(
            {.glyphIndex = glyph, .size = TestSize, .outline = {.size = outline}}, bitmap);
        if (!made) {
            return {made.Error()};
        }

        Outcome outcome;
        outcome.value =
            HashCombine(static_cast<uint64>(bitmap.width), static_cast<uint64>(bitmap.height));
        outcome.value = HashCombine(outcome.value, static_cast<uint64>(bitmap.bearingX));
        outcome.value = HashCombine(outcome.value, static_cast<uint64>(bitmap.bearingY));
        for (const uint8 pixel : bitmap.pixels) {
            outcome.value = HashCombine(outcome.value, pixel);
        }

        return outcome;
    }

    Outcome Geometry(text::BackendFace& face, uint32 glyph) noexcept {
        text::GlyphGeometry geometry(allocator);
        if (const Result<void> made = face.ExtractGeometry(glyph, geometry); !made) {
            return {made.Error()};
        }

        Outcome outcome{.value = geometry.unitsPerEm};
        for (const text::GeometryPoint& point : geometry.points) {
            outcome.value =
                HashCombine(outcome.value, static_cast<uint64>(static_cast<int64>(point.x)));
            outcome.value =
                HashCombine(outcome.value, static_cast<uint64>(static_cast<int64>(point.y)));
        }

        return outcome;
    }

    // step번째 호출이다. glyph는 baseline에서 안 글리프 번호라 앞 호출의 실패와 무관하다.
    Outcome Step(text::BackendFace& face, usize step, uint32 glyph) noexcept {
        switch (step) {
        case 0: {
            text::FontFaceInfo info(allocator);
            const Result<void> made = face.Info(info);
            return made ? Outcome{.value = HashCombine(HashStringBytes(info.family.View()),
                                                       info.glyphCount)}
                        : Outcome{made.Error()};
        }
        case 1:
        case 2: {
            auto made = face.Metrics(TestSize, static_cast<float>(step));
            return made
                       ? Outcome{.value =
                                     Mix(Mix(Mix(0, made.Value().ascender), made.Value().descender),
                                         made.Value().lineHeight)}
                       : Outcome{made.Error()};
        }
        case 3: {
            auto made = face.GlyphIndex(font.codePoint);
            return made ? Outcome{.value = made.Value()} : Outcome{made.Error()};
        }
        case 4:
            return Shape(face, true);
        case 5:
            return Shape(face, false);
        case 6:
            return Rasterize(face, glyph, 0.0f);
        case 7:
            return Rasterize(face, glyph, 2.0f);
        default:
            return Geometry(face, glyph);
        }
    }

    // 메모리 face의 결과를 적는다.
    bool MakeBaseline() noexcept {
        if (backend.Get() == nullptr) {
            return false;
        }

        auto data = text::FontFaceData::TryCreate(allocator, bytes.View());
        auto face =
            data ? Open(data.Value()) : Result<UniquePtr<text::BackendFace>>::Failure(data.Error());
        auto index =
            face ? face.Value()->GlyphIndex(font.codePoint) : Result<uint32>::Failure(face.Error());
        if (!index || index.Value() == 0) {
            return false;
        }

        glyph = index.Value();
        for (usize step = 0; step < StepCount; ++step) {
            baseline[step] = Step(*face.Value(), step, glyph);
        }

        return true;
    }

    const FontCase& font;
    SystemAllocator allocator;
    Array<uint8> bytes;
    UniquePtr<text::TextBackend> backend;
    uint32 glyph = 0;
    Outcome baseline[StepCount];
};

// 읽기가 자주 일어나게 작은 블록과 작은 cache를 쓴다.
constexpr uint64 SmallBlock = 4096;
constexpr usize SmallCache = 4;

} // namespace

// 스트림 face의 모든 결과가 메모리 face와 같다. 지연 자료도 같다.
TEST(TextLayoutBackend_StreamedFacesMatchMemoryFaces) {
    for (const FontCase& font : FontCases) {
        Scene scene(font);
        REQUIRE(scene.MakeBaseline());
        // 글자가 실제로 그려졌다(빈 결과끼리 같은 것이 아니다).
        CHECK(scene.baseline[4].error == ErrorCode::None);
        CHECK(scene.baseline[6].error == ErrorCode::None && scene.baseline[6].value != 0);

        FontSourceLog streamLog{.blockBytes = SmallBlock, .firstBlockBytes = SmallBlock - 48};
        FontSourceLog deferredLog;
        auto stream = scene.Stream(streamLog, SmallCache);
        auto deferred = text::FontFaceData::TryCreateDeferred(
            scene.allocator,
            LoggedFontSource::Make(scene.allocator, scene.bytes.View(), deferredLog));
        REQUIRE(stream && deferred);
        auto memory = text::FontFaceData::TryCreate(scene.allocator, scene.bytes.View());
        REQUIRE(memory);
        const int32 subFaces = scene.backend->CountSubFaces(*memory.Value()).Value();
        auto streamCount = scene.backend->CountSubFaces(*stream);
        CHECK(streamCount && streamCount.Value() == subFaces);

        auto streamed = scene.Open(stream);
        auto loaded = scene.Open(deferred.Value());
        REQUIRE(streamed && loaded);
        CHECK(deferredLog.closes == 1);
        for (usize step = 0; step < StepCount; ++step) {
            CHECK((scene.Step(*streamed.Value(), step, scene.glyph) == scene.baseline[step]));
            CHECK((scene.Step(*loaded.Value(), step, scene.glyph) == scene.baseline[step]));
        }

        CHECK(streamLog.reads > 0 && streamLog.unalignedReads == 0);
        CHECK(streamed.Value()->Failure() == ErrorCode::None);
    }
}

// 읽기 하나가 실패하는 모든 경우다. 성공했다고 한 호출의 결과는 메모리 face와 같고, 실패한 호출은
// 소스의 오류를 준다. 다시 시도할 수 있는 오류 뒤에는 다음 호출이 스스로 회복한다.
TEST(TextLayoutBackend_StreamedFacesSurviveEveryReadFailure) {
    for (const FontCase& font : FontCases) {
        Scene scene(font);
        REQUIRE(scene.MakeBaseline());
        FontSourceLog clean{.blockBytes = SmallBlock};
        {
            auto data = scene.Stream(clean, SmallCache);
            REQUIRE(data);
            auto face = scene.Open(data);
            REQUIRE(face);
            for (usize step = 0; step < StepCount; ++step) {
                (void)scene.Step(*face.Value(), step, scene.glyph);
            }
        }

        REQUIRE(clean.reads > 0);
        bool sound = true;
        for (const bool permanent : {true, false}) {
            const ErrorCode injected = permanent ? ErrorCode::IoError : ErrorCode::Cancelled;
            for (uint64 failAt = 1; failAt <= clean.reads; ++failAt) {
                FontSourceLog log{.blockBytes = SmallBlock, .failFrom = failAt, .error = injected};
                auto data = scene.Stream(log, SmallCache);
                REQUIRE(data);
                auto face = scene.Open(data);
                if (!face) {
                    // 여는 중의 실패다. 자료는 멀쩡하므로 다시 열 수 있다.
                    sound = sound && face.Error() == injected && log.reads == failAt;
                    face = scene.Open(data);
                    REQUIRE(face);
                    sound = sound && scene.Step(*face.Value(), 4, scene.glyph) == scene.baseline[4];
                    continue;
                }

                usize failures = 0;
                for (usize step = 0; step < StepCount; ++step) {
                    const Outcome outcome = scene.Step(*face.Value(), step, scene.glyph);
                    if (outcome == Outcome{injected}) {
                        ++failures;
                        continue;
                    }

                    // 잃은 face는 다시 성공하지 않는다.
                    sound =
                        sound && outcome == scene.baseline[step] && (failures == 0 || !permanent);
                }

                // 읽기가 하나 실패했으니 호출도 하나는 실패했다.
                sound = sound && failures >= 1 && (permanent || failures == 1);
                sound = sound && face.Value()->Failure() ==
                                     (permanent ? ErrorCode::IoError : ErrorCode::None);
            }
        }

        CHECK(sound);
    }
}

// 하위 face 수를 세다가 읽지 못하면 소스의 오류다. 어느 읽기가 실패해도 형식 오류로 바뀌지 않는다.
TEST(TextLayoutBackend_CountingSubFacesReportsReadFailures) {
    for (const FontCase& font : FontCases) {
        Scene scene(font);
        REQUIRE(scene.MakeBaseline());
        FontSourceLog clean{.blockBytes = SmallBlock};
        auto data = scene.Stream(clean, SmallCache);
        REQUIRE(data && scene.backend->CountSubFaces(*data));
        REQUIRE(clean.reads > 0);
        bool sound = true;
        for (uint64 failAt = 1; failAt <= clean.reads; ++failAt) {
            FontSourceLog log{.blockBytes = SmallBlock, .failFrom = failAt};
            auto failing = scene.Stream(log, SmallCache);
            REQUIRE(failing);
            sound = sound && scene.backend->CountSubFaces(*failing).Error() == ErrorCode::IoError &&
                    scene.backend->CountSubFaces(*failing);
        }

        CHECK(sound);
    }
}

// 스트림 자료 하나를 face 둘이 번갈아 써도 서로의 결과와 오류가 섞이지 않는다.
TEST(TextLayoutBackend_FacesShareAFontStream) {
    Scene scene(FontCases[0]);
    REQUIRE(scene.MakeBaseline());
    FontSourceLog log{.blockBytes = SmallBlock};
    auto data = scene.Stream(log, 1);
    REQUIRE(data);
    auto first = scene.Open(data);
    auto second = scene.Open(data);
    REQUIRE(first && second);
    for (usize step = 0; step < StepCount; ++step) {
        CHECK((scene.Step(*first.Value(), step, scene.glyph) == scene.baseline[step]));
        CHECK((scene.Step(*second.Value(), step, scene.glyph) == scene.baseline[step]));
    }

    // 한 face가 잃어도 자료는 남아 다른 face가 계속 읽는다.
    log.failFrom = log.reads + 1;
    CHECK((scene.Step(*first.Value(), 4, scene.glyph) == Outcome{ErrorCode::IoError}));
    CHECK(first.Value()->Failure() == ErrorCode::IoError);
    CHECK((scene.Step(*second.Value(), 4, scene.glyph) == scene.baseline[4]));
    CHECK(second.Value()->Failure() == ErrorCode::None);
}

// 글꼴 라이브러리의 메모리 부족은 형식 오류로 바뀌지 않고, 메모리가 돌아오면 같은 face가 다시 된다.
TEST(TextLayoutBackend_FontMemoryShortageIsRetryable) {
    for (const FontCase& font : FontCases) {
        Scene scene(font);
        REQUIRE(scene.MakeBaseline());
        test::NFailAllocator failing(scene.allocator);
        auto backend = text::CreateTextBackend({.allocator = &failing});
        auto data = text::FontFaceData::TryCreate(scene.allocator, scene.bytes.View());
        REQUIRE(backend && data);
        const text::FontFaceDesc desc{.data = data.Value(), .subFaceIndex = font.subFace};
        failing.FailOnAttempt(0);
        REQUIRE(backend.Value()->OpenFace(desc));
        const uint64 attempts = failing.Attempts();
        bool sound = attempts > 0;
        for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
            failing.FailFromAttempt(attempt);
            auto opened = backend.Value()->OpenFace(desc);
            sound = sound && (opened || opened.Error() == ErrorCode::OutOfMemory);
        }

        CHECK(sound);
        failing.DisableFailure();
        auto face = backend.Value()->OpenFace(desc);
        REQUIRE(face);
        // 처음 쓰는 크기라 hinting 문맥과 글리프 버퍼를 새로 잡는다.
        failing.FailFromAttempt(1);
        const Outcome starved = scene.Rasterize(*face.Value(), scene.glyph, 0.0f);
        CHECK((starved == Outcome{ErrorCode::OutOfMemory}));
        CHECK(face.Value()->Failure() == ErrorCode::None);
        failing.DisableFailure();
        CHECK((scene.Rasterize(*face.Value(), scene.glyph, 0.0f) == scene.baseline[6]));
    }
}

// 할당 하나만 실패하는 모든 경우다. 라이브러리가 실패를 삼키고 성공이라고 해도 기능이 빠진 결과는
// 나오지 않고, 다음 호출은 온전하다.
TEST(TextLayoutBackend_FontsSurviveEveryAllocationFailure) {
    for (const FontCase& font : Span<const FontCase>(FontCases, PlainFontCaseCount)) {
        Scene scene(font);
        REQUIRE(scene.MakeBaseline());
        test::NFailAllocator failing(scene.allocator);
        auto backend = text::CreateTextBackend({.allocator = &failing});
        auto data = text::FontFaceData::TryCreate(scene.allocator, scene.bytes.View());
        REQUIRE(backend && data);
        const text::FontFaceDesc desc{.data = data.Value(), .subFaceIndex = font.subFace};
        failing.FailOnAttempt(0);
        REQUIRE(backend.Value()->OpenFace(desc));
        const uint64 openAttempts = failing.Attempts();
        bool sound = openAttempts > 0;
        for (uint64 attempt = 1; attempt <= openAttempts; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto opened = backend.Value()->OpenFace(desc);
            failing.DisableFailure();
            if (!opened) {
                sound = sound && opened.Error() == ErrorCode::OutOfMemory;
                continue;
            }

            for (usize step = 0; step < StepCount; ++step) {
                sound =
                    sound && scene.Step(*opened.Value(), step, scene.glyph) == scene.baseline[step];
            }
        }

        CHECK(sound);
        uint64 failures = 0;
        for (usize step = 0; step < StepCount; ++step) {
            uint64 attempts = 1;
            for (uint64 attempt = 0; attempt <= attempts; ++attempt) {
                auto face = backend.Value()->OpenFace(desc);
                REQUIRE(face);
                failing.FailOnAttempt(attempt);
                const Outcome outcome = scene.Step(*face.Value(), step, scene.glyph);
                // 0번은 실패 없이 할당의 수를 센다.
                attempts = attempt == 0 ? failing.Attempts() : attempts;
                failing.DisableFailure();
                const bool starved = outcome == Outcome{ErrorCode::OutOfMemory};
                failures += starved ? 1 : 0;
                sound = sound && (starved ? attempt != 0 : outcome == scene.baseline[step]);
                sound =
                    sound && scene.Step(*face.Value(), step, scene.glyph) == scene.baseline[step];
                sound = sound && face.Value()->Failure() == ErrorCode::None;
            }
        }

        CHECK(sound && failures > 0);
    }
}

// 닫은 스트림의 face는 모든 호출이 ShuttingDown이고 잃은 것으로 치지 않는다. 원본이 없는 자료는
// Unsupported다.
TEST(TextLayoutBackend_ClosedAndAbsentFontDataFail) {
    Scene scene(FontCases[0]);
    REQUIRE(scene.MakeBaseline());
    FontSourceLog log{.blockBytes = SmallBlock};
    auto data = scene.Stream(log, SmallCache);
    REQUIRE(data);
    auto face = scene.Open(data);
    REQUIRE(face && data->Close());
    for (usize step = 0; step < StepCount; ++step) {
        CHECK((scene.Step(*face.Value(), step, scene.glyph) == Outcome{ErrorCode::ShuttingDown}));
    }

    CHECK(face.Value()->Failure() == ErrorCode::None);
    CHECK(scene.Open(data).Error() == ErrorCode::ShuttingDown);
    CHECK(scene.backend->CountSubFaces(*data).Error() == ErrorCode::ShuttingDown);

    auto absent = text::FontFaceData::TryCreateAbsent(scene.allocator);
    REQUIRE(absent);
    CHECK(scene.Open(absent.Value()).Error() == ErrorCode::Unsupported);
    CHECK(scene.backend->CountSubFaces(*absent.Value()).Error() == ErrorCode::Unsupported);
}

// 잘린 글꼴은 자료 오류가 아니라 형식 오류다(메모리 face와 같다).
TEST(TextLayoutBackend_TruncatedStreamIsAnInvalidFont) {
    Scene scene(FontCases[0]);
    REQUIRE(scene.MakeBaseline());
    REQUIRE(scene.bytes.TryResize(200));
    FontSourceLog log{.blockBytes = SmallBlock};
    auto data = scene.Stream(log, SmallCache);
    REQUIRE(data);
    CHECK(scene.Open(data).Error() == ErrorCode::InvalidArgument);
    CHECK(data->ReadError() == ErrorCode::None);
}

// 기본 cache(64 KiB 블록 16개)로 글자를 찾는 읽기 횟수다. 글리프마다 읽는 hmtx는 cache에서 나오므로
// 새 글리프 하나에 블록 하나를 넘게 읽지 않고, cache에 다 들어가는 글꼴은 다시 읽지 않는다.
TEST(TextLayoutBackend_StreamCacheBoundsTheReads) {
    constexpr uint64 HashBlock = 64 * 1024;
    constexpr uint32 LatinFirst = 0x21;
    constexpr uint32 LatinCount = 94;
    constexpr uint32 HanFirst = 0x4E00;
    constexpr uint32 HanCount = 512;
    constexpr FontCase Han = {"Engine/Source/ThirdParty/TestFontDroidSansFallback/"
                              "aosp-android-4.4_r1/DroidSansFallback.ttf",
                              0, "A", false, HanFirst};
    const auto rasterAll = [](Scene& scene, text::BackendFace& face, uint32 first,
                              uint32 count) noexcept {
        for (uint32 offset = 0; offset < count; ++offset) {
            auto glyph = face.GlyphIndex(first + offset);
            if (!glyph || scene.Rasterize(face, glyph.Value(), 0.0f).error != ErrorCode::None) {
                return false;
            }
        }

        return true;
    };

    Scene roboto(FontCases[0]);
    REQUIRE(roboto.MakeBaseline());
    FontSourceLog latinLog{.blockBytes = HashBlock};
    auto latin = roboto.Stream(latinLog, text::FontFaceData::DefaultStreamCacheBlocks);
    REQUIRE(latin);
    auto latinFace = roboto.Open(latin);
    REQUIRE(latinFace);
    CHECK(rasterAll(roboto, *latinFace.Value(), LatinFirst, LatinCount));
    // 글꼴 전체가 cache에 들어가 블록마다 많아야 한 번이다.
    CHECK(latinLog.reads <= roboto.bytes.Size() / HashBlock + 1);
    const uint64 warm = latinLog.reads;
    CHECK(rasterAll(roboto, *latinFace.Value(), LatinFirst, LatinCount));
    CHECK(latinLog.reads == warm);

    Scene fallback(Han);
    REQUIRE(fallback.MakeBaseline());
    FontSourceLog hanLog{.blockBytes = HashBlock};
    auto han = fallback.Stream(hanLog, text::FontFaceData::DefaultStreamCacheBlocks);
    REQUIRE(han);
    auto hanFace = fallback.Open(han);
    REQUIRE(hanFace);
    const uint64 opened = hanLog.reads;
    CHECK(rasterAll(fallback, *hanFace.Value(), HanFirst, HanCount));
    // 이웃 글자는 같은 블록에 모여 있다. 글꼴 파일의 표로 센 값은 8이고, hinting이 더 읽을 몫을
    // 둔다.
    CHECK(hanLog.reads - opened <= 32);
}

} // namespace font_stream_tests_file
