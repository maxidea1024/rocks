#include "AudioTestSupport.h"

#include <Audio/AudioEffect.h>
#include <Audio/PlateReverb.h>
#include <Audio/PlateReverbSettings.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// AU7g1b 리버브 시험이다(Docs/Design/AudioSystem 3.47.7절): UE 설정 변환, 블록 분할 불변,
// early·late 합, pre-delay, 꼬리, bypass·wet 0, 출력 채널 배치, wet ramp, 값 검사. 시간 대기 없음.
using namespace rocks;
namespace audio_reverb_tests_file {

using namespace rocks::audio;
using namespace rocks::audio::audiotest;

namespace {

constexpr uint32 Rate = 48000;
constexpr uint32 Chunk = 1024;
constexpr float MappingTolerance = 1.0e-5f;

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= MappingTolerance;
}

AudioEffectParams ReverbParams() noexcept {
    return MakeAudioEffectParams(AudioEffectKind::Reverb);
}

UniquePtr<AudioEffect> MakeReverb(const AudioEffectParams& params, uint32 channels,
                                  Allocator& allocator) noexcept {
    auto created = CreateAudioEffect(params, Rate, channels, MaxBlockFrames, allocator);
    if (!created) {
        platform::Fatal("Audio reverb test effect was rejected");
    }

    return Move(created.Value());
}

// 입력 frames를 chunk 단위로(sizes 순환) 넣고 출력 채널 0·1(없으면 0만)을 모은다.
void Run(AudioEffect& effect, const PlanarConstView& input, uint32 outChannels, Array<float>& left,
         Array<float>& right, Allocator& allocator, Span<const uint32> sizes = {}) noexcept {
    PlanarBuffer output = MakeBuffer(outChannels, MaxBlockFrames, allocator);
    uint32 offset = 0;
    uint32 next = 0;
    while (offset < input.frameCount) {
        uint32 size = sizes.Size() == 0 ? Chunk : sizes[next++ % sizes.Size()];
        size = size < input.frameCount - offset ? size : input.frameCount - offset;
        const PlanarView out = output.View(size);
        effect.Process(input.Slice(offset, size), nullptr, out);
        for (uint32 frame = 0; frame < size; ++frame) {
            CHECK(left.TryPushBack(out.channels[0][frame]));
            CHECK(right.TryPushBack(outChannels > 1 ? out.channels[1][frame] : 0.0f));
        }

        offset += size;
    }
}

bool Same(const Array<float>& a, const Array<float>& b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

double Energy(const Array<float>& samples, usize begin, usize end) noexcept {
    double sum = 0.0;
    for (usize index = begin; index < end && index < samples.Size(); ++index) {
        sum += static_cast<double>(samples[index]) * samples[index];
    }

    return sum;
}

} // namespace

// UE 변환(3.47.5절): 기본값과 경계 값의 plate 설정이 식으로 계산한 값과 같다.
TEST(Audio_Reverb_SettingsMapping) {
    const AudioEffectParams params = ReverbParams();
    const PlateReverbSettings settings = MakePlateReverbSettings(params.reverb);
    CHECK(settings.enableEarly && settings.enableLate);
    CHECK(Near(settings.early.gain, 0.05f / 3.16f));
    CHECK(Near(settings.early.preDelayMs, 7.0f));
    CHECK(Near(settings.early.bandwidth, 0.11f));
    CHECK(settings.early.decay == 0.5f && settings.early.absorption == 0.7f);
    CHECK(Near(settings.late.lateDelayMs, 100.0f));
    CHECK(Near(settings.late.lateGainDb, 0.0f));
    CHECK(Near(settings.late.bandwidth, 0.1f + 0.994f * 0.5f));
    CHECK(Near(settings.late.diffusion, 0.8f));
    CHECK(Near(settings.late.dampening, (0.83f - 0.05f) / 1.9f * 0.999f));
    CHECK(Near(settings.late.density, 0.06f + (0.85f / 0.95f) * 0.94f));
    CHECK(Near(settings.late.decay, 0.99f + (0.45f - 0.99f) * (1.49f / 2.0f)));
    // 감쇠 곡선 끝·사이, gain 0의 dB 하한, bypass 표지.
    CHECK(Near(ReverbDecayForTime(20.0f), 0.0001f));
    CHECK(Near(ReverbDecayForTime(7.5f), 0.15f + (0.1f - 0.15f) * 0.5f));
    CHECK(Near(ReverbDecayForTime(0.1f), 0.99f + (0.45f - 0.99f) * 0.05f));
    AudioEffectParams quiet = ReverbParams();
    quiet.reverb.gain = 0.0f;
    quiet.reverb.bypassEarlyReflections = true;
    const PlateReverbSettings muted = MakePlateReverbSettings(quiet.reverb);
    CHECK(math::Abs(muted.late.lateGainDb - (-160.0f)) < 1.0e-3f);
    CHECK(!muted.enableEarly && muted.enableLate);
}

// 블록 분할 불변·early·late 합(3.47.5절): 한 번에 낸 출력 = 고르지 않게 나눠 낸 출력, 둘 다 켠 출력
// = early만 + late만.
TEST(Audio_Reverb_BlockSplitAndSum) {
    SystemAllocator allocator;
    RandomStream random(31);
    PlanarBuffer input = MakeBuffer(2, MaxBlockFrames, allocator);
    FillRandom(input.View(MaxBlockFrames), random);
    const PlanarConstView in = input.View(MaxBlockFrames);
    const AudioEffectParams params = ReverbParams();
    UniquePtr<AudioEffect> whole = MakeReverb(params, 2, allocator);
    UniquePtr<AudioEffect> parts = MakeReverb(params, 2, allocator);
    Array<float> wholeLeft(allocator);
    Array<float> wholeRight(allocator);
    Array<float> partLeft(allocator);
    Array<float> partRight(allocator);
    const uint32 single[] = {MaxBlockFrames};
    Run(*whole, in, 2, wholeLeft, wholeRight, allocator, Span<const uint32>(single, 1));
    const uint32 sizes[] = {7, 300, 1, 1500, 64};
    Run(*parts, in, 2, partLeft, partRight, allocator, Span<const uint32>(sizes, 5));
    CHECK(Same(wholeLeft, partLeft) && Same(wholeRight, partRight));

    AudioEffectParams earlyOnly = params;
    earlyOnly.reverb.bypassLateReflections = true;
    AudioEffectParams lateOnly = params;
    lateOnly.reverb.bypassEarlyReflections = true;
    UniquePtr<AudioEffect> early = MakeReverb(earlyOnly, 2, allocator);
    UniquePtr<AudioEffect> late = MakeReverb(lateOnly, 2, allocator);
    Array<float> earlyLeft(allocator);
    Array<float> earlyRight(allocator);
    Array<float> lateLeft(allocator);
    Array<float> lateRight(allocator);
    Run(*early, in, 2, earlyLeft, earlyRight, allocator);
    Run(*late, in, 2, lateLeft, lateRight, allocator);
    bool summed = true;
    for (usize index = 0; index < wholeLeft.Size(); ++index) {
        summed = summed && wholeLeft[index] == earlyLeft[index] + lateLeft[index] &&
                 wholeRight[index] == earlyRight[index] + lateRight[index];
    }

    CHECK(summed);
}

// pre-delay·꼬리(3.47.5절): reflectionsDelay가 early 첫 비영 frame을 (int32)fs·ms/1000만큼 늦춘다.
// 임펄스 응답은 유한하고 줄어들며, decayTime이 길면 꼬리 에너지가 크다.
TEST(Audio_Reverb_PreDelayAndTail) {
    SystemAllocator allocator;
    const auto firstNonZero = [&](float reflectionsDelay) noexcept {
        AudioEffectParams params = ReverbParams();
        params.reverb.bypassLateReflections = true;
        params.reverb.reflectionsDelay = reflectionsDelay;
        UniquePtr<AudioEffect> reverb = MakeReverb(params, 2, allocator);
        PlanarBuffer impulse = MakeBuffer(2, MaxBlockFrames, allocator);
        Fill(impulse.View(MaxBlockFrames), 0.0f);
        impulse.View(MaxBlockFrames).channels[0][0] = 1.0f;
        impulse.View(MaxBlockFrames).channels[1][0] = 1.0f;
        PlanarBuffer silence = MakeBuffer(2, MaxBlockFrames, allocator);
        Fill(silence.View(MaxBlockFrames), 0.0f);
        Array<float> left(allocator);
        Array<float> right(allocator);
        Run(*reverb, impulse.View(MaxBlockFrames), 2, left, right, allocator);
        for (uint32 block = 0; block < 2; ++block) {
            Run(*reverb, silence.View(MaxBlockFrames), 2, left, right, allocator);
        }

        for (usize index = 0; index < left.Size(); ++index) {
            if (left[index] != 0.0f) {
                return index;
            }
        }

        return left.Size();
    };

    const usize immediate = firstNonZero(0.0f);
    const usize delayed = firstNonZero(0.1f);
    // 기대 지연은 UE 식 그대로다((int32)fs · ms / 1000 — float).
    AudioEffectParams delayedParams = ReverbParams();
    delayedParams.reverb.reflectionsDelay = 0.1f;
    const float preDelayMs = MakePlateReverbSettings(delayedParams.reverb).early.preDelayMs;
    const usize expectedShift = static_cast<usize>(static_cast<float>(Rate) * preDelayMs / 1000.0f);
    CHECK(expectedShift > 4700 && expectedShift <= 4800);
    CHECK(delayed == immediate + expectedShift);

    const auto tail = [&](float decayTime, double& head, double& late, double& rest) noexcept {
        AudioEffectParams params = ReverbParams();
        params.reverb.decayTime = decayTime;
        params.reverb.wetLevel = 1.0f;
        UniquePtr<AudioEffect> reverb = MakeReverb(params, 2, allocator);
        PlanarBuffer impulse = MakeBuffer(2, Chunk, allocator);
        Fill(impulse.View(Chunk), 0.0f);
        impulse.View(Chunk).channels[0][0] = 1.0f;
        impulse.View(Chunk).channels[1][0] = 1.0f;
        PlanarBuffer silence = MakeBuffer(2, Chunk, allocator);
        Fill(silence.View(Chunk), 0.0f);
        Array<float> left(allocator);
        Array<float> right(allocator);
        Run(*reverb, impulse.View(Chunk), 2, left, right, allocator);
        // 4 s.
        for (uint32 block = 1; block < 4 * Rate / Chunk; ++block) {
            Run(*reverb, silence.View(Chunk), 2, left, right, allocator);
        }

        bool finite = true;
        for (const float sample : left) {
            finite = finite && math::IsFinite(sample);
        }

        CHECK(finite);
        head = Energy(left, 0, Rate / 2);
        late = Energy(left, Rate, 2 * Rate);
        rest = Energy(left, 3 * Rate, 4 * Rate);
    };

    double head = 0.0;
    double late = 0.0;
    double rest = 0.0;
    tail(1.0f, head, late, rest);
    CHECK(head > 0.0 && rest < head * 1.0e-4);
    double longHead = 0.0;
    double longLate = 0.0;
    double longRest = 0.0;
    tail(8.0f, longHead, longLate, longRest);
    CHECK(longLate > late);
}

// bypass·wet 0(3.47.5절): 출력 0이고 bypass면 DryLevel 1, 아니면 dryLevel이다.
TEST(Audio_Reverb_BypassAndWet) {
    SystemAllocator allocator;
    RandomStream random(37);
    PlanarBuffer input = MakeBuffer(2, Chunk, allocator);
    FillRandom(input.View(Chunk), random);
    for (const bool bypass : {true, false}) {
        AudioEffectParams params = ReverbParams();
        params.reverb.bypass = bypass;
        params.reverb.wetLevel = 0.0f;
        params.reverb.dryLevel = 0.25f;
        UniquePtr<AudioEffect> reverb = MakeReverb(params, 2, allocator);
        Array<float> left(allocator);
        Array<float> right(allocator);
        Run(*reverb, input.View(Chunk), 2, left, right, allocator);
        bool silent = true;
        for (usize index = 0; index < left.Size(); ++index) {
            silent = silent && left[index] == 0.0f && right[index] == 0.0f;
        }

        CHECK(silent);
        CHECK(reverb->DryLevel() == (bypass ? 1.0f : 0.25f));
        CHECK(reverb->InputChannelOverride() == 2);
    }
}

// 출력 채널(3.47.5절): mono = ½(L + R), 4채널은 앞 둘, 6채널 QuadMatched·QuadFlipped·StereoOnly
// 배치.
TEST(Audio_Reverb_OutputChannels) {
    SystemAllocator allocator;
    RandomStream random(41);
    PlanarBuffer input = MakeBuffer(2, Chunk, allocator);
    FillRandom(input.View(Chunk), random);
    const PlanarConstView in = input.View(Chunk);
    const auto render = [&](uint32 channels, ReverbQuadBehavior quad, PlanarBuffer& out) noexcept {
        AudioEffectParams params = ReverbParams();
        params.reverb.quad = quad;
        UniquePtr<AudioEffect> reverb = MakeReverb(params, channels, allocator);
        reverb->Process(in, nullptr, out.View(Chunk));
    };

    PlanarBuffer stereo = MakeBuffer(2, Chunk, allocator);
    render(2, ReverbQuadBehavior::QuadMatched, stereo);
    const float* left = stereo.View(Chunk).channels[0];
    const float* right = stereo.View(Chunk).channels[1];
    PlanarBuffer mono = MakeBuffer(1, Chunk, allocator);
    render(1, ReverbQuadBehavior::QuadMatched, mono);
    PlanarBuffer four = MakeBuffer(4, Chunk, allocator);
    render(4, ReverbQuadBehavior::QuadMatched, four);
    PlanarBuffer matched = MakeBuffer(6, Chunk, allocator);
    render(6, ReverbQuadBehavior::QuadMatched, matched);
    PlanarBuffer flipped = MakeBuffer(6, Chunk, allocator);
    render(6, ReverbQuadBehavior::QuadFlipped, flipped);
    PlanarBuffer stereoOnly = MakeBuffer(6, Chunk, allocator);
    render(6, ReverbQuadBehavior::StereoOnly, stereoOnly);
    PlanarBuffer five = MakeBuffer(5, Chunk, allocator);
    render(5, ReverbQuadBehavior::QuadMatched, five);
    bool ok = true;
    for (uint32 frame = 0; frame < Chunk; ++frame) {
        const float halfLeft = left[frame] * 0.5f;
        const float halfRight = right[frame] * 0.5f;
        ok = ok && mono.View(Chunk).channels[0][frame] == 0.5f * (left[frame] + right[frame]);
        ok = ok && four.View(Chunk).channels[0][frame] == left[frame] &&
             four.View(Chunk).channels[1][frame] == right[frame] &&
             four.View(Chunk).channels[2][frame] == 0.0f &&
             four.View(Chunk).channels[3][frame] == 0.0f;
        const PlanarView m = matched.View(Chunk);
        ok = ok && m.channels[0][frame] == halfLeft && m.channels[1][frame] == halfRight &&
             m.channels[4][frame] == halfLeft && m.channels[5][frame] == halfRight &&
             m.channels[2][frame] == 0.0f && m.channels[3][frame] == 0.0f;
        const PlanarView f = flipped.View(Chunk);
        ok = ok && f.channels[4][frame] == halfRight && f.channels[5][frame] == halfLeft;
        const PlanarView v = five.View(Chunk);
        ok = ok && v.channels[0][frame] == left[frame] && v.channels[1][frame] == right[frame] &&
             v.channels[4][frame] == 0.0f;
        const PlanarView s = stereoOnly.View(Chunk);
        ok = ok && s.channels[0][frame] == left[frame] && s.channels[1][frame] == right[frame] &&
             s.channels[4][frame] == 0.0f && s.channels[5][frame] == 0.0f;
    }

    CHECK(ok);
}

// wet ramp(3.47.5절): wet을 바꾼 첫 블록 입력 이득은 지난 값 → 지금 값 ramp다(같은 ramp를 손으로 건
// 입력을 wet 1로 낸 출력과 bit까지 같다).
TEST(Audio_Reverb_WetRamp) {
    SystemAllocator allocator;
    RandomStream random(43);
    PlanarBuffer first = MakeBuffer(2, Chunk, allocator);
    PlanarBuffer second = MakeBuffer(2, Chunk, allocator);
    FillRandom(first.View(Chunk), random);
    FillRandom(second.View(Chunk), random);
    AudioEffectParams params = ReverbParams();
    params.reverb.wetLevel = 0.3f;
    UniquePtr<AudioEffect> ramped = MakeReverb(params, 2, allocator);
    AudioEffectParams unity = ReverbParams();
    unity.reverb.wetLevel = 1.0f;
    UniquePtr<AudioEffect> manual = MakeReverb(unity, 2, allocator);
    Array<float> left(allocator);
    Array<float> right(allocator);
    Array<float> manualLeft(allocator);
    Array<float> manualRight(allocator);
    PlanarBuffer scaled = MakeBuffer(2, Chunk, allocator);
    const auto scale = [&](const PlanarConstView& source, float start, float end) noexcept {
        Fill(scaled.View(Chunk), 0.0f);
        MixAddRamp(scaled.View(Chunk), source, start, end);
    };

    Run(*ramped, first.View(Chunk), 2, left, right, allocator);
    scale(first.View(Chunk), 0.3f, 0.3f);
    Run(*manual, scaled.View(Chunk), 2, manualLeft, manualRight, allocator);
    params.reverb.wetLevel = 0.6f;
    ramped->SetParameters(params);
    Run(*ramped, second.View(Chunk), 2, left, right, allocator);
    scale(second.View(Chunk), 0.3f, 0.6f);
    Run(*manual, scaled.View(Chunk), 2, manualLeft, manualRight, allocator);
    CHECK(Same(left, manualLeft) && Same(right, manualRight));
}

// 값 검사(3.47.5절): UE ClampMin/Max 밖은 InvalidArgument다.
TEST(Audio_Reverb_Validation) {
    AudioEffectParams params = ReverbParams();
    CHECK(ValidateAudioEffectParams(params));
    params.reverb.decayTime = 30.0f;
    CHECK(ValidateAudioEffectParams(params).Error() == ErrorCode::InvalidArgument);
    params = ReverbParams();
    params.reverb.wetLevel = 11.0f;
    CHECK(ValidateAudioEffectParams(params).Error() == ErrorCode::InvalidArgument);
    params = ReverbParams();
    params.reverb.decayHfRatio = 0.05f;
    CHECK(ValidateAudioEffectParams(params).Error() == ErrorCode::InvalidArgument);
    params = ReverbParams();
    params.reverb.quad = static_cast<ReverbQuadBehavior>(3);
    CHECK(ValidateAudioEffectParams(params).Error() == ErrorCode::InvalidArgument);
}

namespace {

// 2채널 임펄스(첫 frame 1)를 effect에 넣고 blocks 블록을 더 무음으로 돌린 왼쪽·오른쪽 출력이다.
void ImpulseResponse(AudioEffect& effect, uint32 blocks, Array<float>& left, Array<float>& right,
                     Allocator& allocator) noexcept {
    PlanarBuffer impulse = MakeBuffer(2, Chunk, allocator);
    Fill(impulse.View(Chunk), 0.0f);
    impulse.View(Chunk).channels[0][0] = 1.0f;
    impulse.View(Chunk).channels[1][0] = 1.0f;
    PlanarBuffer silence = MakeBuffer(2, Chunk, allocator);
    Fill(silence.View(Chunk), 0.0f);
    Run(effect, impulse.View(Chunk), 2, left, right, allocator);
    for (uint32 block = 0; block < blocks; ++block) {
        Run(effect, silence.View(Chunk), 2, left, right, allocator);
    }
}

usize FirstNonZero(const Array<float>& samples) noexcept {
    for (usize index = 0; index < samples.Size(); ++index) {
        if (samples[index] != 0.0f) {
            return index;
        }
    }

    return samples.Size();
}

} // namespace

// 구조 기준값(리뷰 반영 — UE 식을 다시 쓰지 않고 구조에서 유도): early만·pre-delay 0 임펄스의 첫
// 표본은 gain·Σⱼ(−0.25·u₀·gⱼ·aⱼ)이고(왼쪽 FDN 계수), late만이면 L의 첫 비영 frame은 오른쪽 plate A,
// R은 왼쪽 plate A 지연으로 나온다(교차 매핑 — 둘의 차이 = 왼쪽 A − 오른쪽 A).
TEST(Audio_Reverb_StructureReferences) {
    SystemAllocator allocator;
    AudioEffectParams earlyOnly = ReverbParams();
    earlyOnly.reverb.bypassLateReflections = true;
    earlyOnly.reverb.reflectionsDelay = 0.0f;
    earlyOnly.reverb.wetLevel = 1.0f;
    UniquePtr<AudioEffect> early = MakeReverb(earlyOnly, 2, allocator);
    Array<float> left(allocator);
    Array<float> right(allocator);
    ImpulseResponse(*early, 0, left, right, allocator);
    const PlateReverbSettings settings = MakePlateReverbSettings(earlyOnly.reverb);
    const double bandwidthG =
        platform::PlatformMath::Log(1.0 + static_cast<double>(settings.early.bandwidth)) /
        platform::PlatformMath::Log(2.0);
    const double u0 = 1.0 - bandwidthG;
    const double allPassG[4] = {0.1, 0.2, 0.3, 0.4};
    const double offsets[4] = {0.1, -0.12, 0.08, -0.07};
    double expected = 0.0;
    for (uint32 j = 0; j < 4; ++j) {
        const double b =
            math::Min(static_cast<double>(settings.early.absorption) + offsets[j], 0.9999);
        expected += -0.25 * u0 * allPassG[j] * (1.0 - b);
    }

    expected *= settings.early.gain;
    CHECK(math::Abs(static_cast<double>(left[0]) - expected) < 1.0e-6);

    AudioEffectParams lateOnly = ReverbParams();
    lateOnly.reverb.bypassEarlyReflections = true;
    lateOnly.reverb.lateDelay = 0.0f;
    lateOnly.reverb.wetLevel = 1.0f;
    UniquePtr<AudioEffect> late = MakeReverb(lateOnly, 2, allocator);
    Array<float> lateLeft(allocator);
    Array<float> lateRight(allocator);
    ImpulseResponse(*late, 2, lateLeft, lateRight, allocator);
    const usize leftFirst = FirstNonZero(lateLeft);
    const usize rightFirst = FirstNonZero(lateRight);
    const usize leftA = static_cast<usize>(static_cast<float>(Rate) / 29761.0f * 353.0f);
    const usize rightA = static_cast<usize>(static_cast<float>(Rate) / 29761.0f * 266.0f);
    CHECK(leftFirst < lateLeft.Size() && rightFirst < lateRight.Size());
    CHECK(leftFirst >= rightA && rightFirst - leftFirst == leftA - rightA);
}

// 다른 샘플률(리뷰 반영): 8000·44100·192000 Hz에서 지연 반올림·ring 경계를 지나 유한·비영이다.
TEST(Audio_Reverb_OtherSampleRates) {
    SystemAllocator allocator;
    for (const uint32 rate : {MinMixSampleRate, 44100u, MaxMixSampleRate}) {
        AudioEffectParams params = ReverbParams();
        params.reverb.wetLevel = 1.0f;
        auto created = CreateAudioEffect(params, rate, 2, MaxBlockFrames, allocator);
        REQUIRE(created);
        Array<float> left(allocator);
        Array<float> right(allocator);
        ImpulseResponse(*created.Value(), rate / Chunk, left, right, allocator);
        bool finite = true;
        for (const float sample : left) {
            finite = finite && math::IsFinite(sample);
        }

        CHECK(finite && FirstNonZero(left) < left.Size() && FirstNonZero(right) < right.Size());
    }
}

// Reset·mono 입력(리뷰 반영): Reset 뒤 무음 입력은 0(옛 꼬리 없음), mono 입력은 같은 값 stereo
// 입력과 bit까지 같다(early는 양쪽에 같은 입력, late는 (x + x)·c/2 = x·c).
// 재생 중 그래프 교체(3.60b절): 꼬리를 받은 처리기는 원본과 같은 소리를 이어 내고, 원본을 비워도
// 영향이 없다(지연선 주소가 자기 메모리다).
TEST(Audio_Reverb_CopyStateContinues) {
    SystemAllocator allocator;
    PlateReverbSettings settings;
    settings.early.preDelayMs = 20.0f;
    settings.late.lateDelayMs = 30.0f;
    const usize floats = PlateReverb::FloatsFor(Rate);
    Array<float> memoryA(allocator);
    Array<float> memoryB(allocator);
    Array<float> memoryC(allocator);
    REQUIRE(memoryA.TryResize(floats) && memoryB.TryResize(floats) && memoryC.TryResize(floats));
    PlateReverb source(memoryA.Data(), Rate, settings);
    PlateReverb steady(memoryB.Data(), Rate, settings);
    PlateReverb target(memoryC.Data(), Rate, settings);

    RandomStream random(0x5D);
    PlanarBuffer input = MakeBuffer(2, Chunk, allocator);
    PlanarBuffer output = MakeBuffer(2, Chunk, allocator);
    PlanarBuffer expected = MakeBuffer(2, Chunk, allocator);
    constexpr uint32 WarmChunks = 8;
    for (uint32 chunk = 0; chunk < WarmChunks; ++chunk) {
        FillRandom(input.View(), random);
        source.Process(input.Channel(0), input.Channel(1), Chunk, output.Channel(0),
                       output.Channel(1));
        steady.Process(input.Channel(0), input.Channel(1), Chunk, output.Channel(0),
                       output.Channel(1));
    }

    target.CopyStateFrom(source);
    source.Flush();
    for (uint32 chunk = 0; chunk < WarmChunks; ++chunk) {
        FillRandom(input.View(), random);
        target.Process(input.Channel(0), input.Channel(1), Chunk, output.Channel(0),
                       output.Channel(1));
        steady.Process(input.Channel(0), input.Channel(1), Chunk, expected.Channel(0),
                       expected.Channel(1));
        CHECK(BitEqual(output.View(), expected.View()));
    }
}

TEST(Audio_Reverb_ResetAndMonoInput) {
    SystemAllocator allocator;
    RandomStream random(47);
    PlanarBuffer noise = MakeBuffer(2, Chunk, allocator);
    FillRandom(noise.View(Chunk), random);
    UniquePtr<AudioEffect> reverb = MakeReverb(ReverbParams(), 2, allocator);
    Array<float> left(allocator);
    Array<float> right(allocator);
    Run(*reverb, noise.View(Chunk), 2, left, right, allocator);
    reverb->Reset();
    PlanarBuffer silence = MakeBuffer(2, Chunk, allocator);
    Fill(silence.View(Chunk), 0.0f);
    Array<float> afterLeft(allocator);
    Array<float> afterRight(allocator);
    Run(*reverb, silence.View(Chunk), 2, afterLeft, afterRight, allocator);
    bool silent = true;
    for (usize index = 0; index < afterLeft.Size(); ++index) {
        silent = silent && afterLeft[index] == 0.0f && afterRight[index] == 0.0f;
    }

    CHECK(silent);

    PlanarBuffer mono = MakeBuffer(1, Chunk, allocator);
    FillRandom(mono.View(Chunk), random);
    PlanarBuffer doubled = MakeBuffer(2, Chunk, allocator);
    for (uint32 channel = 0; channel < 2; ++channel) {
        for (uint32 frame = 0; frame < Chunk; ++frame) {
            doubled.View(Chunk).channels[channel][frame] = mono.View(Chunk).channels[0][frame];
        }
    }

    UniquePtr<AudioEffect> fromMono = MakeReverb(ReverbParams(), 2, allocator);
    UniquePtr<AudioEffect> fromStereo = MakeReverb(ReverbParams(), 2, allocator);
    Array<float> monoLeft(allocator);
    Array<float> monoRight(allocator);
    Array<float> stereoLeft(allocator);
    Array<float> stereoRight(allocator);
    Run(*fromMono, mono.View(Chunk), 2, monoLeft, monoRight, allocator);
    Run(*fromStereo, doubled.View(Chunk), 2, stereoLeft, stereoRight, allocator);
    CHECK(Same(monoLeft, stereoLeft) && Same(monoRight, stereoRight));
}

} // namespace audio_reverb_tests_file
