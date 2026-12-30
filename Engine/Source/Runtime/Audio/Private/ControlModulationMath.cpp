#include <Audio/ControlModulationMath.h>

#include <Core/Assert.h>
#include <Platform/PlatformMath.h>

namespace rocks::audio {

namespace {

using platform::PlatformMath;

constexpr double ControlTwoPi = 6.283185307179586;
constexpr double ControlPi = 3.141592653589793;
constexpr float ControlHalf = 0.5f;
// UE SMALL_NUMBER(분모 보호·로그 바닥)다.
constexpr float ControlSmallNumber = 1e-8f;
constexpr float ControlDecibelsPerDecade = 20.0f;
constexpr double ControlLnTen = 2.302585092994046;
// UE 엔진 대상 대체 매개변수다(AudioModulationSettings.cpp:44–73).
constexpr float EngineVolumeMinDb = -60.0f;
constexpr float EnginePitchRangeSemitones = 24.0f;
// LFO 펄스 폭 범위다(UE IOscBase::Update — 0.02–0.98).
constexpr float LfoMinPulseWidth = 0.02f;
constexpr float LfoMaxPulseWidth = 0.98f;
// RandomSampleHold 난수(SplitMix64)다.
constexpr uint64 SplitMixIncrement = 0x9E3779B97F4A7C15ull;
constexpr uint64 SplitMixMultiplyA = 0xBF58476D1CE4E5B9ull;
constexpr uint64 SplitMixMultiplyB = 0x94D049BB133111EBull;
constexpr uint32 SplitMixShiftA = 30;
constexpr uint32 SplitMixShiftB = 27;
constexpr uint32 SplitMixShiftC = 31;
// [0, 1) float로 바꿀 때 쓰는 위 24비트다.
constexpr uint32 RandomMantissaShift = 40;
constexpr float RandomMantissaScale = 1.0f / 16777216.0f;

float Lerp(float from, float to, float t) noexcept {
    return from + (to - from) * t;
}

float ClampTo(float value, float low, float high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

float Clamp01(float value) noexcept {
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}

float FrequencyMin(const ControlParameterValues& values) noexcept {
    return values.kind == ControlParameterKind::Frequency ? values.unitMin
                                                          : ControlMinFilterFrequency;
}

float FrequencyMax(const ControlParameterValues& values) noexcept {
    return values.kind == ControlParameterKind::Frequency ? values.unitMax
                                                          : ControlMaxFilterFrequency;
}

// UE GetLogFrequencyClamped(Dsp.h:334–356)를 정의역 [0, 1]로: 끝점은 범위 끝값, NaN은 min, 사이는
// 로그 구간 선형(ln min은 SMALL로 자른다).
float LogFrequency(float normalized, float minimum, float maximum) noexcept {
    if (PlatformMath::IsNaN(normalized) || normalized <= 0.0f) {
        return minimum;
    }

    if (normalized >= 1.0f) {
        return maximum;
    }

    const float lowLog = PlatformMath::Max(PlatformMath::Log(minimum), ControlSmallNumber);
    const float highLog = PlatformMath::Log(maximum);
    return PlatformMath::Exp(Lerp(lowLog, highLog, normalized));
}

// UE GetLinearFrequencyClamped(Dsp.h:359–380)의 역 — [0, 1]로 자른다.
float LinearFromFrequency(float frequency, float minimum, float maximum) noexcept {
    if (PlatformMath::IsNaN(frequency) || frequency <= minimum) {
        return 0.0f;
    }

    if (frequency >= maximum) {
        return 1.0f;
    }

    const float lowLog = PlatformMath::Max(PlatformMath::Log(minimum), ControlSmallNumber);
    const float highLog = PlatformMath::Log(maximum);
    const float span = highLog - lowLog;
    return span > 0.0f ? Clamp01((PlatformMath::Log(frequency) - lowLog) / span) : 0.0f;
}

float DecibelsFromLinear(float linear) noexcept {
    return ControlDecibelsPerDecade *
           static_cast<float>(PlatformMath::Log(static_cast<double>(linear)) / ControlLnTen);
}

float LinearFromDecibels(float decibels) noexcept {
    return static_cast<float>(
        PlatformMath::Exp(static_cast<double>(decibels) / ControlDecibelsPerDecade * ControlLnTen));
}

bool Finite(float value) noexcept {
    return PlatformMath::IsFinite(value);
}

uint64 NextRandom(uint64& state) noexcept {
    state += SplitMixIncrement;
    uint64 mixed = state;
    mixed = (mixed ^ (mixed >> SplitMixShiftA)) * SplitMixMultiplyA;
    mixed = (mixed ^ (mixed >> SplitMixShiftB)) * SplitMixMultiplyB;
    return mixed ^ (mixed >> SplitMixShiftC);
}

float RandomUnit(uint64& state) noexcept {
    return static_cast<float>(NextRandom(state) >> RandomMantissaShift) * RandomMantissaScale;
}

// 패턴의 한 글자 묶음 [..]이 c와 맞는지다. begin은 '[' 다음, end는 ']' 위치다.
bool BracketMatches(StringView pattern, usize begin, usize end, char c) noexcept {
    const char* text = pattern.Data();
    bool negate = false;
    if (begin < end && text[begin] == '!') {
        negate = true;
        ++begin;
    }

    bool found = false;
    for (usize index = begin; index < end; ++index) {
        if (index + 2 < end && text[index + 1] == '-') {
            const char low = text[index] < text[index + 2] ? text[index] : text[index + 2];
            const char high = text[index] < text[index + 2] ? text[index + 2] : text[index];
            found = found || (c >= low && c <= high);
            index += 2;
            continue;
        }

        found = found || text[index] == c;
    }

    return found != negate;
}

usize FindClose(StringView pattern, usize from, char close) noexcept {
    for (usize index = from; index < pattern.ByteCount(); ++index) {
        if (pattern.Data()[index] == close) {
            return index;
        }
    }

    return pattern.ByteCount();
}

bool MatchFrom(StringView pattern, usize patternAt, StringView address, usize addressAt) noexcept {
    const char* text = pattern.Data();
    while (patternAt < pattern.ByteCount()) {
        const char token = text[patternAt];
        if (token == '*') {
            // 연속 '*'는 하나로 본다. 남은 부분이 맞는 위치를 찾는다(되짚기).
            while (patternAt < pattern.ByteCount() && text[patternAt] == '*') {
                ++patternAt;
            }

            if (patternAt == pattern.ByteCount()) {
                return true;
            }

            for (usize at = addressAt; at <= address.ByteCount(); ++at) {
                if (MatchFrom(pattern, patternAt, address, at)) {
                    return true;
                }
            }

            return false;
        }

        if (token == '{') {
            const usize close = FindClose(pattern, patternAt + 1, '}');
            usize optionBegin = patternAt + 1;
            while (optionBegin <= close) {
                usize optionEnd = optionBegin;
                while (optionEnd < close && text[optionEnd] != ',') {
                    ++optionEnd;
                }

                const usize length = optionEnd - optionBegin;
                if (addressAt + length <= address.ByteCount()) {
                    bool same = true;
                    for (usize offset = 0; same && offset < length; ++offset) {
                        same = text[optionBegin + offset] == address.Data()[addressAt + offset];
                    }

                    if (same && MatchFrom(pattern, close + 1, address, addressAt + length)) {
                        return true;
                    }
                }

                optionBegin = optionEnd + 1;
            }

            return false;
        }

        if (addressAt >= address.ByteCount()) {
            return false;
        }

        const char c = address.Data()[addressAt];
        if (token == '[') {
            const usize close = FindClose(pattern, patternAt + 1, ']');
            if (!BracketMatches(pattern, patternAt + 1, close, c)) {
                return false;
            }

            patternAt = close + 1;
        } else {
            if (token != '?' && token != c) {
                return false;
            }

            ++patternAt;
        }

        ++addressAt;
    }

    return addressAt == address.ByteCount();
}

} // namespace

ControlParameterValues DefaultControlParameter(ControlParameterKind kind) noexcept {
    ControlParameterValues values;
    values.kind = kind;
    switch (kind) {
    case ControlParameterKind::Frequency:
        values.unitMin = ControlMinFilterFrequency;
        values.unitMax = ControlMaxFilterFrequency;
        break;
    case ControlParameterKind::HighPass:
    case ControlParameterKind::Additive:
        values.defaultNormalized = 0.0f;
        break;
    case ControlParameterKind::Bipolar:
        values.defaultNormalized = ControlHalf;
        break;
    default:
        break;
    }

    return values;
}

ControlParameterValues EngineDestinationParameter(ControlDestination destination) noexcept {
    switch (destination) {
    case ControlDestination::Volume: {
        ControlParameterValues values = DefaultControlParameter(ControlParameterKind::Volume);
        values.minVolumeDb = EngineVolumeMinDb;
        return values;
    }
    case ControlDestination::Pitch: {
        ControlParameterValues values = DefaultControlParameter(ControlParameterKind::Bipolar);
        values.unitRange = EnginePitchRangeSemitones;
        return values;
    }
    case ControlDestination::HighPass:
        return DefaultControlParameter(ControlParameterKind::HighPass);
    case ControlDestination::LowPass:
    default:
        return DefaultControlParameter(ControlParameterKind::LowPass);
    }
}

Result<void> ValidateControlParameter(const ControlParameterValues& values) noexcept {
    const bool finite = Finite(values.defaultNormalized) && Finite(values.unitMin) &&
                        Finite(values.unitMax) && Finite(values.unitRange) &&
                        Finite(values.minVolumeDb) && Finite(values.volumeLimitDb);
    if (!finite ||
        static_cast<uint32>(values.kind) > static_cast<uint32>(ControlParameterKind::Additive)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    switch (values.kind) {
    case ControlParameterKind::Frequency:
        if (!(values.unitMin > 0.0f && values.unitMin < values.unitMax)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        break;
    case ControlParameterKind::Additive:
        if (values.unitMin < 0.0f || values.unitMax < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        break;
    case ControlParameterKind::Bipolar:
        if (values.unitRange < ControlMinUnitRange) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        break;
    case ControlParameterKind::Volume:
        if (values.minVolumeDb > 0.0f || values.volumeLimitDb < values.minVolumeDb) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        break;
    default:
        break;
    }

    return Result<void>::Success();
}

float ControlNormalizedToUnit(const ControlParameterValues& values, float normalized) noexcept {
    switch (values.kind) {
    case ControlParameterKind::Scaled:
    case ControlParameterKind::Additive:
        return Lerp(values.unitMin, values.unitMax, normalized);
    case ControlParameterKind::Frequency:
    case ControlParameterKind::FilterFrequency:
    case ControlParameterKind::LowPass:
    case ControlParameterKind::HighPass:
        return LogFrequency(normalized, FrequencyMin(values), FrequencyMax(values));
    case ControlParameterKind::Bipolar:
        return values.unitRange * normalized - ControlHalf * values.unitRange;
    case ControlParameterKind::Volume: {
        const float decibels =
            normalized > 0.0f ? DecibelsFromLinear(normalized) : values.minVolumeDb;
        const float high = values.clampToNormalizedRange ? 0.0f : values.volumeLimitDb;
        return ClampTo(decibels, values.minVolumeDb, high);
    }
    case ControlParameterKind::Linear:
    default:
        return normalized;
    }
}

float ControlUnitToNormalized(const ControlParameterValues& values, float unit) noexcept {
    switch (values.kind) {
    case ControlParameterKind::Scaled:
    case ControlParameterKind::Additive:
        return (unit - values.unitMin) /
               PlatformMath::Max(ControlSmallNumber, values.unitMax - values.unitMin);
    case ControlParameterKind::Frequency:
    case ControlParameterKind::FilterFrequency:
    case ControlParameterKind::LowPass:
    case ControlParameterKind::HighPass:
        return LinearFromFrequency(unit, FrequencyMin(values), FrequencyMax(values));
    case ControlParameterKind::Bipolar:
        return ControlHalf + unit / PlatformMath::Max(values.unitRange, ControlSmallNumber);
    case ControlParameterKind::Volume: {
        const bool floor = unit < values.minVolumeDb ||
                           PlatformMath::Abs(unit - values.minVolumeDb) <= ControlSmallNumber;
        const float linear = floor ? 0.0f : LinearFromDecibels(unit);
        const float high =
            values.clampToNormalizedRange ? 1.0f : LinearFromDecibels(values.volumeLimitDb);
        return ClampTo(linear, 0.0f, high);
    }
    case ControlParameterKind::Linear:
    default:
        return unit;
    }
}

float MixControlValues(ControlParameterKind kind, float left, float right) noexcept {
    switch (kind) {
    case ControlParameterKind::LowPass:
        return PlatformMath::Min(left, right);
    case ControlParameterKind::HighPass:
        return PlatformMath::Max(left, right);
    case ControlParameterKind::Bipolar:
        return left + right - ControlHalf;
    case ControlParameterKind::Additive:
        return left + right;
    default:
        return left * right;
    }
}

void ControlMixValue::Reset(float start, float attack, float release) noexcept {
    target = start;
    value = start;
    attackSeconds = attack;
    releaseSeconds = release;
    lerpSeconds = -1.0f;
    lastTarget = -1.0f;
    rate = 0.0f;
    fade = ControlFade::Attack;
}

void ControlMixValue::SetFade(ControlFade next, float seconds) noexcept {
    // Override만 진행 중 동작을 다시 바꿀 수 있다(UE SetActiveFade —
    // SoundModulationValue.cpp:18–76).
    if (fade != ControlFade::Override && next == fade) {
        return;
    }

    fade = next;
    switch (fade) {
    case ControlFade::Attack:
        if (seconds > 0.0f) {
            attackSeconds = seconds;
        }

        lerpSeconds = attackSeconds;
        break;
    case ControlFade::Release:
        if (seconds > 0.0f) {
            releaseSeconds = seconds;
        }

        lerpSeconds = releaseSeconds;
        break;
    case ControlFade::Override:
    default:
        if (seconds > 0.0f || PlatformMath::Abs(seconds) <= ControlSmallNumber) {
            lerpSeconds = PlatformMath::Max(seconds, 0.0f);
        } else if (lerpSeconds < 0.0f) {
            lerpSeconds = PlatformMath::Max(attackSeconds, 0.0f);
        }

        break;
    }

    UpdateRate();
}

void ControlMixValue::SetCurrent(float next) noexcept {
    value = next;
}

float ControlMixValue::Current() const noexcept {
    // 보간 시간이 0 이하면 갱신 없이도 같은 프레임에 목표를 읽는다(UE GetCurrentValue).
    return lerpSeconds > 0.0f ? value : target;
}

void ControlMixValue::Update(double seconds) noexcept {
    if (PlatformMath::Abs(lastTarget - target) > ControlSmallNumber) {
        UpdateRate();
    }

    if (value < target) {
        value = PlatformMath::Min(static_cast<float>(value + rate * seconds), target);
    } else if (value > target) {
        value = PlatformMath::Max(static_cast<float>(value - rate * seconds), target);
    }
}

void ControlMixValue::UpdateRate() noexcept {
    // 보간 시간이 없으면 attack 시간이다(UE UpdateDelta — attack이 아니면 0).
    if (lerpSeconds < 0.0f) {
        lerpSeconds = fade == ControlFade::Attack ? attackSeconds : 0.0f;
    }

    if (lerpSeconds > 0.0f) {
        rate = PlatformMath::Abs(value - target) / lerpSeconds;
    } else {
        rate = 0.0f;
        value = target;
    }

    lastTarget = target;
}

Result<void> ValidateControlLfo(const ControlLfoSettings& settings) noexcept {
    const bool finite = Finite(settings.exponentialFactor) && Finite(settings.width) &&
                        Finite(settings.amplitude) && Finite(settings.frequency) &&
                        Finite(settings.offset) && Finite(settings.phase);
    if (!finite ||
        static_cast<uint32>(settings.shape) >
            static_cast<uint32>(ControlLfoShape::RandomSampleHold) ||
        settings.exponentialFactor < ControlSmallNumber || settings.width < 0.0f ||
        settings.width > 1.0f || settings.amplitude < 0.0f || settings.amplitude > 1.0f ||
        settings.frequency < 0.0f || settings.frequency > ControlLfoMaxFrequency ||
        settings.offset < 0.0f || settings.offset > 1.0f || settings.phase < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

void ResetControlLfo(ControlLfoState& state, uint64 seed) noexcept {
    state = ControlLfoState{};
    state.random = seed;
}

float StepControlLfo(const ControlLfoSettings& settings, ControlLfoState& state,
                     double seconds) noexcept {
    // dt·주파수가 0이면 진행하지 않는다(UE SoundModulationLFO.cpp:69–78 — 첫 값 1 유지).
    if (!(seconds > 0.0) || !(settings.frequency > 0.0f)) {
        return state.value;
    }

    // one-shot이 끝났으면 마지막 값을 유지한다(UE FLFO::Generate).
    if (!state.playing) {
        return state.value;
    }

    const double nyquist = ControlHalf / seconds;
    const double frequency = PlatformMath::Min(static_cast<double>(settings.frequency), nyquist);
    const double increment = frequency * seconds;
    if (state.phase >= 1.0) {
        state.phase -= 1.0;
    }

    const double offset = PlatformMath::Fmod(static_cast<double>(settings.phase), 1.0);
    const double p = PlatformMath::Fmod(state.phase + offset, 1.0);
    float shape = 0.0f;
    switch (settings.shape) {
    case ControlLfoShape::Sine:
        shape = static_cast<float>(ControlHalf * PlatformMath::Sin(ControlTwoPi * p) + ControlHalf);
        break;
    case ControlLfoShape::UpSaw:
        shape = static_cast<float>(p);
        break;
    case ControlLfoShape::DownSaw:
        shape = static_cast<float>(1.0 - p);
        break;
    case ControlLfoShape::Square: {
        const float width = ClampTo(settings.width, LfoMinPulseWidth, LfoMaxPulseWidth);
        shape = static_cast<float>(p) > width ? 0.0f : 1.0f;
        break;
    }
    case ControlLfoShape::Triangle:
        shape = static_cast<float>(1.0 - PlatformMath::Abs(2.0 * p - 1.0));
        break;
    case ControlLfoShape::Exponential:
        shape = static_cast<float>(
            PlatformMath::Pow(p, static_cast<double>(PlatformMath::Max(settings.exponentialFactor,
                                                                       ControlSmallNumber))));
        break;
    case ControlLfoShape::RandomSampleHold:
    default:
        // 1/frequency초마다(첫 걸음 포함) 새 값을 뽑는다(UE는 걸음 수로 센다 — 07장).
        state.sinceRandom += seconds;
        if (!state.randomDrawn || state.sinceRandom >= 1.0 / frequency) {
            state.randomValue = RandomUnit(state.random);
            // 남은 시간을 이어 간다(평균 주기가 1/frequency — 걸음 길이만큼 늘어지지 않게).
            state.sinceRandom =
                state.randomDrawn ? PlatformMath::Fmod(state.sinceRandom, 1.0 / frequency) : 0.0;
            state.randomDrawn = true;
        }

        shape = state.randomValue;
        break;
    }

    state.value = shape * settings.amplitude + settings.offset;
    state.loopCount += increment;
    state.phase += increment;
    if (state.phase >= 1.0) {
        state.phase -= 1.0;
    }

    if (!settings.looping && state.loopCount >= 1.0) {
        state.playing = false;
    }

    return state.value;
}

Result<void> ValidateControlAd(const ControlAdSettings& settings) noexcept {
    if (!Finite(settings.attackSeconds) || !Finite(settings.decaySeconds) ||
        !Finite(settings.attackCurve) || !Finite(settings.decayCurve) ||
        settings.attackSeconds < 0.0f || settings.decaySeconds < 0.0f ||
        !(settings.attackCurve > 0.0f) || !(settings.decayCurve > 0.0f) ||
        (settings.looping && !(settings.attackSeconds + settings.decaySeconds > 0.0f))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

float StepControlAd(const ControlAdSettings& settings, ControlAdState& state,
                    double seconds) noexcept {
    if (state.ended) {
        return state.value;
    }

    // 지금 시각의 값을 낸 뒤 시각을 민다(UE FEnvelope — 한 걸음에 한 표본, Envelope.cpp:533–577).
    const double attack = settings.attackSeconds;
    const double total = attack + static_cast<double>(settings.decaySeconds);
    if (state.seconds >= total) {
        if (!settings.looping || !(total > 0.0)) {
            state.ended = true;
            state.value = 0.0f;
            return state.value;
        }

        state.seconds = PlatformMath::Fmod(state.seconds, total);
    }

    if (state.seconds < attack) {
        state.value = static_cast<float>(
            PlatformMath::Pow(state.seconds / attack, static_cast<double>(settings.attackCurve)));
    } else {
        const double decay = settings.decaySeconds;
        state.value =
            static_cast<float>(1.0 - PlatformMath::Pow((state.seconds - attack) / decay,
                                                       static_cast<double>(settings.decayCurve)));
    }

    state.seconds += seconds > 0.0 ? seconds : 0.0;
    return state.value;
}

float ApplyControlCurve(ControlCurveKind kind, float scalar, float x) noexcept {
    // Custom은 호출자가 평탄화 곡선으로 평가한다(여기로 오면 계약 위반 — 조용히 선형으로 대신하지
    // 않는다).
    ROCKS_ASSERT(kind != ControlCurveKind::Custom);
    const double value = x;
    const double b = scalar;
    switch (kind) {
    case ControlCurveKind::LinearInverse:
        return 1.0f - x;
    case ControlCurveKind::Exp:
        return static_cast<float>(value * PlatformMath::Exp(b * (value - 1.0) * ControlLnTen));
    case ControlCurveKind::ExpInverse:
        return static_cast<float>((value - 1.0) * PlatformMath::Exp(-b * value * ControlLnTen) +
                                  1.0);
    case ControlCurveKind::Log:
        // x ≤ 0은 유한하지 않다(호출자가 건너뛴다 — 3.53.3절).
        return static_cast<float>(b * PlatformMath::Log(value) / ControlLnTen + 1.0);
    case ControlCurveKind::Sin:
        return static_cast<float>(PlatformMath::Sin(ControlPi * value * ControlHalf));
    case ControlCurveKind::SCurve:
        return static_cast<float>(
            ControlHalf * PlatformMath::Sin(ControlPi * value - ControlPi * ControlHalf) +
            ControlHalf);
    case ControlCurveKind::SinFull:
        return static_cast<float>(ControlHalf * PlatformMath::Sin(ControlTwoPi * value) +
                                  ControlHalf);
    case ControlCurveKind::Linear:
    case ControlCurveKind::Custom:
    default:
        return x;
    }
}

bool IsValidControlAddressPattern(StringView pattern) noexcept {
    bool inBracket = false;
    bool inBrace = false;
    usize groupStart = 0;
    for (usize index = 0; index < pattern.ByteCount(); ++index) {
        const char c = pattern.Data()[index];
        if (c == '/' || c == ' ' || c == '#') {
            return false;
        }

        if (c == '[' || c == '{') {
            if (inBracket || inBrace) {
                return false;
            }

            inBracket = c == '[';
            inBrace = c == '{';
            groupStart = index;
        } else if (c == ']' || c == '}') {
            if ((c == ']' && !inBracket) || (c == '}' && !inBrace) || index == groupStart + 1) {
                return false;
            }

            inBracket = false;
            inBrace = false;
        } else if (c == ',' && !inBrace) {
            return false;
        } else if ((c == '*' || c == '?') && (inBracket || inBrace)) {
            return false;
        }
    }

    return !inBracket && !inBrace;
}

bool MatchControlAddress(StringView pattern, StringView address) noexcept {
    if (pattern.IsEmpty()) {
        return true;
    }

    if (!IsValidControlAddressPattern(pattern)) {
        return false;
    }

    return MatchFrom(pattern, 0, address, 0);
}

} // namespace rocks::audio
