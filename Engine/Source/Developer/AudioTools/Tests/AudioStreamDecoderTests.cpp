#include <Audio/AudioMixerTypes.h>
#include <Audio/AudioChunkSource.h>
#include <Audio/AudioDecoder.h>
#include <Audio/AudioPlatformData.h>
#include <Audio/AudioStreamDecoder.h>
#include <Audio/AudioStreamRing.h>
#include <Audio/AudioStreamService.h>
#include <Audio/OpusCodecHeader.h>
#include <AudioOpus/OpusAudioDecoder.h>
#include <AudioTools/AdpcmEncoder.h>
#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <AudioTools/OpusAudioEncoder.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU6a2 스트림 생산자·디코드 서비스 시험이다(Docs/Design/AudioSystem 3.40.2·3.40.4절): 순차 출력이
// 전체 디코드와 bit까지 같음(PCM16·ADPCM·Opus, 청크 여러 개), 시작 frame(PCM16·ADPCM 정확, Opus
// 결정적), loop(이음매 앞은 전체 디코드, 이음매 뒤는 loop 시작에서 새로 연 출력, Opus 전체 loop는
// 정확·중간 loop 이음매는 seek SNR 하한), 손상 청크·Pending 청크, 서비스 슬롯(Inline·Thread — Flush
// gate, 반납 전 재사용 거부, 슬롯 부족).
using namespace rocks;
namespace audio_stream_decoder_tests_file {

using namespace rocks::audio;

namespace {

constexpr uint32 Rate = OpusPlatformSampleRate;
constexpr double TwoPi = 6.283185307179586;
constexpr double ToneAmplitude = 0.3;
// 청크를 여러 개로 나누는 목표 byte다.
constexpr uint32 SmallChunkBytes = 4096;
// 취소 뒤 비우는 frame 수와 취소 시험 반복 수다.
constexpr uint32 CancelGapFrames = 256;
constexpr uint32 CancelRounds = 4;
// seek 근사의 SNR 하한(에너지 비 80 dB — 3.32.4절 측정 약 91 dB)이다.
constexpr double MinimumSeekSignalToNoise = 1.0e8;
constexpr double PerfectSignalToNoise = 1.0e30;

struct Encoded {
    explicit Encoded(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    AudioPlatformDataView view;
};

// 채널마다 다른 주파수의 순음을 codec으로 인코드해 플랫폼 데이터를 만든다.
void Encode(Allocator& allocator, AudioCodecId codec, uint32 channels, uint32 frames, Encoded& out,
            bool requireChunks = true) noexcept {
    Array<float> samples(allocator);
    REQUIRE(samples.TryResize(static_cast<usize>(channels) * frames));
    PlanarConstView view;
    view.channelCount = channels;
    view.frameCount = frames;
    for (uint32 channel = 0; channel < channels; ++channel) {
        float* data = samples.Data() + static_cast<usize>(channel) * frames;
        view.channels[channel] = data;
        for (uint32 frame = 0; frame < frames; ++frame) {
            data[frame] = static_cast<float>(
                ToneAmplitude * math::Sin(TwoPi * (330.0 + 110.0 * channel) * frame / Rate));
        }
    }

    Pcm16AudioEncoder pcm;
    AdpcmAudioEncoder adpcm;
    OpusAudioEncoder opus(allocator);
    AudioEncoder* encoder =
        codec == AudioCodecId::Pcm16
            ? static_cast<AudioEncoder*>(&pcm)
            : (codec == AudioCodecId::Adpcm ? static_cast<AudioEncoder*>(&adpcm)
                                            : static_cast<AudioEncoder*>(&opus));
    EncodedAudio encoded(allocator);
    REQUIRE(encoder->Encode(view, Rate, DefaultAudioChannelMask(channels), {}, encoded));
    AudioPlatformDataOptions options;
    options.targetChunkBytes = SmallChunkBytes;
    REQUIRE(WriteAudioPlatformData(encoded, options, out.bytes));
    auto parsed = AudioPlatformDataView::Parse(out.bytes.View());
    REQUIRE(parsed);
    out.view = parsed.Value();
    // 청크 경계(ContinueChunk) 경로를 지나게 청크가 여러 개여야 한다(짧은 clip은 예외).
    REQUIRE(!requireChunks || out.view.Header().chunkCount > 2);
}

AudioDecoderTable MakeTable() noexcept {
    AudioDecoderTable table;
    if (!RegisterBuiltInAudioDecoders(table) || !RegisterOpusAudioDecoder(table)) {
        platform::Fatal("Audio stream decoder test table failed");
    }

    return table;
}

UniquePtr<AudioStreamDecoder> MakeStream(Allocator& allocator, const AudioDecoderTable& table,
                                         const AudioPlatformDataView& view,
                                         AudioChunkSource& chunks, uint32 startFrame = 0,
                                         bool loop = false, uint32 loopBegin = 0,
                                         uint32 loopEnd = 0) noexcept {
    auto decoder = table.Create(view.Header().codec, allocator);
    if (!decoder) {
        platform::Fatal("Audio stream decoder test codec was not created");
    }

    AudioStreamDecoderDesc desc;
    desc.view = &view;
    desc.chunks = &chunks;
    desc.startFrame = startFrame;
    desc.loop = loop;
    desc.loopBegin = loopBegin;
    desc.loopEnd = loopEnd;
    auto stream = AudioStreamDecoder::TryCreate(allocator, Move(decoder.Value()), desc);
    if (!stream) {
        platform::Fatal("Audio stream decoder test stream was not created");
    }

    return Move(stream.Value());
}

// 링을 채우고 비우기를 반복해 frames frame(또는 끝 상태까지)을 planar로 모은다.
struct Collected {
    explicit Collected(Allocator& allocator) noexcept : samples(allocator) {
    }

    Array<float> samples;
    uint32 channels = 0;
    uint64 frames = 0;
    AudioStreamState state = AudioStreamState::Running;

    float At(uint32 channel, uint64 frame) const noexcept {
        return samples[static_cast<usize>(frame) * channels + channel];
    }
};

void Collect(Allocator& allocator, AudioStreamDecoder& stream, AudioStreamRing& ring, uint64 frames,
             Collected& out, AudioChunkSource* gate = nullptr) noexcept {
    (void)gate;
    out.channels = ring.ChannelCount();
    Array<float> scratch(allocator);
    REQUIRE(scratch.TryResize(static_cast<usize>(ring.CapacityFrames()) * out.channels));
    PlanarView view;
    view.channelCount = out.channels;
    view.frameCount = ring.CapacityFrames();
    for (uint32 channel = 0; channel < out.channels; ++channel) {
        view.channels[channel] = scratch.Data() + static_cast<usize>(channel) * view.frameCount;
    }

    uint32 idle = 0;
    while (out.frames < frames && idle < 4) {
        stream.Pump(ring);
        const uint32 readable = ring.ReadableFrames();
        const uint64 take64 = frames - out.frames < readable ? frames - out.frames : readable;
        const uint32 take = static_cast<uint32>(take64);
        if (take == 0) {
            ++idle;
            if (ring.State() != AudioStreamState::Running) {
                break;
            }

            continue;
        }

        idle = 0;
        ring.Peek(take, view);
        for (uint32 frame = 0; frame < take; ++frame) {
            for (uint32 channel = 0; channel < out.channels; ++channel) {
                CHECK(out.samples.TryPushBack(view.channels[channel][frame]));
            }
        }

        ring.Consume(take);
        out.frames += take;
    }

    out.state = ring.State();
}

UniquePtr<AudioStreamRing> MakeRing(Allocator& allocator, uint32 channels) noexcept {
    auto ring = AudioStreamRing::TryCreate(allocator, channels, StreamRingMinFrames);
    if (!ring) {
        platform::Fatal("Audio stream decoder test ring was not created");
    }

    return Move(ring.Value());
}

// 전체 디코드의 frame 하나다.
float Full(const DecodedAudioPcm& full, uint32 channel, uint64 frame) noexcept {
    return full.Channel(channel)[frame];
}

double SignalToNoise(const DecodedAudioPcm& reference, uint64 referenceStart,
                     const Collected& actual, uint64 actualStart, uint64 frames) noexcept {
    double signal = 0.0;
    double noise = 0.0;
    for (uint32 channel = 0; channel < actual.channels; ++channel) {
        for (uint64 frame = 0; frame < frames; ++frame) {
            const double expected = Full(reference, channel, referenceStart + frame);
            const double difference = actual.At(channel, actualStart + frame) - expected;
            signal += expected * expected;
            noise += difference * difference;
        }
    }

    return noise > 0.0 ? signal / noise : PerfectSignalToNoise;
}

// 청크 index부터 열어 둔 동안 Pending을 내는 공급자다(AU6b 경로 시험).
class GatedChunkSource final : public AudioChunkSource {
public:
    GatedChunkSource(Allocator& allocator, const AudioPlatformDataView& view) noexcept
        : resident_(view), asks(allocator), prefetches(allocator) {
    }

    AudioChunkAcquire TryAcquire(uint32 index, AudioChunkUrgency urgency) noexcept override {
        CHECK(asks.TryPushBack(Ask{index, urgency}));
        if (index >= gateFrom && closed) {
            ++pendingReplies;
            AudioChunkAcquire got;
            got.status = AudioChunkStatus::Pending;
            return got;
        }

        ++acquired;
        return resident_.TryAcquire(index, urgency);
    }

    void Release(uint32 index) noexcept override {
        ++released;
        resident_.Release(index);
    }

    void Prefetch(uint32 index) noexcept override {
        CHECK(prefetches.TryPushBack(index));
        resident_.Prefetch(index);
    }

    void CancelPrefetch(uint32 index) noexcept override {
        resident_.CancelPrefetch(index);
    }

    struct Ask {
        uint32 index = 0;
        AudioChunkUrgency urgency = AudioChunkUrgency::Playback;
    };

    ResidentAudioChunkSource resident_;
    // 얻기(index·급함)와 미리 읽기 index를 부른 순서대로 쌓는다.
    Array<Ask> asks;
    Array<uint32> prefetches;
    uint32 gateFrom = 0;
    bool closed = false;
    uint32 pendingReplies = 0;
    uint32 acquired = 0;
    uint32 released = 0;
};

} // namespace

// 순차 출력은 전체 디코드와 bit까지 같다(청크 여러 개, ContinueChunk 경로).
TEST(AudioStream_SequentialMatchesFullDecode) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    for (const AudioCodecId codec :
         {AudioCodecId::Pcm16, AudioCodecId::Adpcm, AudioCodecId::Opus}) {
        Encoded encoded(allocator);
        Encode(allocator, codec, 2, Rate, encoded);
        DecodedAudioPcm full(allocator);
        REQUIRE(DecodeAudioPlatformData(encoded.view, table, allocator, full));
        ResidentAudioChunkSource chunks(encoded.view);
        UniquePtr<AudioStreamDecoder> stream = MakeStream(allocator, table, encoded.view, chunks);
        UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 2);
        Collected out(allocator);
        Collect(allocator, *stream, *ring, full.FrameCount() + 1, out);
        CHECK(out.frames == full.FrameCount() && out.state == AudioStreamState::Ended);
        bool same = out.frames == full.FrameCount();
        for (uint64 frame = 0; same && frame < out.frames; ++frame) {
            for (uint32 channel = 0; channel < 2; ++channel) {
                same = same && out.At(channel, frame) == Full(full, channel, frame);
            }
        }

        CHECK(same);
        CHECK(stream->IsFinished());
    }
}

// 시작 frame s: PCM16·ADPCM은 전체 디코드의 [s, …)와 같고, Opus는 같은 s를 두 번 시작하면 같으며
// 전체 디코드와 seek SNR 하한 안이다.
TEST(AudioStream_StartFrame) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    constexpr uint32 Start = 17777;
    for (const AudioCodecId codec :
         {AudioCodecId::Pcm16, AudioCodecId::Adpcm, AudioCodecId::Opus}) {
        Encoded encoded(allocator);
        Encode(allocator, codec, 1, Rate, encoded);
        DecodedAudioPcm full(allocator);
        REQUIRE(DecodeAudioPlatformData(encoded.view, table, allocator, full));
        ResidentAudioChunkSource chunks(encoded.view);
        UniquePtr<AudioStreamDecoder> stream =
            MakeStream(allocator, table, encoded.view, chunks, Start);
        UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 1);
        Collected out(allocator);
        Collect(allocator, *stream, *ring, full.FrameCount(), out);
        CHECK(out.frames == full.FrameCount() - Start && out.state == AudioStreamState::Ended);
        if (codec == AudioCodecId::Opus) {
            UniquePtr<AudioStreamDecoder> again =
                MakeStream(allocator, table, encoded.view, chunks, Start);
            UniquePtr<AudioStreamRing> ringAgain = MakeRing(allocator, 1);
            Collected repeat(allocator);
            Collect(allocator, *again, *ringAgain, full.FrameCount(), repeat);
            bool same = repeat.frames == out.frames;
            for (uint64 frame = 0; same && frame < out.frames; ++frame) {
                same = repeat.At(0, frame) == out.At(0, frame);
            }

            CHECK(same);
            CHECK(SignalToNoise(full, Start, out, 0, out.frames) >= MinimumSeekSignalToNoise);
        } else {
            bool same = true;
            for (uint64 frame = 0; same && frame < out.frames; ++frame) {
                same = out.At(0, frame) == Full(full, 0, Start + frame);
            }

            CHECK(same);
        }
    }
}

// loop: 이음매 앞은 전체 디코드, 이음매 뒤는 loop 시작에서 새로 연(non-loop) 출력과 같다(여러 바퀴,
// 링 경계와 겹치게 길게 모은다). PCM16·ADPCM은 전체 디코드의 loop 구간 반복과 정확히 같다. Opus
// 전체 loop(시작 0)는 바퀴마다 전체 디코드와 같고, 중간 loop 이음매는 seek SNR 하한 안이다.
TEST(AudioStream_LoopSeams) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    constexpr uint32 LoopBegin = 9000;
    constexpr uint32 LoopEnd = 30000;
    constexpr uint32 Laps = 3;
    for (const AudioCodecId codec :
         {AudioCodecId::Pcm16, AudioCodecId::Adpcm, AudioCodecId::Opus}) {
        Encoded encoded(allocator);
        Encode(allocator, codec, 1, Rate, encoded);
        DecodedAudioPcm full(allocator);
        REQUIRE(DecodeAudioPlatformData(encoded.view, table, allocator, full));
        ResidentAudioChunkSource chunks(encoded.view);
        UniquePtr<AudioStreamDecoder> stream =
            MakeStream(allocator, table, encoded.view, chunks, 0, true, LoopBegin, LoopEnd);
        UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 1);
        const uint64 lap = LoopEnd - LoopBegin;
        const uint64 total = LoopEnd + lap * Laps;
        Collected out(allocator);
        Collect(allocator, *stream, *ring, total, out);
        REQUIRE(out.frames == total);
        // 이음매 앞(처음부터 순차)은 전체 디코드와 같다.
        bool head = true;
        for (uint64 frame = 0; head && frame < LoopEnd; ++frame) {
            head = out.At(0, frame) == Full(full, 0, frame);
        }

        CHECK(head);
        // 이음매 뒤 기준: loop 시작에서 새로 연 출력.
        UniquePtr<AudioStreamDecoder> seek =
            MakeStream(allocator, table, encoded.view, chunks, LoopBegin);
        UniquePtr<AudioStreamRing> seekRing = MakeRing(allocator, 1);
        Collected reference(allocator);
        Collect(allocator, *seek, *seekRing, lap, reference);
        REQUIRE(reference.frames == lap);
        bool laps = true;
        for (uint32 index = 0; laps && index < Laps; ++index) {
            const uint64 base = LoopEnd + lap * index;
            for (uint64 frame = 0; laps && frame < lap; ++frame) {
                laps = out.At(0, base + frame) == reference.At(0, frame);
            }
        }

        CHECK(laps);
        if (codec == AudioCodecId::Opus) {
            CHECK(SignalToNoise(full, LoopBegin, out, LoopEnd, lap) >= MinimumSeekSignalToNoise);
        } else {
            CHECK(SignalToNoise(full, LoopBegin, out, LoopEnd, lap) == PerfectSignalToNoise);
        }
    }

    // Opus 전체 loop(시작 0 — 시작 패킷이 스트림 머리라 정확)는 바퀴마다 전체 디코드와 같다.
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Opus, 2, Rate / 2, encoded);
    DecodedAudioPcm full(allocator);
    REQUIRE(DecodeAudioPlatformData(encoded.view, table, allocator, full));
    ResidentAudioChunkSource chunks(encoded.view);
    UniquePtr<AudioStreamDecoder> stream =
        MakeStream(allocator, table, encoded.view, chunks, 0, true);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 2);
    Collected out(allocator);
    Collect(allocator, *stream, *ring, full.FrameCount() * 3, out);
    REQUIRE(out.frames == full.FrameCount() * 3);
    bool exact = true;
    for (uint64 frame = 0; exact && frame < out.frames; ++frame) {
        for (uint32 channel = 0; channel < 2; ++channel) {
            exact =
                exact && out.At(channel, frame) == Full(full, channel, frame % full.FrameCount());
        }
    }

    CHECK(exact);
}

// 손상 청크(Opus TOC — 검증을 거치지 않은 공급)는 Failed이고 그 뒤로 쓰지 않는다. 잘못된 desc는
// TryCreate가 거부한다.
TEST(AudioStream_FailuresAndRejects) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Opus, 1, Rate, encoded);
    // 둘째 청크 첫 패킷 TOC를 10 ms(config 30)로 바꾼다 — 패킷 frame 수가 960이 아니다.
    const AudioChunkEntry second = encoded.view.Chunk(1);
    const usize metaBytes = encoded.bytes.Size() - encoded.view.Header().payloadBytes;
    constexpr uint8 TocCeltFullband10Ms = 30;
    constexpr uint32 TocConfigShift = 3;
    const usize tocAt =
        metaBytes + static_cast<usize>(second.payloadOffset) + OpusLengthPrefixBytes;
    encoded.bytes[tocAt] =
        static_cast<uint8>((TocCeltFullband10Ms << TocConfigShift) | (encoded.bytes[tocAt] & 7u));
    auto parsed = AudioPlatformDataView::Parse(encoded.bytes.View());
    REQUIRE(parsed);
    ResidentAudioChunkSource chunks(parsed.Value());
    UniquePtr<AudioStreamDecoder> stream = MakeStream(allocator, table, parsed.Value(), chunks);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 1);
    Collected out(allocator);
    Collect(allocator, *stream, *ring, parsed.Value().Header().frames, out);
    CHECK(out.state == AudioStreamState::Failed && stream->IsFinished());
    CHECK(out.frames < parsed.Value().Header().frames);
    const uint32 writtenBefore = ring->ReadableFrames();
    stream->Pump(*ring);
    CHECK(ring->ReadableFrames() == writtenBefore);

    // desc 거부: 시작 frame 범위 밖, loop 구간, loop인데 시작 ≥ loop 끝, null.
    const auto reject = [&](AudioStreamDecoderDesc desc) noexcept {
        auto decoder = table.Create(AudioCodecId::Opus, allocator);
        if (!decoder) {
            platform::Fatal("Audio stream decoder test codec was not created");
        }

        return AudioStreamDecoder::TryCreate(allocator, Move(decoder.Value()), desc).Error();
    };

    AudioStreamDecoderDesc desc;
    desc.view = &encoded.view;
    desc.chunks = &chunks;
    desc.startFrame = static_cast<uint32>(encoded.view.Header().frames);
    CHECK(reject(desc) == ErrorCode::InvalidArgument);
    desc.startFrame = 0;
    desc.loopBegin = 10;
    desc.loopEnd = 10;
    CHECK(reject(desc) == ErrorCode::InvalidArgument);
    desc.loopEnd = 100;
    desc.loop = true;
    desc.startFrame = 100;
    CHECK(reject(desc) == ErrorCode::InvalidArgument);
    desc.view = nullptr;
    CHECK(reject(desc) == ErrorCode::InvalidArgument);
}

// Pending 청크: 생산자는 그 Pump에서 멈추고, 열리면 이어 쓴다 — 결과는 전체 디코드와 같다. 받은
// 청크는 모두 놓는다.
TEST(AudioStream_PendingChunkResumes) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Adpcm, 1, Rate, encoded);
    DecodedAudioPcm full(allocator);
    REQUIRE(DecodeAudioPlatformData(encoded.view, table, allocator, full));
    GatedChunkSource chunks(allocator, encoded.view);
    chunks.gateFrom = 2;
    chunks.closed = true;
    UniquePtr<AudioStreamDecoder> stream = MakeStream(allocator, table, encoded.view, chunks);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 1);
    Collected out(allocator);
    Collect(allocator, *stream, *ring, full.FrameCount(), out);
    CHECK(out.state == AudioStreamState::Running && chunks.pendingReplies > 0);
    const uint64 stalled = out.frames;
    CHECK(stalled > 0 && stalled < full.FrameCount());
    chunks.closed = false;
    Collected rest(allocator);
    Collect(allocator, *stream, *ring, full.FrameCount() - stalled, rest);
    CHECK(rest.state == AudioStreamState::Ended && stalled + rest.frames == full.FrameCount());
    bool same = true;
    for (uint64 frame = 0; same && frame < stalled; ++frame) {
        same = out.At(0, frame) == Full(full, 0, frame);
    }

    for (uint64 frame = 0; same && frame < rest.frames; ++frame) {
        same = rest.At(0, frame) == Full(full, 0, stalled + frame);
    }

    CHECK(same);
    CHECK(chunks.acquired == chunks.released);
}

// 얻기 급함(3.46.9절): 링을 아직 소비하지 않은 시작 전 얻기는 Playback이다. 소비가 시작된 뒤 링이
// 시작 수위 밑으로 비었는데 청크가 아직 없으면(Pending) Starving으로 다시 청한다. 열린 뒤 이어지는
// 얻기도 결과는 전체 디코드와 같다.
TEST(AudioStream_AcquireUrgency) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Adpcm, 1, Rate, encoded);
    REQUIRE(encoded.view.Header().chunkCount > 3);
    GatedChunkSource chunks(allocator, encoded.view);
    constexpr uint32 GateChunk = 2;
    chunks.gateFrom = GateChunk;
    chunks.closed = true;
    UniquePtr<AudioStreamDecoder> stream = MakeStream(allocator, table, encoded.view, chunks);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 1);
    stream->Pump(*ring);
    REQUIRE(!chunks.asks.IsEmpty());
    CHECK(!ring->HasConsumed());
    // 소비 전 얻기는 모두 Playback이다(시작 수위 대기 포함).
    bool beforeStart = true;
    for (const GatedChunkSource::Ask& ask : chunks.asks) {
        beforeStart = beforeStart && ask.urgency == AudioChunkUrgency::Playback;
    }

    CHECK(beforeStart);
    Collected out(allocator);
    Collect(allocator, *stream, *ring, encoded.view.Header().frames, out);
    CHECK(out.state == AudioStreamState::Running && chunks.pendingReplies > 0);
    CHECK(ring->HasConsumed() && ring->ReadableFrames() == 0);
    REQUIRE(!chunks.asks.IsEmpty());
    const GatedChunkSource::Ask last = chunks.asks[chunks.asks.Size() - 1];
    CHECK(last.index == GateChunk && last.urgency == AudioChunkUrgency::Starving);
    chunks.closed = false;
    Collected rest(allocator);
    Collect(allocator, *stream, *ring, encoded.view.Header().frames - out.frames, rest);
    CHECK(rest.state == AudioStreamState::Ended);
    CHECK(out.frames + rest.frames == encoded.view.Header().frames);
    CHECK(chunks.acquired == chunks.released);
}

// loop 미리 읽기(3.46.9절): loop 끝을 담은 청크를 연 뒤에는 그 다음 청크가 아니라 loop 시작 청크를
// 미리 읽는다 — loop 끝 뒤 청크는 미리 읽지 않는다. 전체 loop는 마지막 청크 뒤에 청크 0으로 감는다.
TEST(AudioStream_LoopPrefetchWraps) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    constexpr uint32 LoopBegin = 9000;
    constexpr uint32 LoopEnd = 30000;
    constexpr uint32 Laps = 3;
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Adpcm, 1, Rate, encoded);
    const uint32 delay = encoded.view.Header().encoderDelay;
    const auto chunkOf = [&](uint64 codecFrame) noexcept {
        uint32 index = 0;
        while (index < encoded.view.Header().chunkCount) {
            const AudioChunkEntry chunk = encoded.view.Chunk(index);
            if (codecFrame >= chunk.firstFrame &&
                codecFrame - chunk.firstFrame < chunk.frameCount) {
                break;
            }

            ++index;
        }

        return index;
    };
    const uint32 beginChunk = chunkOf(static_cast<uint64>(LoopBegin) + delay);
    const uint32 endChunk = chunkOf(static_cast<uint64>(LoopEnd) - 1 + delay);
    REQUIRE(beginChunk > 0 && beginChunk < endChunk);
    REQUIRE(endChunk + 1 < encoded.view.Header().chunkCount);
    {
        GatedChunkSource chunks(allocator, encoded.view);
        UniquePtr<AudioStreamDecoder> stream =
            MakeStream(allocator, table, encoded.view, chunks, 0, true, LoopBegin, LoopEnd);
        UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 1);
        const uint64 lap = LoopEnd - LoopBegin;
        Collected out(allocator);
        Collect(allocator, *stream, *ring, LoopEnd + lap * Laps, out);
        REQUIRE(out.frames == LoopEnd + lap * Laps);
        uint32 wraps = 0;
        bool inside = true;
        for (usize index = 0; index < chunks.prefetches.Size(); ++index) {
            inside = inside && chunks.prefetches[index] <= endChunk;
            if (index > 0 && chunks.prefetches[index] == beginChunk &&
                chunks.prefetches[index - 1] == endChunk) {
                ++wraps;
            }
        }

        CHECK(inside);
        CHECK(wraps >= Laps);
    }

    // 전체 loop: 마지막 청크를 연 뒤 청크 0을 미리 읽는다(처음 연 청크 0은 미리 읽지 않는다).
    GatedChunkSource chunks(allocator, encoded.view);
    UniquePtr<AudioStreamDecoder> stream =
        MakeStream(allocator, table, encoded.view, chunks, 0, true);
    UniquePtr<AudioStreamRing> ring = MakeRing(allocator, 1);
    Collected out(allocator);
    Collect(allocator, *stream, *ring, encoded.view.Header().frames * 2, out);
    REQUIRE(out.frames == encoded.view.Header().frames * 2);
    const uint32 lastChunk = encoded.view.Header().chunkCount - 1;
    bool wrapped = false;
    for (usize index = 1; index < chunks.prefetches.Size(); ++index) {
        wrapped =
            wrapped || (chunks.prefetches[index] == 0 && chunks.prefetches[index - 1] == lastChunk);
    }

    CHECK(wrapped);
}

// 서비스(Inline): 슬롯 잡기 → 시작 → PumpAll로 링이 찬다, 취소 뒤 반납 전 ReleaseSlot은 Busy,
// 취소한 작업은 빈 자리를 다시 채우지 않는다, 반납 뒤에는 회수되고 다시 잡은 슬롯의 링은 비어 있다.
// 슬롯이 다 차면 CapacityExceeded다.
TEST(AudioStream_ServiceInline) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Opus, 2, Rate * 2, encoded);
    AudioStreamServiceConfig config;
    config.maxStreams = 2;
    config.wideStreams = 0;
    config.mode = AudioStreamServiceMode::Inline;
    auto made = AudioStreamService::TryCreate(allocator, config);
    REQUIRE(made);
    AudioStreamService& service = *made.Value();
    ResidentAudioChunkSource chunks(encoded.view);
    auto slot = service.AcquireSlot(2);
    REQUIRE(slot);
    UniquePtr<AudioStreamDecoder> stream = MakeStream(allocator, table, encoded.view, chunks);
    REQUIRE(service.StartJob(slot.Value(), stream.Get()));
    CHECK(service.StartJob(slot.Value(), stream.Get()).Error() == ErrorCode::InvalidArgument);
    CHECK(!service.IsReturned(slot.Value()));
    service.PumpAll();
    AudioStreamRing& ring = service.Ring(slot.Value());
    CHECK(ring.ReadableFrames() == ring.CapacityFrames());
    service.CancelJob(slot.Value());
    CHECK(service.ReleaseSlot(slot.Value()).Error() == ErrorCode::Busy);
    // 취소한 작업은 더 쓰지 않는다(빈 자리가 생겨도 다음 Pump가 채우지 않는다).
    ring.Consume(CancelGapFrames);
    service.PumpAll();
    CHECK(service.IsReturned(slot.Value()));
    CHECK(ring.ReadableFrames() == ring.CapacityFrames() - CancelGapFrames);
    REQUIRE(service.ReleaseSlot(slot.Value()));
    CHECK(service.AcquiredSlots() == 0);
    auto again = service.AcquireSlot(1);
    REQUIRE(again);
    CHECK(service.Ring(again.Value()).ReadableFrames() == 0 &&
          service.Ring(again.Value()).ChannelCount() == 1);
    REQUIRE(service.AcquireSlot(2));
    CHECK(service.AcquireSlot(2).Error() == ErrorCode::CapacityExceeded);
    // 넓은 풀이 0이면 2채널 초과는 좁은 풀이 남아도 받지 않는다(3.50.7절).
    CHECK(service.AcquireSlot(6).Error() == ErrorCode::CapacityExceeded);
    CHECK(service.AcquireSlot(audio::MaxStreamChannels + 1).Error() == ErrorCode::InvalidArgument);
    // 작업 없이 잡은 슬롯은 바로 돌려줄 수 있다.
    CHECK(service.IsReturned(again.Value()));
    REQUIRE(service.ReleaseSlot(again.Value()));
}

// 서비스 두 풀(3.50.7절): 2채널 이하는 좁은 풀(2채널 링), 그 위는 넓은 풀(8채널 링)에서만 잡고
// 서로 빌려 쓰지 않는다. 합계 상한을 넘는 설정은 InvalidArgument다. 6채널 Opus 스트림이 넓은
// 슬롯에서 채워진다.
TEST(AudioStream_ServiceWidePool) {
    SystemAllocator allocator;
    AudioStreamServiceConfig config;
    config.maxStreams = 1;
    config.wideStreams = 1;
    config.mode = AudioStreamServiceMode::Inline;
    auto made = AudioStreamService::TryCreate(allocator, config);
    REQUIRE(made);
    AudioStreamService& service = *made.Value();
    auto narrow = service.AcquireSlot(2);
    REQUIRE(narrow);
    CHECK(!service.IsWideSlot(narrow.Value()));
    CHECK(service.AcquireSlot(1).Error() == ErrorCode::CapacityExceeded);
    auto wide = service.AcquireSlot(6);
    REQUIRE(wide);
    CHECK(service.IsWideSlot(wide.Value()));
    CHECK(service.Ring(wide.Value()).ChannelCount() == 6);
    CHECK(service.AcquireSlot(8).Error() == ErrorCode::CapacityExceeded);
    CHECK(service.AcquiredSlots() == 2 && service.AcquiredWideSlots() == 1);

    // 좁은 슬롯을 놓아도 넓은 풀은 비지 않는다.
    REQUIRE(service.ReleaseSlot(narrow.Value()));
    CHECK(service.AcquireSlot(4).Error() == ErrorCode::CapacityExceeded);

    // 넓은 슬롯에서 6채널 Opus를 채운다.
    const AudioDecoderTable table = MakeTable();
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Opus, 6, Rate, encoded);
    ResidentAudioChunkSource chunks(encoded.view);
    UniquePtr<AudioStreamDecoder> stream = MakeStream(allocator, table, encoded.view, chunks);
    REQUIRE(stream);
    REQUIRE(service.StartJob(wide.Value(), stream.Get()));
    service.PumpAll();
    CHECK(service.Ring(wide.Value()).ReadableFrames() > 0);
    service.CancelJob(wide.Value());
    service.PumpAll();
    REQUIRE(service.IsReturned(wide.Value()));
    REQUIRE(service.ReleaseSlot(wide.Value()));
    CHECK(service.AcquiredSlots() == 0);

    // 8채널 ADPCM(채널 블록 교차)도 넓은 슬롯에서 채우고, Quad는 같은 링을 4채널로 쓴다.
    Encoded adpcm(allocator);
    Encode(allocator, AudioCodecId::Adpcm, 8, Rate, adpcm);
    ResidentAudioChunkSource adpcmChunks(adpcm.view);
    auto eight = service.AcquireSlot(8);
    REQUIRE(eight);
    UniquePtr<AudioStreamDecoder> eightStream =
        MakeStream(allocator, table, adpcm.view, adpcmChunks);
    REQUIRE(eightStream);
    REQUIRE(service.StartJob(eight.Value(), eightStream.Get()));
    service.PumpAll();
    CHECK(service.Ring(eight.Value()).ChannelCount() == 8);
    CHECK(service.Ring(eight.Value()).ReadableFrames() > 0);
    service.CancelJob(eight.Value());
    service.PumpAll();
    REQUIRE(service.IsReturned(eight.Value()));
    REQUIRE(service.ReleaseSlot(eight.Value()));
    auto quad = service.AcquireSlot(4);
    REQUIRE(quad);
    CHECK(service.IsWideSlot(quad.Value()) && service.Ring(quad.Value()).ChannelCount() == 4);
    REQUIRE(service.ReleaseSlot(quad.Value()));

    AudioStreamServiceConfig overflow;
    overflow.maxStreams = audio::MaxStreamSlots;
    overflow.wideStreams = 1;
    CHECK(AudioStreamService::TryCreate(allocator, overflow).Error() == ErrorCode::InvalidArgument);
}

// 서비스: 끝까지 써서 반납된 작업의 Cancel은 큐에 넣지 않는다 — 슬롯 하나(큐 용량 4)에서 "끝난
// 작업 Cancel → 새 Start → 새 Cancel"을 비우지 않고 거듭해도 넘치지 않는다(3.40.2절 큐 상한). 열린
// 청크는 반납 전에 디코드 쪽이 놓는다.
TEST(AudioStream_ServiceCancelAfterReturn) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    Encoded shortClip(allocator);
    Encode(allocator, AudioCodecId::Pcm16, 1, StreamRingMinFrames / 2, shortClip, false);
    Encoded longClip(allocator);
    Encode(allocator, AudioCodecId::Opus, 1, Rate * 2, longClip);
    AudioStreamServiceConfig config;
    config.maxStreams = 1;
    config.mode = AudioStreamServiceMode::Inline;
    auto made = AudioStreamService::TryCreate(allocator, config);
    REQUIRE(made);
    AudioStreamService& service = *made.Value();
    GatedChunkSource shortChunks(allocator, shortClip.view);
    GatedChunkSource longChunks(allocator, longClip.view);
    for (uint32 round = 0; round < CancelRounds; ++round) {
        auto slot = service.AcquireSlot(1);
        REQUIRE(slot);
        UniquePtr<AudioStreamDecoder> done =
            MakeStream(allocator, table, shortClip.view, shortChunks);
        REQUIRE(service.StartJob(slot.Value(), done.Get()));
        service.PumpAll();
        REQUIRE(done->IsFinished() && service.IsReturned(slot.Value()));
        // 반납된 작업 — 큐에 넣지 않는다.
        service.CancelJob(slot.Value());
        REQUIRE(service.ReleaseSlot(slot.Value()));
        auto again = service.AcquireSlot(1);
        REQUIRE(again);
        UniquePtr<AudioStreamDecoder> running =
            MakeStream(allocator, table, longClip.view, longChunks);
        REQUIRE(service.StartJob(again.Value(), running.Get()));
        service.PumpAll();
        CHECK(longChunks.acquired == longChunks.released + 1);
        service.CancelJob(again.Value());
        service.PumpAll();
        REQUIRE(service.IsReturned(again.Value()));
        // 취소로 반납할 때 열린 청크를 디코드 쪽이 놓았다(디코더 파괴 전).
        CHECK(longChunks.acquired == longChunks.released);
        REQUIRE(service.ReleaseSlot(again.Value()));
    }

    CHECK(shortChunks.acquired == shortChunks.released);
}

// 서비스(Thread): Flush gate로만 순서를 만든다 — Flush 뒤 링이 차 있고, 소비 뒤 refill 신호와
// Flush로 다시 찬다, 취소·Flush 뒤 반납된다, 끝까지 쓴 작업은 스스로 반납된다. Shutdown은 join한다.
TEST(AudioStream_ServiceThread) {
    SystemAllocator allocator;
    const AudioDecoderTable table = MakeTable();
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Opus, 1, Rate * 2, encoded);
    AudioStreamServiceConfig config;
    config.maxStreams = 2;
    auto made = AudioStreamService::TryCreate(allocator, config);
    REQUIRE(made);
    AudioStreamService& service = *made.Value();
    CHECK(service.Flush().Error() == ErrorCode::NotReady);
    REQUIRE(service.Start());
    ResidentAudioChunkSource chunks(encoded.view);
    auto slot = service.AcquireSlot(1);
    REQUIRE(slot);
    UniquePtr<AudioStreamDecoder> stream = MakeStream(allocator, table, encoded.view, chunks);
    REQUIRE(service.StartJob(slot.Value(), stream.Get()));
    REQUIRE(service.Flush());
    AudioStreamRing& ring = service.Ring(slot.Value());
    CHECK(ring.ReadableFrames() == ring.CapacityFrames());
    ring.Consume(ring.CapacityFrames() / 2 + 1);
    service.WakeSignal().Signal();
    REQUIRE(service.Flush());
    CHECK(ring.ReadableFrames() == ring.CapacityFrames());
    service.CancelJob(slot.Value());
    REQUIRE(service.Flush());
    CHECK(service.IsReturned(slot.Value()));
    REQUIRE(service.ReleaseSlot(slot.Value()));

    // 짧은 작업은 끝까지 쓰고 스스로 반납된다(링이 한 번에 다 담는 길이).
    Encoded shortClip(allocator);
    Encode(allocator, AudioCodecId::Pcm16, 1, StreamRingMinFrames / 2, shortClip, false);
    ResidentAudioChunkSource shortChunks(shortClip.view);
    auto shortSlot = service.AcquireSlot(1);
    REQUIRE(shortSlot);
    UniquePtr<AudioStreamDecoder> shortStream =
        MakeStream(allocator, table, shortClip.view, shortChunks);
    REQUIRE(service.StartJob(shortSlot.Value(), shortStream.Get()));
    REQUIRE(service.Flush());
    CHECK(service.Ring(shortSlot.Value()).State() == AudioStreamState::Ended);
    CHECK(service.IsReturned(shortSlot.Value()));
    service.CancelJob(shortSlot.Value());
    REQUIRE(service.ReleaseSlot(shortSlot.Value()));
    service.Shutdown();
    CHECK(service.Flush().Error() == ErrorCode::NotReady);
}

namespace {

// 청크 범위의 기준 답이다: frame마다 청크를 찾아 재생 순서로 중복 없이 모은다(loop는 감는다).
uint32 ReferenceChunks(const AudioPlatformDataView& view, const AudioStreamChunkRange& range,
                       uint32 (&out)[32]) noexcept {
    const AudioPlatformDataHeader& header = view.Header();
    const bool whole = range.loopBegin == 0 && range.loopEnd == 0;
    const uint64 loopBegin = whole ? 0 : range.loopBegin;
    const uint64 end = range.loop ? (whole ? header.frames : range.loopEnd) : header.frames;
    uint32 count = 0;
    uint64 cursor = range.startFrame;
    for (uint32 step = 0; step < range.frames; ++step) {
        if (cursor >= end) {
            if (!range.loop) {
                break;
            }

            cursor = loopBegin;
        }

        const uint64 codec = cursor + header.encoderDelay;
        uint32 index = 0;
        while (index < header.chunkCount) {
            const AudioChunkEntry chunk = view.Chunk(index);
            if (codec >= chunk.firstFrame && codec - chunk.firstFrame < chunk.frameCount) {
                break;
            }

            ++index;
        }

        bool seen = false;
        for (uint32 at = 0; at < count; ++at) {
            seen = seen || out[at] == index;
        }

        if (!seen) {
            out[count++] = index;
        }

        ++cursor;
    }

    return count;
}

// 청크 index의 첫 유효 frame이다.
uint32 FirstFrameOf(const AudioPlatformDataView& view, uint32 index) noexcept {
    return static_cast<uint32>(view.Chunk(index).firstFrame - view.Header().encoderDelay);
}

} // namespace

// 청크 범위 도움(3.46.11절): 청크 안·경계 걸침·loop 감기·non-loop 끝이 frame마다 찾은 기준 답과
// 같다. includeNext는 마지막 청크 다음(loop면 loop 시작 청크, non-loop 끝이면 없음)을 더한다. out
// 부족은 CapacityExceeded, 범위 밖은 InvalidArgument다.
TEST(AudioStream_CollectChunks) {
    SystemAllocator allocator;
    Encoded encoded(allocator);
    Encode(allocator, AudioCodecId::Pcm16, 1, Rate, encoded);
    const AudioPlatformDataView& view = encoded.view;
    const uint32 chunks = view.Header().chunkCount;
    REQUIRE(chunks > 3);
    const uint32 frames = static_cast<uint32>(view.Header().frames);
    const uint32 second = FirstFrameOf(view, 1);
    const uint32 third = FirstFrameOf(view, 2);
    const auto check = [&](const AudioStreamChunkRange& range) noexcept {
        uint32 actual[32] = {};
        uint32 expected[32] = {};
        auto collected = CollectStreamChunks(view, range, Span<uint32>(actual, 32));
        REQUIRE(collected);
        const uint32 count = ReferenceChunks(view, range, expected);
        CHECK(collected.Value() == count);
        bool same = collected.Value() == count;
        for (uint32 at = 0; same && at < count; ++at) {
            same = actual[at] == expected[at];
        }

        CHECK(same);
    };

    AudioStreamChunkRange range;
    // 청크 0 안.
    range.frames = 10;
    check(range);
    // 경계 걸침(청크 1 끝 전 → 청크 2·3).
    range.startFrame = third - 5;
    range.frames = FirstFrameOf(view, 3) - range.startFrame + 5;
    check(range);
    // non-loop 끝: 길이가 남은 frame보다 커도 끝에서 멈춘다.
    range.startFrame = frames - 10;
    range.frames = 100000;
    check(range);
    // loop 감기(구간 [second, third + 100), 끝 근처에서 시작).
    range.loop = true;
    range.loopBegin = second;
    range.loopEnd = third + 100;
    range.startFrame = third + 50;
    range.frames = 200;
    check(range);
    // loop를 여러 바퀴 넘는 길이는 한 바퀴로 잘라도 같은 답이다.
    range.frames = 10 * (range.loopEnd - range.loopBegin);
    check(range);

    // includeNext: 청크 0 안 → 청크 0, 1.
    uint32 out[8] = {};
    AudioStreamChunkRange next;
    next.frames = 10;
    next.includeNext = true;
    auto collected = CollectStreamChunks(view, next, Span<uint32>(out, 8));
    REQUIRE(collected);
    CHECK(collected.Value() == 2 && out[0] == 0 && out[1] == 1);
    // non-loop 끝 청크면 더할 것이 없다.
    next.startFrame = frames - 10;
    collected = CollectStreamChunks(view, next, Span<uint32>(out, 8));
    REQUIRE(collected);
    CHECK(collected.Value() == 1 && out[0] == chunks - 1);
    // loop 끝 청크면 loop 시작 청크를 더한다.
    next.loop = true;
    next.loopBegin = second;
    next.loopEnd = frames;
    collected = CollectStreamChunks(view, next, Span<uint32>(out, 8));
    REQUIRE(collected);
    CHECK(collected.Value() == 2 && out[0] == chunks - 1 && out[1] == 1);

    // 거부.
    AudioStreamChunkRange bad;
    bad.frames = frames;
    CHECK(CollectStreamChunks(view, bad, Span<uint32>(out, 1)).Error() ==
          ErrorCode::CapacityExceeded);
    bad.startFrame = frames;
    CHECK(CollectStreamChunks(view, bad, Span<uint32>(out, 8)).Error() ==
          ErrorCode::InvalidArgument);
    bad.startFrame = 0;
    bad.loop = true;
    bad.loopBegin = 10;
    bad.loopEnd = 10;
    CHECK(CollectStreamChunks(view, bad, Span<uint32>(out, 8)).Error() ==
          ErrorCode::InvalidArgument);
    bad.loopEnd = 100;
    bad.startFrame = 100;
    CHECK(CollectStreamChunks(view, bad, Span<uint32>(out, 8)).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace audio_stream_decoder_tests_file
