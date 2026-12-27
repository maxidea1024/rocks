#include "AudioEngineTestSupport.h"

#include <Base/Compiler.h>
#include <Base/Endian.h>
#include <Config/ConsoleSettings.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioTraceTypes.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <TraceAnalysis/TraceStreamDecoder.h>
#include <TraceCapture/Tests/TraceCaptureTestSupport.h>
#include <TraceCapture/TraceCounter.h>
#include <TraceCapture/TraceSession.h>

// AU8a 엔진 진단 시험이다(Docs/Design/AudioSystem 3.49절): 버스 meter 묶음(꺼짐 기본, Master
// 먼저, 상수 소리의 peak·RMS), 출력 캡처 WAV(머리·표본·인자·Busy·종료 때 버림), Describe* 줄,
// 콘솔 명령(sink 출력·인자 오류), trace(요청·결과 기록, 카운터).
using namespace rocks;
namespace audio_diagnostics_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float SourceValue = 0.2f;
constexpr float DirectLevel = 0.1f;
constexpr float LevelTolerance = 1.0e-4f;
constexpr uint32 StartFrames = 6;
constexpr uint32 SoundFrames = 4096;
// 2의 거듭제곱 분수라 frame 수가 정확하다(0.0625 × 48000 = 3000).
constexpr float CaptureSeconds = 0.0625f;
constexpr uint64 MaxWavBytes = 1u << 20;
constexpr usize WavHeaderBytes = 58;
constexpr const char* CapturePath = "AudioDiagnosticsCapture.wav";
constexpr const char* AbandonedPath = "AudioDiagnosticsAbandoned.wav";
constexpr const char* CommandPath = "AudioDiagnosticsCommand.wav";
constexpr const char* StoppedPath = "AudioDiagnosticsStopped.wav";
constexpr const char* MissingFolderPath = "AudioDiagnosticsMissingFolder/Capture.wav";
constexpr float LongCaptureSeconds = 1.0f;
constexpr uint32 PartialFrames = 3;
// trace 기록 배치(AudioTrace.cpp와 같다 — 3.49.2절)다.
constexpr usize TraceSlotOffset = 0;
constexpr usize TraceGenerationOffset = 4;
constexpr usize TraceKindOffset = 8;
constexpr usize TraceReasonOffset = 9;
constexpr usize TraceMixFrameOffset = 10;
constexpr usize TraceRevisionOffset = 12;
constexpr usize TraceAssetHighOffset = 20;
constexpr usize TraceAssetLowOffset = 28;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= LevelTolerance;
}

bool Contains(StringView text, StringView needle) noexcept {
    const bool found = text.Find(needle, StringComparison::CaseSensitive) != IndexNone;
    if (!found) {
        printf("text lacks '%.*s':\n%.*s", static_cast<int>(needle.ByteCount()), needle.Data(),
               static_cast<int>(text.ByteCount()), text.Data());
    }

    return found;
}

SoundSourceRef ConstantSound(AudioEngine& fixture, bool looping) noexcept {
    return MakeSound(fixture.allocator,
                     MakeConstantPcm(fixture.allocator, SourceValue, SoundFrames), looping);
}

bool FileExistsAt(const char* path, Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    bool existed = false;
    return ReadWholeFile(platform::PhysicalFileSystem(), StringView(path), MaxWavBytes, bytes,
                         existed) &&
           existed;
}

void DeleteIfPresent(const char* path, Allocator& allocator) noexcept {
    if (FileExistsAt(path, allocator)) {
        (void)platform::PhysicalFileSystem().Delete(path, StringView(path).ByteCount());
    }
}

bool RunUntilCaptureWritten(AudioEngine& fixture) noexcept {
    for (uint32 frame = 0; frame < MaxTestFrames; ++frame) {
        if (!fixture.audio->IsOutputCaptureActive()) {
            return true;
        }

        if (!fixture.Frame()) {
            return false;
        }
    }

    return false;
}

// 쓴 WAV가 IEEE float 32(fmt 18 byte·cbSize 0·fact), 출력 채널·fs이고 표본이 모두 level 근처인지
// 본다. data의 표본 수를 돌려준다(형식이 틀리면 0).
usize CheckWav(const char* path, Allocator& allocator, uint32 channels, uint32 rate,
               float level) noexcept {
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (!ReadWholeFile(platform::PhysicalFileSystem(), StringView(path), MaxWavBytes, bytes,
                       existed) ||
        !existed || bytes.Size() < WavHeaderBytes) {
        CHECK(false);
        return 0;
    }

    const uint8* header = bytes.Data();
    const auto tag = [&](usize at, const char* text) noexcept {
        for (usize index = 0; index < 4; ++index) {
            if (header[at + index] != static_cast<uint8>(text[index])) {
                return false;
            }
        }

        return true;
    };
    const uint32 dataBytes = LoadLittleEndian<uint32>(header + 54);
    const usize samples = dataBytes / sizeof(float);
    CHECK(bytes.Size() == WavHeaderBytes + dataBytes);
    CHECK(tag(0, "RIFF") && tag(8, "WAVE") && tag(12, "fmt ") && tag(38, "fact") &&
          tag(50, "data"));
    CHECK(LoadLittleEndian<uint32>(header + 4) == 50 + dataBytes);
    CHECK(LoadLittleEndian<uint32>(header + 16) == 18);
    CHECK(LoadLittleEndian<uint16>(header + 20) == 3);
    CHECK(LoadLittleEndian<uint16>(header + 22) == channels);
    CHECK(LoadLittleEndian<uint32>(header + 24) == rate);
    CHECK(LoadLittleEndian<uint32>(header + 28) == rate * channels * sizeof(float));
    CHECK(LoadLittleEndian<uint16>(header + 32) == channels * sizeof(float));
    CHECK(LoadLittleEndian<uint16>(header + 34) == 32);
    CHECK(LoadLittleEndian<uint16>(header + 36) == 0);
    CHECK(LoadLittleEndian<uint32>(header + 42) == 4);
    CHECK(LoadLittleEndian<uint32>(header + 46) == samples / channels);
    CHECK(samples % channels == 0);
    bool near = true;
    for (usize index = 0; index < samples && WavHeaderBytes + dataBytes <= bytes.Size(); ++index) {
        const uint32 bits =
            LoadLittleEndian<uint32>(header + WavHeaderBytes + index * sizeof(float));
        near = near && Near(platform::BitCast<float>(bits), level);
    }

    CHECK(near);
    return samples;
}

// 콘솔 출력을 모으는 sink다(큐에 든 명령이 쥔다).
struct Transcript final : config::ConsoleSink {
    explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

SharedPtr<Transcript> MakeTranscript(Allocator& allocator) noexcept {
    auto made = SharedPtr<Transcript>::TryMake(allocator, allocator);
    if (!made) {
        platform::Fatal("Audio diagnostics transcript allocation failed");
    }

    return Move(made.Value());
}

StringView TextOf(Span<const uint8> bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

uint16 RecordType(const TraceStreamDecoder& decoder, const char* name) noexcept {
    const DecodedSchema* schema = decoder.FindSchema(StringView(name));
    return schema != nullptr ? schema->typeId : TraceFormat::InvalidTypeId;
}

void CollectAll(const TraceStreamDecoder& decoder, Array<DecodedRecord>& out) noexcept {
    for (const DecodedStream& stream : decoder.Streams()) {
        if (stream.id != TraceFormat::SchemaStreamId) {
            CHECK(decoder.DecodeRecords(stream.id, out));
        }
    }
}

} // namespace

// meter는 기본 꺼짐(빈 목록)이고, 켜면 묶음마다 Master(키 0)를 먼저 싣는다. 상수 2D 소리는 양쪽
// 0.1이라 peak·RMS가 0.1이다(마지막 읽기 이후 누적이므로 정상 상태 묶음에서).
TEST(EngineAudio_DiagnosticsBusMeters) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->Play2D(ConstantSound(fixture, true)));
    REQUIRE(fixture.Frames(StartFrames));
    CHECK(fixture.audio->BusMeters().Size() == 0);

    fixture.audio->SetBusMetering(true);
    REQUIRE(fixture.Frames(StartFrames));
    const Span<const AudioBusMeterSample> meters = fixture.audio->BusMeters();
    REQUIRE(meters.Size() >= 1);
    CHECK(meters[0].key == 0);
    CHECK(Near(meters[0].peak, DirectLevel));
    CHECK(Near(meters[0].rms, DirectLevel));

    StringBuilder<> text(fixture.allocator);
    REQUIRE(fixture.audio->DescribeBuses(text));
    CHECK(Contains(text.View(), "bus 0 Master peak="));

    // 끄면 다음 묶음부터 빈 목록이다.
    fixture.audio->SetBusMetering(false);
    REQUIRE(fixture.Frames(2));
    CHECK(fixture.audio->BusMeters().Size() == 0);
}

// 캡처: 최종 출력 seconds초가 float WAV(출력 채널·fs)로 써지고 표본은 출력 수준이다. 진행 중 두
// 번째는 Busy, 범위 밖·빈 경로는 InvalidArgument다.
TEST(EngineAudio_DiagnosticsCaptureWritesWav) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    DeleteIfPresent(CapturePath, fixture.allocator);
    REQUIRE(fixture.audio->Play2D(ConstantSound(fixture, true)));
    REQUIRE(fixture.Frames(StartFrames));

    AudioEngineSubsystem& audio = *fixture.audio;
    CHECK(audio.StartOutputCapture(0.0f, CapturePath).Error() == ErrorCode::InvalidArgument);
    CHECK(audio.StartOutputCapture(-1.0f, CapturePath).Error() == ErrorCode::InvalidArgument);
    CHECK(
        audio.StartOutputCapture(platform::PlatformMath::QuietNaN<float>(), CapturePath).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(audio.StartOutputCapture(AudioEngineSubsystem::MaxCaptureSeconds * 2.0f, CapturePath)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(audio.StartOutputCapture(CaptureSeconds, StringView()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!audio.IsOutputCaptureActive());
    CHECK(audio.LastOutputCaptureResult().Error() == ErrorCode::NotReady);

    REQUIRE(audio.StartOutputCapture(CaptureSeconds, CapturePath));
    CHECK(audio.IsOutputCaptureActive());
    CHECK(audio.LastOutputCaptureResult().Error() == ErrorCode::NotReady);
    CHECK(audio.StartOutputCapture(CaptureSeconds, CapturePath).Error() == ErrorCode::Busy);
    REQUIRE(RunUntilCaptureWritten(fixture));

    const uint32 channels = audio.Device()->Mixer().OutputChannelCount();
    const uint32 rate = audio.Device()->Mixer().Config().sampleRate;
    const usize frames = static_cast<usize>(static_cast<double>(CaptureSeconds) * rate);
    CHECK(CheckWav(CapturePath, fixture.allocator, channels, rate, DirectLevel) ==
          frames * channels);
    DeleteIfPresent(CapturePath, fixture.allocator);

    // 다 쓴 뒤에는 새 캡처를 받는다.
    REQUIRE(audio.StartOutputCapture(CaptureSeconds, CapturePath));
    REQUIRE(RunUntilCaptureWritten(fixture));
    CHECK(FileExistsAt(CapturePath, fixture.allocator));
    CHECK(audio.LastOutputCaptureResult().IsOk());
    DeleteIfPresent(CapturePath, fixture.allocator);

    // 없는 폴더에는 쓰지 못한다: 캡처는 끝나고 결과가 실패다.
    REQUIRE(audio.StartOutputCapture(CaptureSeconds, MissingFolderPath));
    REQUIRE(RunUntilCaptureWritten(fixture));
    CHECK(!audio.LastOutputCaptureResult());
    CHECK(!FileExistsAt(MissingFolderPath, fixture.allocator));
}

// 중단: 그때까지 쓴 만큼(0보다 많고 요청보다 적은 frame 단위)만 파일로 쓴다. 다시 불러도 같고,
// 캡처가 없으면 NotFound다.
TEST(EngineAudio_DiagnosticsCaptureStopWritesPartial) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    DeleteIfPresent(StoppedPath, fixture.allocator);
    AudioEngineSubsystem& audio = *fixture.audio;
    CHECK(audio.StopOutputCapture().Error() == ErrorCode::NotFound);
    REQUIRE(audio.Play2D(ConstantSound(fixture, true)));
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(audio.StartOutputCapture(LongCaptureSeconds, StoppedPath));
    REQUIRE(fixture.Frames(PartialFrames));
    REQUIRE(audio.StopOutputCapture());
    REQUIRE(audio.StopOutputCapture());
    CHECK(audio.StartOutputCapture(CaptureSeconds, StoppedPath).Error() == ErrorCode::Busy);
    REQUIRE(RunUntilCaptureWritten(fixture));

    const uint32 channels = audio.Device()->Mixer().OutputChannelCount();
    const uint32 rate = audio.Device()->Mixer().Config().sampleRate;
    const usize samples = CheckWav(StoppedPath, fixture.allocator, channels, rate, DirectLevel);
    CHECK(samples > 0);
    CHECK(samples < static_cast<usize>(LongCaptureSeconds * rate) * channels);
    CHECK(audio.StopOutputCapture().Error() == ErrorCode::NotFound);
    DeleteIfPresent(StoppedPath, fixture.allocator);
}

// 장치가 멈추면 진행 중 캡처는 버린다(파일을 쓰지 않는다 — RT가 쓰던 버퍼는 장치가 멈춘 뒤 놓는다).
TEST(EngineAudio_DiagnosticsCaptureAbandonedOnShutdown) {
    SystemAllocator allocator;
    DeleteIfPresent(AbandonedPath, allocator);
    {
        AudioEngine fixture(DeterministicOptions(true));
        REQUIRE(fixture.initialized);
        REQUIRE(fixture.audio->Play2D(ConstantSound(fixture, true)));
        REQUIRE(fixture.Frames(2));
        REQUIRE(fixture.audio->StartOutputCapture(1.0f, AbandonedPath));
        REQUIRE(fixture.Frames(2));
        CHECK(fixture.audio->IsOutputCaptureActive());
    }

    CHECK(!FileExistsAt(AbandonedPath, allocator));
}

// Describe*: 재생 표(handle·상태·마지막 결과), 통계 줄, 빈 칸은 NotFound다.
TEST(EngineAudio_DiagnosticsDescribe) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    auto played = fixture.audio->Play2D(ConstantSound(fixture, true));
    REQUIRE(played);
    const PlaybackHandle handle = played.Value();
    StringBuilder<> pending(fixture.allocator);
    REQUIRE(fixture.audio->DescribePlayback(handle.slot, pending));
    CHECK(Contains(pending.View(), "last event none"));
    REQUIRE(fixture.Frames(StartFrames));

    StringBuilder<> table(fixture.allocator);
    REQUIRE(fixture.audio->DescribePlaybacks(table));
    StringBuilder<> row(fixture.allocator);
    REQUIRE(row.TryAppendFormat("playback {}:{} Playing", handle.slot, handle.generation));
    CHECK(Contains(table.View(), row.View()));
    CHECK(Contains(table.View(), "1 live playbacks"));

    StringBuilder<> one(fixture.allocator);
    REQUIRE(fixture.audio->DescribePlayback(handle.slot, one));
    CHECK(Contains(one.View(), "status=Playing"));
    CHECK(Contains(one.View(), "last event kind=0 reason=0 mixFrame="));

    StringBuilder<> missing(fixture.allocator);
    CHECK(fixture.audio->DescribePlayback(handle.slot + 1, missing).Error() == ErrorCode::NotFound);

    StringBuilder<> stats(fixture.allocator);
    REQUIRE(fixture.audio->DescribeStats(stats));
    CHECK(Contains(stats.View(), "audio voices active=1 "));
    CHECK(Contains(stats.View(), "audio mixer clipped=0 "));
    CHECK(Contains(stats.View(), "audio output underrunCallbacks="));
    // 렌더 시간 줄(3.50.10절): 수동 렌더라 깨움 지연 표본은 없다.
    CHECK(Contains(stats.View(), "audio render blocks="));
    CHECK(Contains(stats.View(), "% maxUs="));
    CHECK(Contains(stats.View(), " wakes=0 wakeP99.9<=0% wakeMaxUs=0"));
}

// 콘솔 명령: 서브시스템에 묶여 다음 Sync(엔진 프레임)에 돌고 sink에 줄을 쓴다. 인자 오류는
// 거부(Rejected)거나 실행 때 실패 줄이다. audio.capture는 Cheat다(출시 빌드에는 없다).
TEST(EngineAudio_DiagnosticsConsoleCommands) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterEngineAudioSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    AudioEngine fixture(DeterministicOptions(true), &context);
    REQUIRE(fixture.initialized);
    auto played = fixture.audio->Play2D(ConstantSound(fixture, true));
    REQUIRE(played);
    REQUIRE(fixture.Frames(StartFrames));

    const SharedPtr<Transcript> transcript = MakeTranscript(fixture.allocator);
    const auto run = [&](StringView line) noexcept {
        return context.ExecuteConsoleLine(line, transcript);
    };

    auto stats = run("audio.stats");
    REQUIRE(stats);
    CHECK(stats.Value() == config::ConsoleLineResult::CommandQueued);
    REQUIRE(run("audio.playbacks"));
    StringBuilder<> slotLine(fixture.allocator);
    REQUIRE(slotLine.TryAppendFormat("audio.playback {}", played.Value().slot));
    REQUIRE(run(slotLine.View()));
    REQUIRE(run("audio.playback -1"));
    REQUIRE(run("audio.playback 4000"));
    REQUIRE(run("audio.stopcapture"));
    REQUIRE(run("audio.buses"));
    REQUIRE(fixture.Frame());
    const StringView text = transcript->text.View();
    CHECK(Contains(text, "audio voices active=1 "));
    CHECK(Contains(text, "1 live playbacks"));
    CHECK(Contains(text, "status=Playing"));
    CHECK(Contains(text, "audio.playback: command failed (InvalidArgument)"));
    CHECK(Contains(text, "audio.playback: command failed (NotFound)"));
    CHECK(Contains(text, "audio.stopcapture: command failed (NotFound)"));
    // 첫 audio.buses는 meter를 켤 뿐이다(값은 다음 묶음부터).
    CHECK(Contains(text, "0 buses"));

    auto rejected = run("audio.playback first");
    REQUIRE(rejected);
    CHECK(rejected.Value() == config::ConsoleLineResult::Rejected);

    REQUIRE(fixture.Frames(2));
    REQUIRE(run("audio.buses"));
    REQUIRE(fixture.Frame());
    CHECK(Contains(transcript->text.View(), "bus 0 Master peak="));

    if constexpr (!IsReleaseBuild) {
        DeleteIfPresent(CommandPath, fixture.allocator);
        REQUIRE(run("audio.capture 0.0625 AudioDiagnosticsCommand.wav"));
        REQUIRE(fixture.Frame());
        CHECK(Contains(transcript->text.View(), "Capturing 0.0625 s of audio output to"));
        REQUIRE(RunUntilCaptureWritten(fixture));
        CHECK(FileExistsAt(CommandPath, fixture.allocator));
        DeleteIfPresent(CommandPath, fixture.allocator);
    }
}

// trace: 요청(handle·원본 에셋·revision)과 결과(Started·Ended — kind·reason·mixFrame) 기록이
// 나오고, 카운터 audio.voices.active가 통계를 따라간다(재생 중 1, 끝나면 0).
TEST(EngineAudio_DiagnosticsTrace) {
    SystemAllocator allocator;
    tracetest::MemoryOutput output(allocator);
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    // 카운터를 0으로 맞춘 뒤(재생 없음) 채널을 켠다 — 바뀔 때만 기록하는 카운터라 첫 값이 남는다.
    REQUIRE(fixture.Frames(1));

    TraceSession session;
    TraceSessionSettings traceSettings;
    traceSettings.allocator = &allocator;
    traceSettings.writerMode = TraceWriterMode::Manual;
    REQUIRE(session.Start(traceSettings));
    REQUIRE(RegisterAudioTraceTypes(session));
    // 두 번째 등록은 실패하고 첫 등록을 건드리지 않는다(아래 기록과 해제가 그대로 된다).
    CHECK(!RegisterAudioTraceTypes(session));
    REQUIRE(session.AttachCallbackOutput(&tracetest::MemoryOutput::Write, &output));
    REQUIRE(session.SetChannelEnabled(StringView("audio"), true));
    REQUIRE(session.SetChannelEnabled(TraceCounterChannel, true));

    const SoundSourceRef sound = ConstantSound(fixture, false);
    auto played = fixture.audio->Play2D(sound);
    REQUIRE(played);
    const PlaybackHandle handle = played.Value();
    REQUIRE(fixture.Frames(StartFrames));
    const AudioControlStats playing = fixture.audio->ControlStats();
    CHECK(playing.activeVoices == 1);
    REQUIRE(fixture.RunUntilIdle());
    REQUIRE(fixture.Frames(2));
    CHECK(UnregisterAudioTraceTypes(session));
    session.Stop();

    TraceStreamDecoder decoder(allocator);
    REQUIRE(decoder.Decode(output.bytes.View()));
    Array<DecodedRecord> records(allocator);
    CollectAll(decoder, records);

    // 요청 기록 하나(handle과 원본)다.
    const uint16 requestType = RecordType(decoder, "Audio.PlaybackRequested");
    const uint16 playbackType = RecordType(decoder, "Audio.Playback");
    REQUIRE(requestType != TraceFormat::InvalidTypeId);
    REQUIRE(playbackType != TraceFormat::InvalidTypeId);
    usize requests = 0;
    usize started = 0;
    usize ended = 0;
    uint64 startFrame = 0;
    uint64 endFrame = 0;
    for (const DecodedRecord& record : records) {
        if (record.typeId == requestType) {
            ++requests;
            CHECK(ReadFixed<uint32>(record, TraceSlotOffset) == handle.slot);
            CHECK(ReadFixed<uint32>(record, TraceGenerationOffset) == handle.generation);
            CHECK(ReadFixed<uint64>(record, TraceRevisionOffset) == sound.Get()->revision);
            CHECK(ReadFixed<uint64>(record, TraceAssetHighOffset) == sound.Get()->asset.value.high);
            CHECK(ReadFixed<uint64>(record, TraceAssetLowOffset) == sound.Get()->asset.value.low);
        } else if (record.typeId == playbackType) {
            CHECK(ReadFixed<uint32>(record, TraceSlotOffset) == handle.slot);
            CHECK(ReadFixed<uint32>(record, TraceGenerationOffset) == handle.generation);
            const uint8 kind = ReadFixedByte(record, TraceKindOffset);
            const uint8 reason = ReadFixedByte(record, TraceReasonOffset);
            if (kind == static_cast<uint8>(PlaybackEventKind::Started)) {
                ++started;
                startFrame = ReadFixed<uint64>(record, TraceMixFrameOffset);
                CHECK(reason == static_cast<uint8>(PlaybackEndReason::None));
            } else {
                ++ended;
                endFrame = ReadFixed<uint64>(record, TraceMixFrameOffset);
                CHECK(reason == static_cast<uint8>(PlaybackEndReason::NaturalEnd));
            }
        }
    }

    CHECK(requests == 1);
    CHECK(started == 1);
    CHECK(ended == 1);
    CHECK(endFrame == startFrame + SoundFrames);

    // 카운터 정의 id를 찾아 값 순서를 본다.
    const uint16 definitionType = RecordType(decoder, TraceStandardFormat::CounterDefinitionType);
    const uint16 integerType = RecordType(decoder, TraceStandardFormat::CounterIntegerType);
    uint32 activeId = 0;
    for (const DecodedRecord& record : records) {
        if (record.typeId == definitionType &&
            TextOf(record.variable[0]) == StringView("audio.voices.active")) {
            activeId = ReadFixed<uint32>(record, TraceStandardFormat::CounterDefinitionIdOffset);
        }
    }

    REQUIRE(activeId != 0);
    bool sawOne = false;
    int64 last = -1;
    for (const DecodedRecord& record : records) {
        if (record.typeId == integerType &&
            ReadFixed<uint32>(record, TraceStandardFormat::CounterValueIdOffset) == activeId) {
            last = ReadFixed<int64>(record, TraceStandardFormat::CounterValueOffset);
            sawOne = sawOne || last == 1;
        }
    }

    CHECK(sawOne);
    CHECK(last == 0);
}

// 세션이 없으면(채널 꺼짐) 기록 함수는 아무 일도 하지 않는다.
TEST(EngineAudio_DiagnosticsTraceWithoutSession) {
    AudioEngine fixture(DeterministicOptions(true));
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->Play2D(ConstantSound(fixture, false)));
    REQUIRE(fixture.Frames(StartFrames));
    REQUIRE(fixture.RunUntilIdle());
}

} // namespace audio_diagnostics_tests_file
