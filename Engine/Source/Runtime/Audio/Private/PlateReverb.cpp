#include <Audio/PlateReverb.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// plate 리버브다(Docs/Design/AudioSystem 3.47.5절 — UE ReverbFast·EarlyReflectionsFast·
// LateReflectionsFast·FeedbackDelayNetwork·IntegerDelay·LongDelayAPF·DynamicDelayAPF·
// LinearInterpFractionalDelay·BufferOnePoleLPF를 표본 단위로 옮겼다).
namespace rocks::audio {

namespace {

// UE 프리셋 지연의 기준 샘플률이다(지연 = (int32)(fs / 29761 · 프리셋)).
constexpr float PresetSampleRate = 29761.0f;

// early FDN 지연 프리셋이다(UE FFDNDelaySettings — 5 × 값).
constexpr float EarlyLeftPresets[FeedbackLineCount] = {5 * 142, 5 * 107, 5 * 379, 5 * 277};
constexpr float EarlyRightPresets[FeedbackLineCount] = {5 * 279, 5 * 137, 5 * 213, 5 * 327};
// FDN 입력 배율과 all-pass g다(UE FEarlyReflectionsFast).
constexpr float EarlyInputScale = 0.25f;
constexpr float EarlyAllPassG[FeedbackLineCount] = {0.1f, 0.2f, 0.3f, 0.4f};
// FDN LPF b 오프셋과 상한이다(UE ApplySettings).
constexpr float EarlyLeftAbsorptionOffsets[FeedbackLineCount] = {0.1f, -0.12f, 0.08f, -0.07f};
constexpr float EarlyRightAbsorptionOffsets[FeedbackLineCount] = {0.17f, -0.07f, 0.05f, -0.11f};
constexpr float EarlyLeftLpfLimit = 0.9999f;
constexpr float EarlyRightLpfLimit = 0.999f;
// pre-delay ring 최대는 생성 인자 PlateReverbLimits다(UE는 early·late 모두 2 s를 잡는다 — 버스
// 리버브는 값 범위로 닿는 최대만 잡아 메모리·flush 비용을 줄인다. 출력은 같다 — 지연 N에만 달림).

// late pre-delay ring의 여유 표본이다(UE 2000 ms + 8).
constexpr uint32 LatePreDelayPadding = 8;
// late 입력 all-pass 프리셋과 diffusion 오프셋이다(UE APF1–4).
constexpr float LateAllPassPresets[LateInputAllPassCount] = {142, 107, 379, 277};
constexpr float LateDiffusionOffset = 0.125f;

// plate 지연 프리셋 순서: 변조 기준·폭, A, B, C, D, APF, E, F, G, H, I(UE DefaultLeft·RightDelays).
constexpr uint32 PlatePresetCount = 12;
constexpr float PlatePresets[2][PlatePresetCount] = {
    {908, 16, 353, 837, 2437, 590, 2656, 187, 1041, 1066, 1607, 463},
    {672, 16, 266, 1845, 863, 1479, 1800, 335, 1578, 121, 1875, 1724}};
// plate all-pass density 오프셋과 변조 all-pass g 한계·ease 시간이다(UE
// SetDensity·FDynamicDelayAPF).
constexpr float PlateAllPassDensityOffset = 0.15f;
constexpr float ModulatedGLimit = 0.9f;
constexpr float ModulatedEaseSeconds = 1.0f;

constexpr float MillisecondsPerSecondFloat = 1000.0f;
// early FDN 되먹임 배율(UE (1 − decay) · 0.5)과 LFO 출력 [0, 1] 사상(½·sin + ½)이다.
constexpr float EarlyFeedbackScale = 0.5f;
constexpr float ModulationHalf = 0.5f;
constexpr float FullTurn = 2.0f;
constexpr float PlateDecibelScale = 20.0f;
constexpr float PlateDecibelBase = 10.0f;

uint32 PresetDelay(uint32 sampleRate, float preset) noexcept {
    return static_cast<uint32>(static_cast<float>(sampleRate) / PresetSampleRate * preset);
}

uint32 EarlyMaxPreDelay(uint32 sampleRate, const PlateReverbLimits& limits) noexcept {
    // ApplySettings의 지연 식과 같은 꼴(UE (int32)fs · ms / 1000)이다.
    return static_cast<uint32>(static_cast<float>(static_cast<int32>(sampleRate)) *
                               limits.earlyPreDelayMs / MillisecondsPerSecondFloat);
}

uint32 LateMaxPreDelay(uint32 sampleRate, const PlateReverbLimits& limits) noexcept {
    return static_cast<uint32>(static_cast<float>(sampleRate) * limits.latePreDelayMs /
                               MillisecondsPerSecondFloat) +
           LatePreDelayPadding;
}

// UE FastSin(x) = 4x/π · (1 − |x|/π)다([−π, π]).
float FastSine(float x) noexcept {
    return (4.0f * x) / math::Pi<float> * (1.0f - math::Abs(x) / math::Pi<float>);
}

// UE NormalizedLinearToLog: log₂(1 + x).
float NormalizedLinearToLog(float linear) noexcept {
    const float inverseLn2 = 1.0f / platform::PlatformMath::Log(2.0f);
    return platform::PlatformMath::Log(1.0f + linear) * inverseLn2;
}

// 지연선 크기 목록이다(생성자가 같은 순서로 나눠 쓴다).
constexpr uint32 SizeCount = 2 + 8 + 1 + 4 + 2 * 11;

void SizesFor(uint32 sampleRate, const PlateReverbLimits& limits,
              uint32 (&sizes)[SizeCount]) noexcept {
    uint32 at = 0;
    const uint32 earlyMax = EarlyMaxPreDelay(sampleRate, limits);
    sizes[at++] = earlyMax + 1;
    sizes[at++] = earlyMax + 1;
    for (const float preset : EarlyLeftPresets) {
        sizes[at++] = PresetDelay(sampleRate, preset);
    }

    for (const float preset : EarlyRightPresets) {
        sizes[at++] = PresetDelay(sampleRate, preset);
    }

    sizes[at++] = LateMaxPreDelay(sampleRate, limits) + 1;
    for (const float preset : LateAllPassPresets) {
        sizes[at++] = PresetDelay(sampleRate, preset);
    }

    for (const auto& plate : PlatePresets) {
        const uint32 base = PresetDelay(sampleRate, plate[0]);
        const uint32 delta = PresetDelay(sampleRate, plate[1]);
        // 변조 all-pass: 최대 지연 + 1 칸을 읽으므로 최대 + 2다.
        sizes[at++] = base + delta + 2;
        for (uint32 index = 2; index < PlatePresetCount; ++index) {
            sizes[at++] = PresetDelay(sampleRate, plate[index]);
        }
    }

    ROCKS_ASSERT(at == SizeCount);
}

void Zero(float* data, uint32 size) noexcept {
    for (uint32 index = 0; index < size; ++index) {
        data[index] = 0.0f;
    }
}

} // namespace

usize PlateReverb::FloatsFor(uint32 sampleRate, const PlateReverbLimits& limits) noexcept {
    uint32 sizes[SizeCount] = {};
    SizesFor(sampleRate, limits, sizes);
    usize total = 0;
    for (const uint32 size : sizes) {
        total += size;
    }

    return total;
}

float PlateReverb::FixedDelay::Step(float input) noexcept {
    const float output = data[position];
    data[position] = input;
    position = position + 1 == size ? 0 : position + 1;
    return output;
}

float PlateReverb::VariableDelay::Step(float input) noexcept {
    data[position] = input;
    const uint32 read = position >= delay ? position - delay : position + size - delay;
    const float output = data[read];
    position = position + 1 == size ? 0 : position + 1;
    return output;
}

float PlateReverb::LongAllPass::Step(float input, float& written) noexcept {
    // UE ArrayAPFLongDelayProcess: w = d·g + x, y = w·(−g) + d.
    const float delayed = line.Peek();
    const float w = delayed * g + input;
    written = w;
    (void)line.Step(w);
    return w * -g + delayed;
}

void PlateReverb::ModulatedAllPass::SetG(float g, uint32 easeFrames) noexcept {
    // UE FLinearEase::SetValue: 지금 값에서 목표로 easeFrames 동안 옮긴다(0이면 바로).
    gStart = gCurrent;
    gTarget = g;
    tick = 0;
    duration = easeFrames;
    if (duration == 0) {
        gCurrent = g;
        gStart = g;
    }
}

float PlateReverb::ModulatedAllPass::Step(float input, float delay) noexcept {
    // 이 표본의 g(ease 값 — tick을 쓴 뒤 올린다).
    if (tick < duration) {
        gCurrent =
            gStart + (gTarget - gStart) * static_cast<float>(tick) / static_cast<float>(duration);
        ++tick;
    } else {
        gCurrent = gTarget;
    }

    const float g = gCurrent;
    // 분수 지연(UE ArrayLerpFractionalDelay): f = d − 정수 앞 지연, [0, 최대]로 자른 뒤 ⌊f⌋ 칸
    // (1 − frac)과 그 앞 칸 frac의 합이다.
    const float fraction = math::Clamp(delay - static_cast<float>(integerDelay), 0.0f, maxFraction);
    const float floored = platform::PlatformMath::Floor(fraction);
    const float upperWeight = fraction - floored;
    const float lowerWeight = 1.0f - upperWeight;
    const uint32 back = integerDelay + static_cast<uint32>(floored);
    const uint32 lowerIndex = position >= back ? position - back : position + size - back;
    const uint32 upperIndex = lowerIndex == 0 ? size - 1 : lowerIndex - 1;
    const float delayed = data[lowerIndex] * lowerWeight + data[upperIndex] * upperWeight;
    // UE DynamicDelayAPF: w = x + d·g, y = w·(−g) + d.
    const float w = input + delayed * g;
    data[position] = w;
    position = position + 1 == size ? 0 : position + 1;
    return w * -g + delayed;
}

float PlateReverb::FeedbackNetwork::Step(float input) noexcept {
    float delayOut[FeedbackLineCount];
    for (uint32 j = 0; j < FeedbackLineCount; ++j) {
        delayOut[j] = lines[j].Peek();
    }

    const float scaled = EarlyInputScale * input;
    float delayIn[FeedbackLineCount];
    for (uint32 j = 0; j < FeedbackLineCount; ++j) {
        delayIn[j] = (scaled + mix[j]) + (apfG[j] * delayOut[j]);
    }

    float output = 0.0f;
    for (uint32 j = 0; j < FeedbackLineCount; ++j) {
        const float allPassOut = (delayIn[j] * -apfG[j]) + delayOut[j];
        lpfZ[j] = (allPassOut * lpfA[j]) + (lpfZ[j] * lpfB[j]);
        output += lpfZ[j];
    }

    // UE FDN 혼합 행렬이다.
    mix[0] = feedback * (-lpfZ[1] + lpfZ[2]);
    mix[1] = feedback * (lpfZ[0] + lpfZ[3]);
    mix[2] = feedback * (lpfZ[0] - lpfZ[3]);
    mix[3] = feedback * (-lpfZ[1] - lpfZ[2]);
    for (uint32 j = 0; j < FeedbackLineCount; ++j) {
        (void)lines[j].Step(delayIn[j]);
    }

    return output;
}

void PlateReverb::FeedbackNetwork::Flush() noexcept {
    for (uint32 j = 0; j < FeedbackLineCount; ++j) {
        Zero(lines[j].data, lines[j].size);
        lines[j].position = 0;
        lpfZ[j] = 0.0f;
        mix[j] = 0.0f;
    }
}

void PlateReverb::Plate::Step(float input, float feedback, float delay) noexcept {
    // UE ArrayWeightedSum(feedback, 1.0 − Decay, input): 이득은 double 식을 float로 받는다.
    const float feedbackGain = static_cast<float>(1.0 - static_cast<double>(decay));
    const float mixed = (feedback * feedbackGain) + input;
    const float modulatedOut = modulated.Step(mixed, delay);
    taps[0] = a.Step(modulatedOut);
    taps[1] = b.Step(taps[0]);
    taps[2] = c.Step(taps[1]);
    float damped = d.Step(taps[2]);
    damped *= 1.0f - dampening;
    float filtered = lowPass.Step(damped);
    filtered *= 1.0f - decay;
    float written = 0.0f;
    const float allPassOut = allPass.Step(filtered, written);
    taps[3] = e.Step(written);
    taps[4] = f.Step(taps[3]);
    taps[5] = g.Step(allPassOut);
    taps[6] = h.Step(taps[5]);
    (void)i.Step(taps[6]);
}

PlateReverb::PlateReverb(float* memory, uint32 sampleRate, const PlateReverbSettings& settings,
                         const PlateReverbLimits& limits) noexcept
    : memory_(memory), total_(FloatsFor(sampleRate, limits)), sampleRate_(sampleRate),
      limits_(limits), settings_(settings) {
    Zero(memory_, static_cast<uint32>(total_));
    uint32 sizes[SizeCount] = {};
    SizesFor(sampleRate, limits, sizes);
    uint32 at = 0;
    for (EarlySide& side : early_) {
        side.preDelay.size = sizes[at++];
        side.preDelay.data = Carve(side.preDelay.size);
    }

    for (EarlySide& side : early_) {
        for (FixedDelay& line : side.network.lines) {
            InitFixed(line, sizes[at++]);
        }
    }

    latePreDelay_.size = sizes[at++];
    latePreDelay_.data = Carve(latePreDelay_.size);
    for (LongAllPass& allPass : lateAllPass_) {
        InitFixed(allPass.line, sizes[at++]);
    }

    for (uint32 side = 0; side < 2; ++side) {
        Plate& plate = plates_[side];
        const uint32 base = PresetDelay(sampleRate, PlatePresets[side][0]);
        const uint32 delta = PresetDelay(sampleRate, PlatePresets[side][1]);
        plate.modulationBase = static_cast<float>(base);
        plate.modulationDelta = static_cast<float>(delta);
        plate.modulated.size = sizes[at++];
        plate.modulated.data = Carve(plate.modulated.size);
        // UE FDynamicDelayAPF: 정수 앞 지연 = min − 1, 분수 상한 = max − min + 1.
        plate.modulated.integerDelay = base - delta - 1;
        plate.modulated.maxFraction = static_cast<float>(2 * delta + 1);
        // 생성 때 g = −0(바로) — 첫 density 값은 ApplySettings가 1 s ease로 준다(UE).
        plate.modulated.SetG(0.0f, 0);
        FixedDelay* lines[] = {&plate.a, &plate.b, &plate.c, &plate.d};
        for (FixedDelay* line : lines) {
            InitFixed(*line, sizes[at++]);
        }

        InitFixed(plate.allPass.line, sizes[at++]);
        FixedDelay* tail[] = {&plate.e, &plate.f, &plate.g, &plate.h, &plate.i};
        for (FixedDelay* line : tail) {
            InitFixed(*line, sizes[at++]);
        }
    }

    ROCKS_ASSERT(at == SizeCount && used_ == total_);
    phase_ = 0.0f;
    quadPhase_ = math::Pi<float> / 2.0f;
    // UE: 2.0 * PI / SampleRate(PI는 float 상수를 double로 올린 값).
    phaseIncrement_ = static_cast<float>(2.0 * static_cast<double>(math::Pi<float>) /
                                         static_cast<double>(sampleRate));
    ApplySettings();
}

float* PlateReverb::Carve(uint32 floats) noexcept {
    float* block = memory_ + used_;
    used_ += floats;
    ROCKS_ASSERT(used_ <= total_);
    return block;
}

void PlateReverb::InitFixed(FixedDelay& delay, uint32 size) noexcept {
    ROCKS_ASSERT(size > 0);
    delay.size = size;
    delay.data = Carve(size);
    delay.position = 0;
}

void PlateReverb::SetSettings(const PlateReverbSettings& settings) noexcept {
    // UE FPlateReverbFast::SetSettings: 켠 것을 끄면 그 상태를 지운다.
    if (settings_.enableEarly && !settings.enableEarly) {
        FlushEarly();
    }

    if (settings_.enableLate && !settings.enableLate) {
        FlushLate();
    }

    settings_ = settings;
    ApplySettings();
}

void PlateReverb::ApplySettings() noexcept {
    const EarlyReflectionSettings& early = settings_.early;
    const LateReflectionSettings& checked = settings_.late;
    // 범위 밖 값은 되먹임이 발산한다 — MakePlateReverbSettings(UE ClampSettings)를 거친 값이어야
    // 한다.
    ROCKS_ASSERT(early.decay > 0.0f && early.decay <= 1.0f && early.bandwidth >= 0.0f &&
                 early.bandwidth < 1.0f && early.absorption >= 0.0f && early.absorption < 1.0f);
    ROCKS_ASSERT(checked.decay > 0.0f && checked.decay <= 1.0f && checked.bandwidth >= 0.0f &&
                 checked.bandwidth < 1.0f && checked.dampening >= 0.0f &&
                 checked.dampening < 1.0f && checked.diffusion >= 0.0f &&
                 checked.diffusion < 1.0f && checked.density >= 0.0f && checked.density <= 1.0f);
    // UE: (int32)SampleRate · PreDelayMsec / 1000.0f.
    const float earlyDelay = static_cast<float>(static_cast<int32>(sampleRate_)) *
                             early.preDelayMs / MillisecondsPerSecondFloat;
    const uint32 earlyMax = EarlyMaxPreDelay(sampleRate_, limits_);
    const float lowPassG = NormalizedLinearToLog(early.bandwidth);
    const float earlyFeedback = (1.0f - early.decay) * EarlyFeedbackScale;
    for (uint32 side = 0; side < 2; ++side) {
        EarlySide& target = early_[side];
        const uint32 delay = static_cast<uint32>(earlyDelay);
        // 상한(PlateReverbLimits) 안이어야 한다.
        ROCKS_ASSERT(delay <= earlyMax);
        target.preDelay.delay = delay < earlyMax ? delay : earlyMax;
        target.lowPass.SetG(lowPassG);
        const float* offsets = side == 0 ? EarlyLeftAbsorptionOffsets : EarlyRightAbsorptionOffsets;
        const float limit = side == 0 ? EarlyLeftLpfLimit : EarlyRightLpfLimit;
        for (uint32 j = 0; j < FeedbackLineCount; ++j) {
            target.network.lpfB[j] = math::Min(early.absorption + offsets[j], limit);
            target.network.lpfA[j] = 1.0f - target.network.lpfB[j];
            target.network.apfG[j] = EarlyAllPassG[j];
        }

        target.network.feedback = earlyFeedback;
    }

    earlyGain_ = early.gain;

    const LateReflectionSettings& late = settings_.late;
    lateGain_ = platform::PlatformMath::Pow(PlateDecibelBase, late.lateGainDb / PlateDecibelScale);
    const uint32 lateDelay = static_cast<uint32>(
        late.lateDelayMs * static_cast<float>(sampleRate_) / MillisecondsPerSecondFloat);
    const uint32 lateMax = LateMaxPreDelay(sampleRate_, limits_);
    ROCKS_ASSERT(lateDelay <= lateMax);
    latePreDelay_.delay = lateDelay < lateMax ? lateDelay : lateMax;
    lateLowPass_.SetG(1.0f - late.bandwidth);
    lateAllPass_[0].g = late.diffusion;
    lateAllPass_[1].g = late.diffusion;
    lateAllPass_[2].g = late.diffusion - LateDiffusionOffset;
    lateAllPass_[3].g = late.diffusion - LateDiffusionOffset;
    const uint32 easeFrames =
        static_cast<uint32>(static_cast<float>(sampleRate_) * ModulatedEaseSeconds);
    for (Plate& plate : plates_) {
        // UE SetDensity·SetDampening·SetDecay(설정마다 다시 부른다 — 변조 g ease도 다시 시작).
        plate.modulated.SetG(math::Clamp(-late.density, -ModulatedGLimit, ModulatedGLimit),
                             easeFrames);
        plate.allPass.g = late.density - PlateAllPassDensityOffset;
        plate.dampening = late.dampening;
        plate.lowPass.SetG(late.dampening);
        plate.decay = late.decay;
    }
}

void PlateReverb::FlushEarly() noexcept {
    for (EarlySide& side : early_) {
        Zero(side.preDelay.data, side.preDelay.size);
        side.preDelay.position = 0;
        side.lowPass.z1 = 0.0f;
        side.network.Flush();
    }
}

void PlateReverb::FlushLate() noexcept {
    Zero(latePreDelay_.data, latePreDelay_.size);
    latePreDelay_.position = 0;
    lateLowPass_.z1 = 0.0f;
    for (LongAllPass& allPass : lateAllPass_) {
        Zero(allPass.line.data, allPass.line.size);
        allPass.line.position = 0;
    }

    for (Plate& plate : plates_) {
        FixedDelay* lines[] = {&plate.a, &plate.b, &plate.c, &plate.d, &plate.allPass.line,
                               &plate.e, &plate.f, &plate.g, &plate.h, &plate.i};
        for (FixedDelay* line : lines) {
            Zero(line->data, line->size);
            line->position = 0;
        }

        Zero(plate.modulated.data, plate.modulated.size);
        plate.modulated.position = 0;
        plate.lowPass.z1 = 0.0f;
    }
}

void PlateReverb::RebaseLines(const float* fromMemory) noexcept {
    const auto rebase = [&](float*& data) noexcept { data = memory_ + (data - fromMemory); };
    for (EarlySide& side : early_) {
        rebase(side.preDelay.data);
        for (FixedDelay& line : side.network.lines) {
            rebase(line.data);
        }
    }

    rebase(latePreDelay_.data);
    for (LongAllPass& allPass : lateAllPass_) {
        rebase(allPass.line.data);
    }

    for (Plate& plate : plates_) {
        rebase(plate.modulated.data);
        FixedDelay* lines[] = {&plate.a, &plate.b, &plate.c, &plate.d, &plate.allPass.line,
                               &plate.e, &plate.f, &plate.g, &plate.h, &plate.i};
        for (FixedDelay* line : lines) {
            rebase(line->data);
        }
    }
}

void PlateReverb::CopyStateFrom(const PlateReverb& other) noexcept {
    ROCKS_ASSERT(total_ == other.total_ && sampleRate_ == other.sampleRate_);
    if (this == &other) {
        return;
    }

    // 같은 rate·한계면 지연선 배치가 같다. 내용을 통째로 옮기고 주소만 이 메모리로 바꾼다.
    platform::MemoryCopy(memory_, other.memory_, total_ * sizeof(float));
    limits_ = other.limits_;
    settings_ = other.settings_;
    for (uint32 side = 0; side < 2; ++side) {
        early_[side] = other.early_[side];
        plates_[side] = other.plates_[side];
    }

    earlyGain_ = other.earlyGain_;
    latePreDelay_ = other.latePreDelay_;
    lateLowPass_ = other.lateLowPass_;
    for (uint32 index = 0; index < LateInputAllPassCount; ++index) {
        lateAllPass_[index] = other.lateAllPass_[index];
    }

    lateGain_ = other.lateGain_;
    phase_ = other.phase_;
    quadPhase_ = other.quadPhase_;
    phaseIncrement_ = other.phaseIncrement_;
    RebaseLines(other.memory_);
}

void PlateReverb::Flush() noexcept {
    FlushEarly();
    FlushLate();
}

void PlateReverb::Process(const float* left, const float* right, uint32 frames, float* outLeft,
                          float* outRight) noexcept {
    const bool stereo = right != nullptr;
    if (!settings_.enableEarly && !settings_.enableLate) {
        for (uint32 frame = 0; frame < frames; ++frame) {
            outLeft[frame] = 0.0f;
            outRight[frame] = 0.0f;
        }

        return;
    }

    // UE late 입력 배율: Bandwidth · Gain / 채널 수.
    const float lateScale =
        settings_.late.bandwidth * lateGain_ / static_cast<float>(stereo ? 2 : 1);
    for (uint32 frame = 0; frame < frames; ++frame) {
        const float inLeft = left[frame];
        const float inRight = stereo ? right[frame] : left[frame];
        float earlyLeft = 0.0f;
        float earlyRight = 0.0f;
        if (settings_.enableEarly) {
            const float inputs[2] = {inLeft, inRight};
            float outputs[2] = {};
            for (uint32 side = 0; side < 2; ++side) {
                EarlySide& target = early_[side];
                const float delayed = target.preDelay.Step(inputs[side]);
                const float filtered = target.lowPass.Step(delayed);
                outputs[side] = target.network.Step(filtered) * earlyGain_;
            }

            earlyLeft = outputs[0];
            earlyRight = outputs[1];
        }

        float lateLeft = 0.0f;
        float lateRight = 0.0f;
        if (settings_.enableLate) {
            const float summed = stereo ? inLeft + inRight : inLeft;
            float x = latePreDelay_.Step(summed * lateScale);
            x = lateLowPass_.Step(x);
            float written = 0.0f;
            for (LongAllPass& allPass : lateAllPass_) {
                x = allPass.Step(x, written);
            }

            // 상대 plate 지연선 I의 이번 표본 출력을 되먹인다(UE PeekDelayLine).
            const float feedbackLeft = plates_[1].i.Peek();
            const float feedbackRight = plates_[0].i.Peek();
            const float normal = ModulationHalf * FastSine(phase_) + ModulationHalf;
            const float quad = ModulationHalf * FastSine(quadPhase_) + ModulationHalf;
            phase_ += phaseIncrement_;
            if (phase_ > math::Pi<float>) {
                phase_ -= FullTurn * math::Pi<float>;
            }

            quadPhase_ += phaseIncrement_;
            if (quadPhase_ > math::Pi<float>) {
                quadPhase_ -= FullTurn * math::Pi<float>;
            }

            Plate& leftPlate = plates_[0];
            Plate& rightPlate = plates_[1];
            leftPlate.Step(x, feedbackLeft,
                           leftPlate.modulationBase + (normal * leftPlate.modulationDelta));
            rightPlate.Step(x, feedbackRight,
                            rightPlate.modulationBase + (quad * rightPlate.modulationDelta));
            // UE LR 344–357 출력 혼합(같은 순서).
            lateLeft = rightPlate.taps[0];
            lateLeft += rightPlate.taps[2];
            lateLeft -= rightPlate.taps[4];
            lateLeft += rightPlate.taps[6];
            lateLeft -= leftPlate.taps[1];
            lateLeft -= leftPlate.taps[3];
            lateLeft -= leftPlate.taps[5];
            lateRight = leftPlate.taps[0];
            lateRight += leftPlate.taps[2];
            lateRight -= leftPlate.taps[4];
            lateRight += leftPlate.taps[6];
            lateRight -= rightPlate.taps[1];
            lateRight -= rightPlate.taps[3];
            lateRight -= rightPlate.taps[5];
        }

        if (settings_.enableEarly && settings_.enableLate) {
            outLeft[frame] = earlyLeft + lateLeft;
            outRight[frame] = earlyRight + lateRight;
        } else if (settings_.enableEarly) {
            outLeft[frame] = earlyLeft;
            outRight[frame] = earlyRight;
        } else {
            outLeft[frame] = lateLeft;
            outRight[frame] = lateRight;
        }
    }
}

} // namespace rocks::audio
