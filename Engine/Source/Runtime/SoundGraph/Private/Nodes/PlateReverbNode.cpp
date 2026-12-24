#include "SoundNodeList.h"

#include <Audio/AudioBuffer.h>
#include <Audio/PlateReverb.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

// Plate Reverb 노드다(Docs/Design/AudioSystem 3.57.42절 f6e2 — UE MetasoundPlateReverbNode·
// FLateReflectionsFast). Audio PlateReverb의 late만 쓰고(early 끔), 설정 일곱을 그대로 받는다.
// 입력 (L + R)·0.5·wet(블록 안 선형)을 모노로 넣고, 출력 = late + dry·같은 쪽 입력이다.
namespace rocks::soundgraph::nodes {

namespace {

// late pre-delay 상한(ms — UE FLateReflectionsFast)과 early(쓰지 않음 — 0)다.
constexpr audio::PlateReverbLimits PlateNodeLimits{0.0f, 2000.0f};
constexpr float PlateInputHalf = 0.5f;

// 입력 핀 번호다.
constexpr uint32 PlateBypassPin = 0;
constexpr uint32 PlateLeftPin = 1;
constexpr uint32 PlateRightPin = 2;
constexpr uint32 PlateDryPin = 3;
constexpr uint32 PlateWetPin = 4;
constexpr uint32 PlateDelayPin = 5;
constexpr uint32 PlateGainPin = 6;
constexpr uint32 PlateBandwidthPin = 7;
constexpr uint32 PlateDiffusionPin = 8;
constexpr uint32 PlateDampeningPin = 9;
constexpr uint32 PlateDecayPin = 10;
constexpr uint32 PlateDensityPin = 11;

// 노드 자원: 지연선 메모리(allocator 소유)와 그 위의 리버브다.
struct PlateReverbResource {
    PlateReverbResource(Allocator& owner, float* lines, uint32 rate,
                        const audio::PlateReverbSettings& settings) noexcept
        : allocator(&owner), memory(lines), reverb(lines, rate, settings, PlateNodeLimits) {
    }

    ~PlateReverbResource() noexcept {
        (void)allocator->Deallocate(memory);
    }

    PlateReverbResource(const PlateReverbResource&) = delete;
    PlateReverbResource& operator=(const PlateReverbResource&) = delete;

    Allocator* allocator;
    float* memory;
    audio::PlateReverb reverb;
};

struct PlateReverbState {
    audio::PlateReverb* reverb = nullptr;
    // UE는 bypass 표지를 초기화하지 않는다 — 꺼짐으로 시작한다.
    bool bypassed = false;
    // 앞 블록 wet(처음은 −1 — 첫 블록은 고정 배율, UE).
    float lastWet = -1.0f;
    float work[SoundGraphBlockFrames] = {};
};

audio::PlateReverbSettings PlateNodeSettings(const audio::LateReflectionSettings& late) noexcept {
    audio::PlateReverbSettings settings;
    settings.enableEarly = false;
    settings.enableLate = true;
    settings.late = audio::ClampLateReflectionSettings(late);
    return settings;
}

Result<void> DescribePlateReverb(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    const audio::LateReflectionSettings defaults;
    layout.AddInput("Bypass", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddInput("In Left", SoundPinType::Audio);
    layout.AddInput("In Right", SoundPinType::Audio);
    layout.AddInput("Dry Level", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Wet Level", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Delay (ms)", SoundPinType::Float, SoundValue::Float(defaults.lateDelayMs));
    layout.AddInput("Gain (dB)", SoundPinType::Float, SoundValue::Float(defaults.lateGainDb));
    layout.AddInput("Bandwidth", SoundPinType::Float, SoundValue::Float(defaults.bandwidth));
    layout.AddInput("Diffusion", SoundPinType::Float, SoundValue::Float(defaults.diffusion));
    layout.AddInput("Dampening", SoundPinType::Float, SoundValue::Float(defaults.dampening));
    layout.AddInput("Decay", SoundPinType::Float, SoundValue::Float(defaults.decay));
    layout.AddInput("Density", SoundPinType::Float, SoundValue::Float(defaults.density));
    layout.AddOutput("Out Left", SoundPinType::Audio);
    layout.AddOutput("Out Right", SoundPinType::Audio);
    return Result<void>::Success();
}

usize PlateReverbStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(PlateReverbState);
}

usize PlateReverbResourceBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(PlateReverbResource);
}

Result<void> CreatePlateReverbResource(void* resource, const SoundNodeSettings&,
                                       const SoundNodeEnvironment& environment,
                                       Allocator& allocator) noexcept {
    const usize floats = audio::PlateReverb::FloatsFor(environment.mixRate, PlateNodeLimits);
    auto memory = allocator.Allocate(floats * sizeof(float), audio::AudioBufferAlignment);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    (void)ConstructAt<PlateReverbResource>(resource, allocator, static_cast<float*>(memory.Value()),
                                           environment.mixRate,
                                           PlateNodeSettings(audio::LateReflectionSettings{}));
    return Result<void>::Success();
}

void DestroyPlateReverbResource(void* resource) noexcept {
    static_cast<PlateReverbResource*>(resource)->~PlateReverbResource();
}

void InitPlateReverb(void* state, const SoundNodeSettings&,
                     const SoundNodeEnvironment& environment) noexcept {
    // 리버브는 노드 자원이다(인스턴스가 늘 만든다 — 없으면 계약 위반).
    ROCKS_ASSERT(environment.resource != nullptr);
    PlateReverbState& plate = *ConstructAt<PlateReverbState>(state);
    plate.reverb = &static_cast<PlateReverbResource*>(environment.resource)->reverb;
    plate.reverb->Flush();
}

bool SameLateSettings(const audio::LateReflectionSettings& a,
                      const audio::LateReflectionSettings& b) noexcept {
    return a.lateDelayMs == b.lateDelayMs && a.lateGainDb == b.lateGainDb &&
           a.bandwidth == b.bandwidth && a.diffusion == b.diffusion && a.dampening == b.dampening &&
           a.decay == b.decay && a.density == b.density;
}

float ClampPlateLevel(float value) noexcept {
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}

void ExecutePlateReverb(void* state, const SoundNodeContext& context) noexcept {
    PlateReverbState& plate = *static_cast<PlateReverbState*>(state);
    audio::PlateReverb& reverb = *plate.reverb;
    const float* inLeft = context.AudioIn(PlateLeftPin);
    const float* inRight = context.AudioIn(PlateRightPin);
    float* outLeft = context.AudioOut(0);
    float* outRight = context.AudioOut(1);
    const usize bytes = static_cast<usize>(context.frames) * sizeof(float);
    // Bypass가 켜지는 블록에 리버브를 비우고 입력을 그대로 낸다(UE).
    const bool bypass = context.BoolIn(PlateBypassPin);
    if (bypass != plate.bypassed) {
        if (bypass) {
            reverb.Flush();
        }

        plate.bypassed = bypass;
    }

    if (bypass) {
        platform::MemoryCopy(outLeft, inLeft, bytes);
        platform::MemoryCopy(outRight, inRight, bytes);
        return;
    }

    // wet은 리버브 입력에 블록 안 선형으로(앞 wet → 지금 wet, 끝 값은 다음 블록 — UE ArrayFade).
    const float wet = ClampPlateLevel(context.FloatIn(PlateWetPin));
    const bool ramp = plate.lastWet >= 0.0f && wet != plate.lastWet;
    const float from = (ramp ? plate.lastWet : wet) * PlateInputHalf;
    const float step =
        ramp ? (wet - plate.lastWet) * PlateInputHalf / static_cast<float>(context.frames) : 0.0f;
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        plate.work[frame] =
            (inLeft[frame] + inRight[frame]) * (from + step * static_cast<float>(frame));
    }

    plate.lastWet = wet;
    audio::LateReflectionSettings late;
    late.lateDelayMs = context.FloatIn(PlateDelayPin);
    late.lateGainDb = context.FloatIn(PlateGainPin);
    late.bandwidth = context.FloatIn(PlateBandwidthPin);
    late.diffusion = context.FloatIn(PlateDiffusionPin);
    late.dampening = context.FloatIn(PlateDampeningPin);
    late.decay = context.FloatIn(PlateDecayPin);
    late.density = context.FloatIn(PlateDensityPin);
    const audio::PlateReverbSettings settings = PlateNodeSettings(late);
    if (!SameLateSettings(settings.late, reverb.Settings().late)) {
        reverb.SetSettings(settings);
    }

    reverb.Process(plate.work, nullptr, context.frames, outLeft, outRight);
    const float dry = ClampPlateLevel(context.FloatIn(PlateDryPin));
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        outLeft[frame] += dry * inLeft[frame];
        outRight[frame] += dry * inRight[frame];
    }
}

void CarryPlateReverb(SoundNodeCarry& carry) noexcept {
    audio::PlateReverb* reverb = carry.To<PlateReverbState>().reverb;
    carry.CopyState();
    carry.To<PlateReverbState>().reverb = reverb;
    if (reverb != nullptr && carry.From<PlateReverbState>().reverb != nullptr) {
        reverb->CopyStateFrom(*carry.From<PlateReverbState>().reverb);
    }
}

} // namespace

const SoundNodeType PlateReverbNode{"Sound.PlateReverb",
                                    1,
                                    &DescribePlateReverb,
                                    &PlateReverbStateBytes,
                                    &InitPlateReverb,
                                    &ExecutePlateReverb,
                                    &CarryPlateReverb,
                                    nullptr,
                                    nullptr,
                                    &PlateReverbResourceBytes,
                                    &CreatePlateReverbResource,
                                    &DestroyPlateReverbResource};

} // namespace rocks::soundgraph::nodes
