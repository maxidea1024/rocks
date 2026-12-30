#include "AudioEngineTestSupport.h"

#include <Base/Endian.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <TestSupport/Test.h>

// AU10f7f SoundGraph Wave Writer 엔진 시험이다(Docs/Design/AudioSystem 3.57.44절): 재생 그래프의
// Wave Writer가 호스트 옵션 폴더에 `<prefix>_<n>.wav`(n = 폴더의 최대 번호 + 1, 그 뒤 하나씩)를
// 열고, 꺼짐에 닫으며(헤더 frame 수 = 쓴 frame), 다시 켜면 새 번호, 재생이 끝나면 남은 표본을
// 쓰고 닫는다. prefix의 경로 구분자·예약 문자는 '_'다.
using namespace rocks;
namespace audio_graph_wave_writer_engine_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr StringView CaptureDirectory = "AudioGraphWaveWriterTests";
constexpr StringView Prefix = "Take";
constexpr uint32 WriteFrames = 8;
constexpr uint32 SettleFrames = 4;
constexpr usize MaxWaveBytes = 1 << 22;
// 일반(mono) WAV 머리 칸의 fact frame 위치와 머리 byte 수다.
constexpr usize FactFramesAt = 46;
constexpr usize HeaderBytes = 58;
constexpr usize PathInlineBytes = 256;

AudioEngineHostOptions CaptureOptions() noexcept {
    AudioEngineHostOptions options = DeterministicOptions(true);
    options.graphCaptureDirectory = CaptureDirectory;
    return options;
}

void ClearDirectory() noexcept {
    (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), CaptureDirectory.Data(),
                                        CaptureDirectory.ByteCount());
}

// 입력 Enabled(Bool, 기본 true) → Wave Writer(1ch, prefix), 오실레이터 → 출력·In 0이다.
SoundSourceRef WriterSound(Allocator& allocator, StringView prefix) noexcept {
    SoundGraphBuilder builder(allocator);
    auto oscillator = builder.AddNode("Sound.Oscillator", {});
    SoundNodeSettings settings;
    settings.ints[0] = 1;
    auto writer = builder.AddNode("Sound.WaveWriter", settings);
    auto enabled = builder.AddInput("Enabled", SoundPinType::Bool, SoundValue::Bool(true));
    auto text = builder.AddString(prefix);
    SoundValue value = SoundValue::Of(SoundPinType::String);
    value.intValue = text ? static_cast<int32>(text.Value()) : 0;
    const bool ok = oscillator && writer && enabled && text &&
                    builder.SetDefault(writer.Value(), 0, value).IsOk() &&
                    builder.ConnectInput(enabled.Value(), writer.Value(), 1).IsOk() &&
                    builder.Connect(oscillator.Value(), 0, writer.Value(), 2).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, oscillator.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    playable.looping = true;
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

// `<폴더>/<name>` 파일의 fact frame 수다(없거나 머리 칸이 짧으면 0, 파일 크기도 맞아야 한다).
uint32 WaveFrames(Allocator& allocator, StringView name) noexcept {
    StringBuilder<PathInlineBytes> path(allocator);
    if (!path.TryAppendFormat("{}/{}", CaptureDirectory, name)) {
        return 0;
    }

    Array<uint8> bytes(allocator);
    bool existed = false;
    if (!ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxWaveBytes, bytes, existed) ||
        !existed || bytes.Size() < HeaderBytes) {
        return 0;
    }

    const uint32 frames = LoadLittleEndian<uint32>(bytes.Data() + FactFramesAt);
    return bytes.Size() == HeaderBytes + static_cast<usize>(frames) * sizeof(float) ? frames : 0;
}

bool Touch(StringView name) noexcept {
    SystemAllocator allocator;
    StringBuilder<PathInlineBytes> path(allocator);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    if (!platform::MakeDirectoryTree(files, CaptureDirectory.Data(),
                                     CaptureDirectory.ByteCount()) ||
        !path.TryAppendFormat("{}/{}", CaptureDirectory, name)) {
        return false;
    }

    platform::File file;
    return static_cast<bool>(file.Open(path.CString(), platform::FileOpenMode::CreateAlways)) &&
           static_cast<bool>(file.Close());
}

} // namespace

// 폴더에 Take_7.wav가 있으면 첫 파일은 Take_8, 꺼짐에 닫히고(frame = 쓴 frame), 다시 켜면 Take_9,
// 재생이 끝나면 Take_9도 닫힌다.
TEST(EngineAudio_SoundGraphWaveWriter) {
    ClearDirectory();
    REQUIRE(Touch("take_7.wav"));
    {
        AudioEngine fixture(CaptureOptions());
        REQUIRE(fixture.initialized);
        const SoundSourceRef sound = WriterSound(fixture.allocator, Prefix);
        REQUIRE(sound.IsValid());
        auto handle = fixture.audio->Play2D(sound);
        REQUIRE(handle);
        REQUIRE(fixture.Frames(WriteFrames));
        CHECK(fixture.audio->ControlStats().graphWaveFiles == 1);

        REQUIRE(fixture.audio->SetBoolParameter(handle.Value(), "Enabled", false));
        REQUIRE(fixture.Frames(SettleFrames));
        AudioControlStats stats = fixture.audio->ControlStats();
        CHECK(stats.graphWaveFiles == 0);
        CHECK(stats.graphWaveFailures == 0);
        CHECK(stats.graphWaveDropped == 0);
        const uint32 first = WaveFrames(fixture.allocator, "Take_8.wav");
        CHECK(first > 0);
        CHECK(first == stats.graphWaveFrames);

        REQUIRE(fixture.audio->SetBoolParameter(handle.Value(), "Enabled", true));
        REQUIRE(fixture.Frames(WriteFrames));
        CHECK(fixture.audio->ControlStats().graphWaveFiles == 1);
        REQUIRE(fixture.audio->Stop(handle.Value(), 0));
        REQUIRE(fixture.RunUntilIdle());
        REQUIRE(fixture.Frames(SettleFrames));
        stats = fixture.audio->ControlStats();
        CHECK(stats.graphWaveFiles == 0);
        const uint32 second = WaveFrames(fixture.allocator, "Take_9.wav");
        CHECK(second > 0);
        CHECK(first + second == stats.graphWaveFrames);
    }

    ClearDirectory();
}

// prefix의 경로 구분자·예약 문자는 '_'로 바꾼다(폴더 밖에 쓰지 않는다).
TEST(EngineAudio_SoundGraphWaveWriterPrefix) {
    ClearDirectory();
    {
        AudioEngine fixture(CaptureOptions());
        REQUIRE(fixture.initialized);
        const SoundSourceRef sound = WriterSound(fixture.allocator, "../a/b:c");
        REQUIRE(sound.IsValid());
        auto handle = fixture.audio->Play2D(sound);
        REQUIRE(handle);
        REQUIRE(fixture.Frames(WriteFrames));
        REQUIRE(fixture.audio->Stop(handle.Value(), 0));
        REQUIRE(fixture.RunUntilIdle());
        REQUIRE(fixture.Frames(SettleFrames));
        CHECK(WaveFrames(fixture.allocator, ".._a_b_c_1.wav") > 0);
        CHECK(fixture.audio->ControlStats().graphWaveFailures == 0);
    }

    ClearDirectory();
}

} // namespace audio_graph_wave_writer_engine_tests_file
