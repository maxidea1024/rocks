#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// envelope 노드다(Docs/Design/AudioSystem 3.57.24절 f5c, UE MetasoundADEnvelopeNode·
// ADSREnvelopeNode). Audio 변형은 표본마다(trigger frame 정확), Float 변형은 블록마다 한 값(frame
// 0에서 시작하는 구간만 값을 낸다 — UE와 같다). 두 UE 결함은 고친다(3.57.27절): Float AD가 지금
// 값을 기억하지 않아 다시 trigger되면 0에서 시작하던 것, Audio AD loop 지점 표본을 쓰지 않던 것.
namespace rocks::soundgraph::nodes {

namespace {

constexpr int64 EnvelopeIdle = -1;
// UE KINDA_SMALL_NUMBER(곡선 하한·ease 끝 판정)다.
constexpr double EnvelopeKindaSmall = 1.0e-4;
// UE FExponentialEase 계수(AD 0.01, ADSR 0.1)다.
constexpr double AdEaseFactor = 0.01;
constexpr double AdsrEaseFactor = 0.1;
constexpr double DefaultAttackSeconds = 0.01;
constexpr double DefaultAdDecaySeconds = 1.0;
constexpr double DefaultAdsrDecaySeconds = 0.2;
constexpr float DefaultSustainLevel = 0.5f;
constexpr double DefaultReleaseSeconds = 1.0;
// 한 구간 frame 수 상한이다(UE INT_MAX / 4).
constexpr double MaxSegmentFrames = 536870911.0;

bool IsEnvelopeType(SoundPinType type) noexcept {
    return type == SoundPinType::Float || type == SoundPinType::Audio;
}

// 한 극 ease다(UE FExponentialEase: 값 = (1 − f) × 값 + f × 목표, 끝 = |목표 − 값| < 1e−4).
struct EnvelopeEase {
    double value = 0.0;
    double target = 0.0;
    double factor = AdEaseFactor;

    double Next() noexcept {
        value = (1.0 - factor) * value + factor * target;
        return value;
    }

    bool Done() const noexcept {
        return platform::PlatformMath::Abs(target - value) < EnvelopeKindaSmall;
    }
};

double CurvePower(double fraction, double curve) noexcept {
    return platform::PlatformMath::Pow(fraction, curve);
}

double SegmentFrames(double seconds, double rate, double minimum) noexcept {
    double frames = seconds * rate;
    frames = frames < minimum ? minimum : frames;
    return frames > MaxSegmentFrames ? MaxSegmentFrames : platform::PlatformMath::Floor(frames);
}

// --- AD Envelope(Float·Audio) ---

struct AdState {
    int64 index = EnvelopeIdle;
    double attack = 0.0;
    double decay = 1.0;
    double attackCurve = 1.0;
    double decayCurve = 1.0;
    double start = 0.0;
    double current = 0.0;
    bool looping = false;
    bool hardReset = false;
    // Float 변형의 끝 trigger(블록 끝 = 다음 블록 frame 0)다.
    bool doneCarry = false;
    EnvelopeEase ease;
};

Result<void> DescribeAd(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsEnvelopeType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Trigger", SoundPinType::Trigger);
    layout.AddInput("Attack Time", SoundPinType::Time, SoundValue::Time(DefaultAttackSeconds));
    layout.AddInput("Decay Time", SoundPinType::Time, SoundValue::Time(DefaultAdDecaySeconds));
    layout.AddInput("Attack Curve", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Decay Curve", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Looping", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddInput("Hard Reset", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("On Trigger", SoundPinType::Trigger);
    layout.AddOutput("On Done", SoundPinType::Trigger);
    layout.AddOutput("Out Envelope", type);
    return Result<void>::Success();
}

usize AdStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(AdState);
}

void InitAd(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<AdState>(state);
}

void UpdateAdParams(AdState& ad, const SoundNodeContext& context, double rate) noexcept {
    ad.attack = SegmentFrames(context.TimeIn(1), rate, 0.0);
    // attack이 0이면 decay는 1 frame 이상이다(UE).
    ad.decay = SegmentFrames(context.TimeIn(2), rate, ad.attack > 0.0 ? 0.0 : 1.0);
    const auto attackCurve = static_cast<double>(context.FloatIn(3));
    const auto decayCurve = static_cast<double>(context.FloatIn(4));
    ad.attackCurve = attackCurve > EnvelopeKindaSmall ? attackCurve : EnvelopeKindaSmall;
    ad.decayCurve = decayCurve > EnvelopeKindaSmall ? decayCurve : EnvelopeKindaSmall;
    ad.looping = context.BoolIn(5);
    ad.hardReset = context.BoolIn(6);
}

// 지금 index의 목표 값이다(attack: start + (1 − start) × (i ÷ A)^c, decay: 1 − ((i − A) ÷ D)^c).
double AdTarget(const AdState& ad) noexcept {
    const auto index = static_cast<double>(ad.index);
    if (index < ad.attack) {
        return ad.start + (1.0 - ad.start) * CurvePower(index / ad.attack, ad.attackCurve);
    }

    return 1.0 - CurvePower((index - ad.attack) / ad.decay, ad.decayCurve);
}

void RenderAdAudio(AdState& ad, float* out, uint32 from, uint32 to, TriggerBuffer& done) noexcept {
    for (uint32 frame = from; frame < to; ++frame) {
        if (ad.index == EnvelopeIdle) {
            out[frame] = 0.0f;
            continue;
        }

        if (static_cast<double>(ad.index) >= ad.attack + ad.decay) {
            if (ad.looping) {
                // loop: 0부터 다시(이 frame도 쓴다 — UE는 쓰지 않는다).
                ad.start = 0.0;
                ad.index = 0;
                done.Add(frame);
            } else {
                // decay 끝 뒤 ease가 0에 닿으면 끝이다(UE).
                out[frame] = static_cast<float>(ad.ease.Next());
                ad.current = ad.ease.value;
                if (ad.ease.Done()) {
                    for (uint32 rest = frame; rest < to; ++rest) {
                        out[rest] = 0.0f;
                    }

                    ad.index = EnvelopeIdle;
                    ad.current = 0.0;
                    done.Add(frame);
                    return;
                }

                continue;
            }
        }

        ad.ease.target = AdTarget(ad);
        out[frame] = static_cast<float>(ad.ease.Next());
        ad.current = ad.ease.value;
        ++ad.index;
    }
}

// Float 변형: frame 0에서 시작하는 구간만 블록 값 하나를 낸다(UE).
void RenderAdFloat(AdState& ad, const SoundNodeContext& context, uint32 from) noexcept {
    if (from != 0) {
        return;
    }

    if (ad.index == EnvelopeIdle) {
        context.FloatOut(2) = 0.0f;
        return;
    }

    const auto index = static_cast<double>(ad.index);
    double value = 0.0;
    if (index < ad.attack) {
        if (ad.attack > 1.0) {
            value = AdTarget(ad);
            ++ad.index;
        } else {
            value = 1.0;
            ad.index = 1;
        }
    } else if (index < ad.attack + ad.decay) {
        value = AdTarget(ad);
        ++ad.index;
    } else {
        ad.doneCarry = true;
        if (ad.looping) {
            // loop: 다음 블록부터 다시(이 블록 값은 그대로 — UE).
            ad.index = 0;
            ad.start = 0.0;
            return;
        }

        ad.index = EnvelopeIdle;
        value = 0.0;
    }

    ad.current = value;
    context.FloatOut(2) = static_cast<float>(value);
}

void ExecuteAd(void* state, const SoundNodeContext& context) noexcept {
    AdState& ad = *static_cast<AdState*>(state);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    const bool audio = type == SoundPinType::Audio;
    const double rate = audio ? static_cast<double>(context.environment->mixRate)
                              : static_cast<double>(context.environment->mixRate) /
                                    static_cast<double>(context.frames);
    TriggerBuffer& onTrigger = context.TriggerOut(0);
    TriggerBuffer& onDone = context.TriggerOut(1);
    onTrigger.Clear();
    onDone.Clear();
    if (ad.doneCarry) {
        onDone.Add(0);
        ad.doneCarry = false;
    }

    ad.ease.factor = AdEaseFactor;
    UpdateAdParams(ad, context, rate);
    const auto render = [&](uint32 from, uint32 to) noexcept {
        if (audio) {
            RenderAdAudio(ad, context.AudioOut(2), from, to, onDone);
        } else {
            RenderAdFloat(ad, context, from);
        }
    };

    context.TriggerIn(0).ExecuteBlock(context.frames, render, [&](uint32 from, uint32 to) noexcept {
        UpdateAdParams(ad, context, rate);
        ad.index = 0;
        ad.start = ad.hardReset ? 0.0 : ad.current;
        ad.ease.value = ad.start;
        render(from, to);
        onTrigger.Add(from);
    });
}

// --- ADSR Envelope(Float·Audio) ---

struct AdsrState {
    int64 index = EnvelopeIdle;
    double attack = 1.0;
    double decay = 0.0;
    double sustain = 0.5;
    double release = 0.0;
    double attackCurve = 1.0;
    double decayCurve = 1.0;
    double releaseCurve = 1.0;
    double start = 0.0;
    double current = 0.0;
    double releaseStart = 0.0;
    bool releasing = false;
    bool hardReset = false;
    bool doneCarry = false;
    EnvelopeEase ease;
};

Result<void> DescribeAdsr(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsEnvelopeType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Trigger Attack", SoundPinType::Trigger);
    layout.AddInput("Trigger Release", SoundPinType::Trigger);
    layout.AddInput("Attack Time", SoundPinType::Time, SoundValue::Time(DefaultAttackSeconds));
    layout.AddInput("Decay Time", SoundPinType::Time, SoundValue::Time(DefaultAdsrDecaySeconds));
    layout.AddInput("Sustain Level", SoundPinType::Float, SoundValue::Float(DefaultSustainLevel));
    layout.AddInput("Release Time", SoundPinType::Time, SoundValue::Time(DefaultReleaseSeconds));
    layout.AddInput("Attack Curve", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Decay Curve", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Release Curve", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Hard Reset", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("On Attack Triggered", SoundPinType::Trigger);
    layout.AddOutput("On Decay Triggered", SoundPinType::Trigger);
    layout.AddOutput("On Sustain Triggered", SoundPinType::Trigger);
    layout.AddOutput("On Release Triggered", SoundPinType::Trigger);
    layout.AddOutput("On Done", SoundPinType::Trigger);
    layout.AddOutput("Out Envelope", type);
    return Result<void>::Success();
}

usize AdsrStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(AdsrState);
}

void InitAdsr(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<AdsrState>(state);
}

// attack trigger 때만 값을 다시 읽는다(UE).
void UpdateAdsrParams(AdsrState& adsr, const SoundNodeContext& context, double rate) noexcept {
    adsr.attack = SegmentFrames(context.TimeIn(2), rate, 1.0);
    adsr.decay = SegmentFrames(context.TimeIn(3), rate, 0.0);
    const auto sustain = static_cast<double>(context.FloatIn(4));
    adsr.sustain = sustain < 0.0 ? 0.0 : (sustain > 1.0 ? 1.0 : sustain);
    adsr.release = SegmentFrames(context.TimeIn(5), rate, 0.0);
    const auto curve = [](float value) noexcept {
        const auto curveValue = static_cast<double>(value);
        return curveValue > EnvelopeKindaSmall ? curveValue : EnvelopeKindaSmall;
    };
    adsr.attackCurve = curve(context.FloatIn(6));
    adsr.decayCurve = curve(context.FloatIn(7));
    adsr.releaseCurve = curve(context.FloatIn(8));
    adsr.hardReset = context.BoolIn(9);
}

// 다음 값 하나다(audio는 frame, float는 블록). 끝나면 done이 참이다. attack은 ease 없이(UE), 그
// 밖은 ease를 거친다.
double NextAdsrValue(AdsrState& adsr, uint32 frame, TriggerBuffer& onDecay,
                     TriggerBuffer& onSustain, bool& done) noexcept {
    done = false;
    if (adsr.index == EnvelopeIdle) {
        return 0.0;
    }

    // 이른 release는 release 구간으로 건너뛰고 지금 값에서 시작한다(UE).
    if (adsr.releasing && static_cast<double>(adsr.index) < adsr.attack + adsr.decay) {
        adsr.releaseStart = adsr.current;
        adsr.index = static_cast<int64>(adsr.attack + adsr.decay);
    }

    const auto index = static_cast<double>(adsr.index);
    if (index < adsr.attack) {
        const double value =
            adsr.start +
            (1.0 - adsr.start) * CurvePower((index + 1.0) / adsr.attack, adsr.attackCurve);
        ++adsr.index;
        if (static_cast<double>(adsr.index) >= adsr.attack) {
            onDecay.Add(frame);
            if (adsr.decay <= 0.0) {
                onSustain.Add(frame);
            }
        }

        adsr.ease.value = value;
        adsr.current = value;
        return value;
    }

    if (index < adsr.attack + adsr.decay) {
        adsr.ease.target =
            1.0 -
            (1.0 - adsr.sustain) * CurvePower((index - adsr.attack) / adsr.decay, adsr.decayCurve);
        ++adsr.index;
        if (static_cast<double>(adsr.index) >= adsr.attack + adsr.decay) {
            onSustain.Add(frame);
        }
    } else if (!adsr.releasing) {
        adsr.ease.target = adsr.sustain;
        adsr.releaseStart = adsr.ease.value;
    } else if (index < adsr.attack + adsr.decay + adsr.release) {
        const double fraction = (index - adsr.attack - adsr.decay) / adsr.release;
        adsr.ease.target = adsr.releaseStart * (1.0 - CurvePower(fraction, adsr.releaseCurve));
        ++adsr.index;
    } else {
        adsr.ease.target = 0.0;
        if (adsr.ease.Done()) {
            adsr.index = EnvelopeIdle;
            adsr.current = 0.0;
            done = true;
            return 0.0;
        }
    }

    adsr.current = adsr.ease.Next();
    return adsr.current;
}

void ExecuteAdsr(void* state, const SoundNodeContext& context) noexcept {
    AdsrState& adsr = *static_cast<AdsrState*>(state);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    const bool audio = type == SoundPinType::Audio;
    const double rate = audio ? static_cast<double>(context.environment->mixRate)
                              : static_cast<double>(context.environment->mixRate) /
                                    static_cast<double>(context.frames);
    TriggerBuffer& onAttack = context.TriggerOut(0);
    TriggerBuffer& onDecay = context.TriggerOut(1);
    TriggerBuffer& onSustain = context.TriggerOut(2);
    TriggerBuffer& onRelease = context.TriggerOut(3);
    TriggerBuffer& onDone = context.TriggerOut(4);
    // On Attack·On Release는 입력 trigger 그대로다(UE).
    onAttack = context.TriggerIn(0);
    onRelease = context.TriggerIn(1);
    onDecay.Clear();
    onSustain.Clear();
    onDone.Clear();
    if (adsr.doneCarry) {
        onDone.Add(0);
        adsr.doneCarry = false;
    }

    adsr.ease.factor = AdsrEaseFactor;
    const auto render = [&](uint32 from, uint32 to) noexcept {
        if (audio) {
            float* out = context.AudioOut(5);
            for (uint32 frame = from; frame < to; ++frame) {
                bool done = false;
                out[frame] =
                    static_cast<float>(NextAdsrValue(adsr, frame, onDecay, onSustain, done));
                if (done) {
                    for (uint32 rest = frame; rest < to; ++rest) {
                        out[rest] = 0.0f;
                    }

                    onDone.Add(frame);
                    return;
                }
            }

            return;
        }

        if (from == 0) {
            bool done = false;
            context.FloatOut(5) =
                static_cast<float>(NextAdsrValue(adsr, 0, onDecay, onSustain, done));
            adsr.doneCarry = adsr.doneCarry || done;
        }
    };

    // 두 trigger 목록을 frame 순서로 합친다. 같은 frame이면 돌고 있을 때 Release 먼저, 아니면
    // Attack 먼저다(UE FTriggerIterator).
    const TriggerBuffer& attacks = context.TriggerIn(0);
    const TriggerBuffer& releases = context.TriggerIn(1);
    uint32 nextAttack = 0;
    uint32 nextRelease = 0;
    uint32 cursor = 0;
    while (nextAttack < attacks.count || nextRelease < releases.count) {
        bool takeRelease = false;
        if (nextAttack >= attacks.count) {
            takeRelease = true;
        } else if (nextRelease < releases.count) {
            const uint32 attackFrame = attacks.frames[nextAttack];
            const uint32 releaseFrame = releases.frames[nextRelease];
            takeRelease = releaseFrame < attackFrame ||
                          (releaseFrame == attackFrame && adsr.index != EnvelopeIdle);
        }

        const uint32 frame =
            takeRelease ? releases.frames[nextRelease] : attacks.frames[nextAttack];
        // 빈 구간은 그리지 않는다(UE는 첫 trigger가 0이면 앞 구간을 부르지 않는다).
        if (frame > cursor) {
            render(cursor, frame);
        }

        cursor = frame;
        if (takeRelease) {
            adsr.releasing = true;
            ++nextRelease;
        } else {
            UpdateAdsrParams(adsr, context, rate);
            adsr.index = 0;
            adsr.start = adsr.hardReset ? 0.0 : adsr.current;
            adsr.ease.value = adsr.start;
            adsr.releasing = false;
            ++nextAttack;
        }
    }

    render(cursor, context.frames);
}

} // namespace

const SoundNodeType AdEnvelopeNode{
    "Sound.AdEnvelope", 1, &DescribeAd, &AdStateBytes, &InitAd, &ExecuteAd, &CopySoundNodeState};
const SoundNodeType AdsrEnvelopeNode{"Sound.AdsrEnvelope", 1,         &DescribeAdsr,
                                     &AdsrStateBytes,      &InitAdsr, &ExecuteAdsr,
                                     &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
