#include "AudioMixerInternal.h"

#include <Audio/AudioMixer.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>

// 믹서 버스 graph·plan·voice 라우팅이다(Docs/Design/AudioSystem 3.45절, UE FMixerSubmix·
// FMixerSourceSubmixOutputBuffer 대응). 제어 쪽(버스 칸·plan 게시·라우팅 출판)과 RT 쪽(plan
// 채택·send 혼합·버스 처리)이 함께 있다. 스레드 경계는 AudioMixer.h 머리 주석과 같다.
namespace rocks::audio {

namespace {

// plan word의 버퍼 색인 mask다.
constexpr uint64 BusPlanBufferMask = (uint64{1} << mixer_internal::PlanWordBufferBits) - 1;

// 버스 출력이 무음인지다(모든 표본 |y| ≤ 1e−8 — UE IsAudioBufferSilent, 3.47.6절).
bool IsBusOutputSilent(const PlanarView& view) noexcept {
    for (uint32 channel = 0; channel < view.channelCount; ++channel) {
        const float* samples = view.channels[channel];
        for (uint32 frame = 0; frame < view.frameCount; ++frame) {
            if (math::Abs(samples[frame]) > BusSilenceThreshold) {
                return false;
            }
        }
    }

    return true;
}

// plan 게시 scratch에서 links에 없는 칸이다.
constexpr uint32 BusNoLink = NumericLimits<uint32>::Max();

// 라우팅 send word의 표지 bit다(단계·LPF·HPF).
constexpr uint32 RouteFlagPre = 1u << 0;
constexpr uint32 RouteFlagLowPass = 1u << 1;
constexpr uint32 RouteFlagHighPass = 1u << 2;
// 신호 send flag word: 아래 8비트는 지점, 그 위는 필터 flag다(3.54.3절).
constexpr uint32 RouteSignalStageMask = 0xFFu;
constexpr uint32 RouteFlagSignalLowPass = 1u << 8;
constexpr uint32 RouteFlagSignalHighPass = 1u << 9;

// 라우팅 seqlock 머리 word 색인이다.
enum RouteHeaderWord : uint32 {
    RouteHeaderGeneration,
    RouteHeaderSequenceLow,
    RouteHeaderSequenceHigh,
    RouteHeaderSendCount,
    RouteHeaderWordCount
};

// 라우팅 seqlock send 칸 안 word 색인이다.
enum RouteSendWord : uint32 {
    RouteSendBusIndex,
    RouteSendBusGeneration,
    RouteSendLevel,
    RouteSendFlags,
    RouteSendLowPass,
    RouteSendHighPass,
    RouteSendWordCount
};

// 버스 seqlock word 색인이다.
enum BusSeqlockWord : uint32 {
    BusSeqlockGeneration,
    BusSeqlockOutput,
    BusSeqlockWet,
    BusSeqlockDry,
    BusSeqlockRampFrames,
    BusSeqlockWordCount
};

bool IsValidBusGain(float gain) noexcept {
    return math::IsFinite(gain) && gain >= 0.0f && gain <= MaxBusGain;
}

bool IsValidBusParams(const AudioBusParams& params) noexcept {
    return IsValidBusGain(params.outputGain) && IsValidBusGain(params.wetGain) &&
           IsValidBusGain(params.dryGain);
}

bool IsValidSendCutoff(float hz) noexcept {
    return math::IsFinite(hz) && hz >= MinSendFilterHz && hz <= MaxSendFilterHz;
}

bool SameBus(AudioBusHandle a, AudioBusHandle b) noexcept {
    return a.index == b.index && a.generation == b.generation;
}

} // namespace

using mixer_internal::BitsFloat;
using mixer_internal::ClampCounted;
using mixer_internal::CopyView;
using mixer_internal::FloatBits;
using mixer_internal::HighWordShift;
using mixer_internal::LowWordMask;
using mixer_internal::NextGeneration;
using mixer_internal::PlanBufferCount;
using mixer_internal::PlanWordBufferBits;
using mixer_internal::SeqlockWritingBit;
using mixer_internal::WithChannels;
using platform::AtomicLoad;
using platform::AtomicStore;
using platform::AtomicThreadFence;
using platform::MemoryOrder;

static_assert(PlanBufferCount <= BusPlanBufferMask + 1,
              "Plan word buffer bits must index every plan buffer");

AudioVoiceRoute AudioMixer::MasterRoute() noexcept {
    AudioVoiceRoute route;
    route.sendCount = 1;
    route.sends[0].bus = MasterBus();
    return route;
}

// --- 제어 쪽: 라우팅 ---

Result<void> AudioMixer::ValidateRoute(const AudioVoiceRoute& route) const noexcept {
    if (route.sendCount > MaxVoiceSends) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto signal = ValidateSignalSends(route); !signal) {
        return signal;
    }

    for (uint32 index = 0; index < route.sendCount; ++index) {
        const AudioVoiceSend& send = route.sends[index];
        // 가장 최근에 게시한 plan에 있는 버스만 받는다(3.45.4절 — RT가 낡은 send를 보지 않게).
        if (send.bus.index >= controlBuses_.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const ControlBus& bus = controlBuses_[send.bus.index];
        const bool validStage =
            static_cast<uint32>(send.stage) <= static_cast<uint32>(AudioSendStage::PreAttenuation);
        if (!bus.acquired || !bus.inLatestPlan || bus.generation != send.bus.generation ||
            !math::IsFinite(send.level) || send.level < 0.0f || send.level > MaxVoiceGain ||
            !validStage || (send.lowPassEnabled && !IsValidSendCutoff(send.lowPassCutoffHz)) ||
            (send.highPassEnabled && !IsValidSendCutoff(send.highPassCutoffHz))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (route.sends[earlier].bus.index == send.bus.index) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AudioMixer::PublishRoute(AudioVoiceHandle voice,
                                      const AudioVoiceRoute& route) noexcept {
    if (auto checked = CheckCommandTarget(voice); !checked) {
        return checked;
    }

    if (auto validated = ValidateRoute(route); !validated) {
        return validated;
    }

    WriteRouteSeqlock(voice, route);
    return Result<void>::Success();
}

void AudioMixer::WriteRouteSeqlock(AudioVoiceHandle voice, const AudioVoiceRoute& route) noexcept {
    static_assert(RouteHeaderWords == RouteHeaderWordCount,
                  "Route seqlock header must match the RouteHeaderWord layout");
    static_assert(RouteSendWords == RouteSendWordCount,
                  "Route seqlock send entries must match the RouteSendWord layout");
    // seqlock 쓰기: version을 홀수로 → release fence → 내용 → version을 짝수로(release).
    SharedVoice& shared = sharedVoices_[voice.index];
    const uint64 sequence = ++nextSequence_;
    uint32 words[RouteWords] = {};
    words[RouteHeaderGeneration] = voice.generation;
    words[RouteHeaderSequenceLow] = static_cast<uint32>(sequence & LowWordMask);
    words[RouteHeaderSequenceHigh] = static_cast<uint32>(sequence >> HighWordShift);
    words[RouteHeaderSendCount] = route.sendCount;
    for (uint32 index = 0; index < route.sendCount; ++index) {
        const AudioVoiceSend& send = route.sends[index];
        uint32* entry = words + RouteHeaderWords + index * RouteSendWords;
        entry[RouteSendBusIndex] = send.bus.index;
        entry[RouteSendBusGeneration] = send.bus.generation;
        entry[RouteSendLevel] = FloatBits(send.level);
        entry[RouteSendFlags] = (send.stage == AudioSendStage::PreAttenuation ? RouteFlagPre : 0u) |
                                (send.lowPassEnabled ? RouteFlagLowPass : 0u) |
                                (send.highPassEnabled ? RouteFlagHighPass : 0u);
        entry[RouteSendLowPass] = FloatBits(send.lowPassCutoffHz);
        entry[RouteSendHighPass] = FloatBits(send.highPassCutoffHz);
    }

    // 신호 send(3.54.3절): 수 한 word, 칸마다 버스 색인·generation·level·지점|필터 flag·LPF·HPF.
    words[RouteSignalBase] = route.signalSendCount;
    for (uint32 index = 0; index < route.signalSendCount; ++index) {
        const AudioSignalSend& send = route.signalSends[index];
        uint32* entry = words + RouteSignalBase + 1 + index * RouteSignalWords;
        entry[0] = send.bus.index;
        entry[1] = send.bus.generation;
        entry[2] = FloatBits(send.level);
        entry[3] = static_cast<uint32>(send.stage) |
                   (send.lowPassEnabled ? RouteFlagSignalLowPass : 0u) |
                   (send.highPassEnabled ? RouteFlagSignalHighPass : 0u);
        entry[4] = FloatBits(send.lowPassCutoffHz);
        entry[5] = FloatBits(send.highPassCutoffHz);
    }

    const uint32 version = AtomicLoad<MemoryOrder::Relaxed>(&shared.routeVersion);
    AtomicStore<MemoryOrder::Relaxed>(&shared.routeVersion, version + 1);
    AtomicThreadFence<MemoryOrder::Release>();
    for (uint32 word = 0; word < RouteWords; ++word) {
        AtomicStore<MemoryOrder::Relaxed>(&shared.routeContents[word], words[word]);
    }

    AtomicStore<MemoryOrder::Release>(&shared.routeVersion, version + 2);
}

// --- 제어 쪽: 버스 칸·plan ---

Result<AudioBusHandle> AudioMixer::AcquireBus() noexcept {
    for (uint32 index = MasterBusIndex + 1; index < controlBuses_.Size(); ++index) {
        ControlBus& bus = controlBuses_[index];
        if (!bus.acquired) {
            bus.acquired = true;
            bus.inLatestPlan = false;
            bus.removedAtSerial = 0;
            return Result<AudioBusHandle>::Success(AudioBusHandle{index, bus.generation});
        }
    }

    return Result<AudioBusHandle>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> AudioMixer::ReleaseBus(AudioBusHandle bus) noexcept {
    if (bus.index == MasterBusIndex) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bus.index >= controlBuses_.Size() || !controlBuses_[bus.index].acquired ||
        controlBuses_[bus.index].generation != bus.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // RT가 이 칸이 든 plan을 아직 쓸 수 있으면 놓지 않는다(3.45.4절 해제).
    ControlBus& slot = controlBuses_[bus.index];
    if (slot.inLatestPlan ||
        (slot.removedAtSerial != 0 && AdoptedPlanSerial() < slot.removedAtSerial)) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    slot.acquired = false;
    slot.inLatestPlan = false;
    slot.removedAtSerial = 0;
    slot.generation = NextGeneration(slot.generation);
    return Result<void>::Success();
}

Result<void> AudioMixer::PublishBusParams(AudioBusHandle bus,
                                          const AudioBusParams& params) noexcept {
    if (bus.index >= controlBuses_.Size() || !controlBuses_[bus.index].acquired ||
        controlBuses_[bus.index].generation != bus.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!IsValidBusParams(params)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    static_assert(BusSeqlockWords == BusSeqlockWordCount,
                  "Bus seqlock contents must match the BusSeqlockWord layout");
    SharedBus& shared = sharedBuses_[bus.index];
    const uint32 words[BusSeqlockWords] = {bus.generation, FloatBits(params.outputGain),
                                           FloatBits(params.wetGain), FloatBits(params.dryGain),
                                           params.rampFrames};
    const uint32 version = AtomicLoad<MemoryOrder::Relaxed>(&shared.version);
    AtomicStore<MemoryOrder::Relaxed>(&shared.version, version + 1);
    AtomicThreadFence<MemoryOrder::Release>();
    for (uint32 word = 0; word < BusSeqlockWords; ++word) {
        AtomicStore<MemoryOrder::Relaxed>(&shared.contents[word], words[word]);
    }

    AtomicStore<MemoryOrder::Release>(&shared.version, version + 2);
    return Result<void>::Success();
}

uint64 AudioMixer::AdoptedPlanSerial() const noexcept {
    return AtomicLoad<MemoryOrder::Acquire>(&adoptedPlanSerial_);
}

Result<void> AudioMixer::PublishBusPlan(Span<const AudioBusLink> links,
                                        const AudioBusEffects& masterEffects) noexcept {
    const uint32 slots = static_cast<uint32>(controlBuses_.Size());
    if (links.Size() >= slots) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 칸 검사와 칸 → links 색인.
    for (uint32 slot = 0; slot < slots; ++slot) {
        planLinkOf_[slot] = BusNoLink;
    }

    for (uint32 index = 0; index < links.Size(); ++index) {
        const AudioBusLink& link = links[index];
        if (link.bus.index == MasterBusIndex || link.bus.index >= slots ||
            planLinkOf_[link.bus.index] != BusNoLink || !IsValidBusParams(link.initialParams)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 잡지 않은 칸과 이전 generation은 PublishBusParams·ReleaseBus처럼 StaleHandle이다.
        if (!controlBuses_[link.bus.index].acquired ||
            controlBuses_[link.bus.index].generation != link.bus.generation) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        planLinkOf_[link.bus.index] = index;
    }

    // 부모 검사(Master까지 단계 수가 links 수를 넘으면 순환이다 — SortPlan이 부모 칸을 안전하게
    // 읽게 먼저 본다).
    const uint32 count = static_cast<uint32>(links.Size());
    for (uint32 index = 0; index < count; ++index) {
        uint32 depth = 0;
        AudioBusHandle parent = links[index].parent;
        while (!SameBus(parent, MasterBus())) {
            if (parent.index >= slots || planLinkOf_[parent.index] == BusNoLink ||
                links[planLinkOf_[parent.index]].bus.generation != parent.generation ||
                depth >= count) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            parent = links[planLinkOf_[parent.index]].parent;
            ++depth;
        }
    }

    // 버스 형식 검사(3.55.3절 — 앰비소닉 버스의 효과·key·스피커 버스의 앰비소닉 부모).
    if (auto formats = ValidatePlanFormats(links, masterEffects); !formats) {
        return formats;
    }

    // 효과 검사(3.47.6절)와 처리 순서(자식 → 부모·key 버스 → 사용 버스 위상 정렬). 순서는 아래에서
    // 고른 plan 버퍼에 쓴다(실패는 버퍼를 건드리기 전이다 — 순서 scratch는 planOrder_다).
    if (auto effects = ValidatePlanEffects(links, masterEffects); !effects) {
        return effects;
    }

    auto sorted = SortPlan(links, masterEffects, planOrder_.Data());
    if (!sorted) {
        return Result<void>::Failure(sorted.Error());
    }

    // 미채택 plan 수와 빈 버퍼(RT가 채택한 것보다 오래된 일련번호).
    const uint64 adopted = AdoptedPlanSerial();
    uint32 pending = 0;
    uint32 freeBuffer = PlanBufferCount;
    for (uint32 buffer = 0; buffer < PlanBufferCount; ++buffer) {
        if (plans_[buffer].serial > adopted) {
            ++pending;
        } else if (plans_[buffer].serial < adopted && freeBuffer == PlanBufferCount) {
            freeBuffer = buffer;
        }
    }

    if (pending >= MaxPendingPlans) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ROCKS_ASSERT(freeBuffer != PlanBufferCount);
    BusPlan& plan = plans_[freeBuffer];
    for (uint32 slot = 0; slot < slots; ++slot) {
        plan.generation[slot] = 0;
    }

    plan.generation[MasterBusIndex] = MasterBusGeneration;
    plan.format[MasterBusIndex] = static_cast<uint8>(AudioBusFormat::Speakers);
    plan.ambisonicCount = 0;
    for (const AudioBusLink& link : links) {
        plan.generation[link.bus.index] = link.bus.generation;
        plan.parent[link.bus.index] = link.parent.index;
        plan.initial[link.bus.index] = link.initialParams;
        plan.format[link.bus.index] = static_cast<uint8>(link.format);
        plan.ambisonicCount += link.format == AudioBusFormat::Ambisonics ? 1u : 0u;
    }

    // 위상 정렬 순서다(자식·key 버스 먼저, Master 마지막).
    for (uint32 position = 0; position < sorted.Value(); ++position) {
        plan.order[position] = planOrder_[position];
    }

    plan.orderCount = sorted.Value();
    WritePlanEffects(plan, links, masterEffects);
    const uint64 serial = ++publishedPlanSerial_;
    plan.serial = serial;
    MarkPlanEffects(links, masterEffects, serial);
    for (uint32 slot = MasterBusIndex + 1; slot < slots; ++slot) {
        ControlBus& bus = controlBuses_[slot];
        const bool inPlan = planLinkOf_[slot] != BusNoLink;
        if (bus.inLatestPlan && !inPlan) {
            bus.removedAtSerial = serial;
        }

        bus.inLatestPlan = inPlan;
    }

    AtomicStore<MemoryOrder::Release>(&planWord_, (serial << PlanWordBufferBits) | freeBuffer);
    return Result<void>::Success();
}

// --- RT 쪽: 라우팅 ---

bool AudioMixer::ReadRouteSeqlock(uint32 index, uint32& version, uint32& generation,
                                  uint64& sequence, AudioVoiceRoute& route) noexcept {
    // seqlock 읽기: version(acquire) → 내용(relaxed) → acquire fence → version 재확인. 홀수·
    // 불일치면 건너뛰고 다음 블록에 다시 본다(대기 금지).
    const SharedVoice& shared = sharedVoices_[index];
    const uint32 before = AtomicLoad<MemoryOrder::Acquire>(&shared.routeVersion);
    if ((before & SeqlockWritingBit) != 0) {
        ++counters_.skippedSeqlockReads;
        return false;
    }

    if (before == 0) {
        return false;
    }

    uint32 words[RouteWords] = {};
    for (uint32 word = 0; word < RouteWords; ++word) {
        words[word] = AtomicLoad<MemoryOrder::Relaxed>(&shared.routeContents[word]);
    }

    if (seqlockReadHook_ != nullptr) {
        seqlockReadHook_(*this, index);
    }

    AtomicThreadFence<MemoryOrder::Acquire>();
    if (AtomicLoad<MemoryOrder::Relaxed>(&shared.routeVersion) != before) {
        ++counters_.skippedSeqlockReads;
        return false;
    }

    version = before;
    generation = words[RouteHeaderGeneration];
    sequence = (static_cast<uint64>(words[RouteHeaderSequenceHigh]) << HighWordShift) |
               words[RouteHeaderSequenceLow];
    const uint32 count = words[RouteHeaderSendCount];
    route.sendCount = count < MaxVoiceSends ? count : MaxVoiceSends;
    for (uint32 send = 0; send < route.sendCount; ++send) {
        const uint32* entry = words + RouteHeaderWords + send * RouteSendWords;
        AudioVoiceSend& target = route.sends[send];
        target.bus = AudioBusHandle{entry[RouteSendBusIndex], entry[RouteSendBusGeneration]};
        target.level = BitsFloat(entry[RouteSendLevel]);
        target.stage = (entry[RouteSendFlags] & RouteFlagPre) != 0
                           ? AudioSendStage::PreAttenuation
                           : AudioSendStage::PostAttenuation;
        target.lowPassEnabled = (entry[RouteSendFlags] & RouteFlagLowPass) != 0;
        target.highPassEnabled = (entry[RouteSendFlags] & RouteFlagHighPass) != 0;
        target.lowPassCutoffHz = BitsFloat(entry[RouteSendLowPass]);
        target.highPassCutoffHz = BitsFloat(entry[RouteSendHighPass]);
    }

    const uint32 signalCount = words[RouteSignalBase];
    route.signalSendCount = signalCount < MaxSignalBusSends ? signalCount : MaxSignalBusSends;
    for (uint32 send = 0; send < route.signalSendCount; ++send) {
        const uint32* entry = words + RouteSignalBase + 1 + send * RouteSignalWords;
        AudioSignalSend& target = route.signalSends[send];
        target.bus = AudioSignalBusHandle{entry[0], entry[1]};
        target.level = BitsFloat(entry[2]);
        const uint32 stage = entry[3] & RouteSignalStageMask;
        target.stage = stage <= static_cast<uint32>(AudioSignalStage::PostAttenuation)
                           ? static_cast<AudioSignalStage>(stage)
                           : AudioSignalStage::PostEffect;
        target.lowPassEnabled = (entry[3] & RouteFlagSignalLowPass) != 0;
        target.highPassEnabled = (entry[3] & RouteFlagSignalHighPass) != 0;
        target.lowPassCutoffHz = BitsFloat(entry[4]);
        target.highPassCutoffHz = BitsFloat(entry[5]);
    }

    return true;
}

bool AudioMixer::IsSilentState(const VoiceSlot& slot) const noexcept {
    return slot.pauseState == PauseState::Paused || slot.startDeferred || slot.awaitingStream;
}

void AudioMixer::ApplyRouteSeqlock(uint32 index, VoiceSlot& slot) noexcept {
    // version이 그대로면 내용을 읽지 않는다(voice마다 블록마다 읽는 비용을 피한다).
    const uint32 current = AtomicLoad<MemoryOrder::Relaxed>(&sharedVoices_[index].routeVersion);
    if (current == slot.lastRouteVersion) {
        return;
    }

    uint32 version = 0;
    uint32 generation = 0;
    uint64 sequence = 0;
    AudioVoiceRoute route;
    if (!ReadRouteSeqlock(index, version, generation, sequence, route)) {
        return;
    }

    slot.lastRouteVersion = version;
    if (generation != slot.generation || sequence <= slot.lastRouteSequence) {
        return;
    }

    slot.lastRouteSequence = sequence;
    ApplyRoute(slot, route, IsSilentState(slot));
}

void AudioMixer::StartRoute(uint32 index, VoiceSlot& slot, uint64 playSequence) noexcept {
    for (SendSlot& send : slot.sends) {
        send.used = false;
        send.active = false;
    }

    for (SignalSendSlot& send : slot.signalSends) {
        send.Clear();
    }

    // Play보다 뒤 순번으로 출판한 라우팅이 이긴다. 못 읽으면(찢어짐) 시작 라우팅을 쓰고 다음
    // 블록에 다시 본다(3.45.5절).
    AudioVoiceRoute route = sharedVoices_[index].startRoute;
    uint64 sequence = playSequence;
    uint32 version = 0;
    uint32 generation = 0;
    uint64 published = 0;
    AudioVoiceRoute latest;
    if (ReadRouteSeqlock(index, version, generation, published, latest)) {
        slot.lastRouteVersion = version;
        if (generation == slot.generation && published > playSequence) {
            route = latest;
            sequence = published;
        }
    }

    slot.lastRouteSequence = sequence;
    ApplyRoute(slot, route, true);
}

void AudioMixer::ApplyRoute(VoiceSlot& slot, const AudioVoiceRoute& route,
                            bool immediate) noexcept {
    uint64& clamped = counters_.clampedParams;
    const uint32 outputs = OutputChannelCount();
    // 신호 send(3.54.3절)는 같은 라우팅으로 맞춘다.
    ApplySignalRoute(slot, route, immediate);
    const uint32 ramp = immediate ? 0u : DefaultParamRampFrames;
    // 이번 라우팅 전에 빠지는 중이던 칸(넘칠 때 끊을 후보)이다.
    bool wasRemoving[MaxVoiceSendSlots] = {};
    bool wasActive[MaxVoiceSendSlots] = {};
    for (uint32 index = 0; index < MaxVoiceSendSlots; ++index) {
        SendSlot& send = slot.sends[index];
        wasRemoving[index] = send.used && !send.active;
        wasActive[index] = send.used && send.active;
        send.active = false;
    }

    const uint32 count = route.sendCount < MaxVoiceSends ? route.sendCount : MaxVoiceSends;
    for (uint32 entry = 0; entry < count; ++entry) {
        const AudioVoiceSend& want = route.sends[entry];
        const float level = ClampCounted(want.level, 0.0f, MaxVoiceGain, 0.0f, clamped);
        SendSlot* target = nullptr;
        for (SendSlot& send : slot.sends) {
            if (send.used && SameBus(send.bus, want.bus)) {
                target = &send;
                break;
            }
        }

        if (target == nullptr) {
            for (SendSlot& send : slot.sends) {
                if (!send.used) {
                    target = &send;
                    break;
                }
            }
        }

        if (target == nullptr) {
            // 빠지는 중인 칸 가운데 가장 오래된 것을 끊는다(빠지는 칸이 없으면 쓰는 칸이
            // MaxVoiceSends 이하라 빈 칸이 있다).
            uint32 oldest = MaxVoiceSendSlots;
            for (uint32 index = 0; index < MaxVoiceSendSlots; ++index) {
                if (wasRemoving[index] && !slot.sends[index].active &&
                    (oldest == MaxVoiceSendSlots ||
                     slot.sends[index].removalSerial < slot.sends[oldest].removalSerial)) {
                    oldest = index;
                }
            }

            ROCKS_ASSERT(oldest != MaxVoiceSendSlots);
            ++counters_.cutBusSends;
            wasRemoving[oldest] = false;
            target = &slot.sends[oldest];
            target->used = false;
        }

        if (!target->used) {
            // 새 칸: level은 0에서 시작하고 필터 상태를 새로 만든다.
            target->used = true;
            target->bus = want.bus;
            target->level.Reset(0.0f);
            target->lowPassEnabled = false;
            target->highPassEnabled = false;
        }

        target->active = true;
        target->stage =
            static_cast<uint32>(want.stage) <= static_cast<uint32>(AudioSendStage::PreAttenuation)
                ? want.stage
                : AudioSendStage::PostAttenuation;
        // 0에서 0으로 가는 ramp는 두지 않는다(무음을 섞어 버스를 깨우지 않게).
        const bool silentToSilent = target->level.Current() == 0.0f && level == 0.0f;
        if (immediate || silentToSilent) {
            target->level.Reset(level);
        } else {
            target->level.SetTarget(level, ramp);
        }

        if (want.lowPassEnabled) {
            const float hz = ClampCounted(want.lowPassCutoffHz, MinSendFilterHz, MaxSendFilterHz,
                                          MaxSendFilterHz, clamped);
            target->lowPassHz = hz;
            if (!target->lowPassEnabled) {
                // 켤 때 상태를 초기화한다(UE Init). 인자는 늘 유효하다.
                auto created = OnePoleLowPass::TryCreate(config_.sampleRate, outputs);
                ROCKS_ASSERT(created);
                target->lowPass = created.Value();
                (void)target->lowPass.SetCutoff(hz, 0);
            } else {
                (void)target->lowPass.SetCutoff(hz, ramp);
            }
        }

        if (want.highPassEnabled) {
            const float hz = ClampCounted(want.highPassCutoffHz, MinSendFilterHz, MaxSendFilterHz,
                                          MinSendFilterHz, clamped);
            target->highPassHz = hz;
            if (!target->highPassEnabled) {
                auto created = OnePoleHighPass::TryCreate(config_.sampleRate, outputs);
                ROCKS_ASSERT(created);
                target->highPass = created.Value();
                (void)target->highPass.SetCutoff(hz, 0);
            } else {
                (void)target->highPass.SetCutoff(hz, ramp);
            }
        }

        target->lowPassEnabled = want.lowPassEnabled;
        target->highPassEnabled = want.highPassEnabled;
    }

    // 빠진 send: 소리를 내지 않는 상태면 바로 비우고, 아니면 0으로 ramp한 뒤 비운다.
    for (uint32 index = 0; index < MaxVoiceSendSlots; ++index) {
        SendSlot& send = slot.sends[index];
        if (!send.used || send.active) {
            continue;
        }

        if (immediate || (!send.level.IsRamping() && send.level.Current() == 0.0f)) {
            send.used = false;
        } else if (wasActive[index]) {
            send.removalSerial = ++nextRemovalSerial_;
            send.level.SetTarget(0.0f, DefaultParamRampFrames);
        }
    }
}

bool AudioMixer::HasPreSend(const VoiceSlot& slot) const noexcept {
    for (const SendSlot& send : slot.sends) {
        if (send.used && send.stage == AudioSendStage::PreAttenuation &&
            (send.level.IsRamping() || send.level.Current() != 0.0f)) {
            return true;
        }
    }

    return false;
}

bool AudioMixer::HasAmbisonicSend(const VoiceSlot& slot, AudioSendStage stage) const noexcept {
    if (plans_[rtPlan_].ambisonicCount == 0) {
        return false;
    }

    for (const SendSlot& send : slot.sends) {
        if (send.used && send.stage == stage &&
            (send.level.IsRamping() || send.level.Current() != 0.0f) &&
            send.bus.index < rtBuses_.Size() &&
            rtBuses_[send.bus.index].generation == send.bus.generation &&
            IsAmbisonicBus(send.bus.index)) {
            return true;
        }
    }

    return false;
}

bool AudioMixer::IsAmbisonicBus(uint32 index) const noexcept {
    return plans_[rtPlan_].format[index] == static_cast<uint8>(AudioBusFormat::Ambisonics);
}

uint32 AudioMixer::BusChannelCount(uint32 index) const noexcept {
    return IsAmbisonicBus(index) ? FoaChannelCount : OutputChannelCount();
}

void AudioMixer::MixSends(VoiceSlot& slot, const PlanarView& post, const PlanarView* pre,
                          const PlanarView* foaPost, const PlanarView* foaPre, uint32 offset,
                          uint32 frames) noexcept {
    for (SendSlot& send : slot.sends) {
        if (!send.used || (!send.level.IsRamping() && send.level.Current() == 0.0f)) {
            continue;
        }

        if (send.bus.index >= rtBuses_.Size() ||
            rtBuses_[send.bus.index].generation != send.bus.generation) {
            // 채택한 plan에 없는 버스다(계약 위반 방어 — 3.45.4절).
            ++counters_.staleBusSends;
            send.level.Advance(frames);
            continue;
        }

        // 앰비소닉 버스는 FOA 인코드, 스피커 버스는 pan한 출력이다(3.55.3절).
        const bool usePre = send.stage == AudioSendStage::PreAttenuation;
        const bool ambisonic = IsAmbisonicBus(send.bus.index);
        const PlanarView* chosen = ambisonic ? (usePre ? foaPre : foaPost) : (usePre ? pre : &post);
        ROCKS_ASSERT(chosen != nullptr);
        PlanarView source = *chosen;
        if (send.lowPassEnabled || send.highPassEnabled) {
            const PlanarView filtered =
                WithChannels(sendScratch_.View(frames), source.channelCount);
            CopyView(filtered, source);
            // 필터 채널 수는 버스 채널 수를 따른다(앰비소닉 버스로 옮겨 간 send는 다시 만든다 —
            // 상태 초기화, UE Init과 같다).
            if (send.lowPassEnabled) {
                if (send.lowPass.ChannelCount() != source.channelCount) {
                    auto created =
                        OnePoleLowPass::TryCreate(config_.sampleRate, source.channelCount);
                    ROCKS_ASSERT(created);
                    send.lowPass = created.Value();
                    (void)send.lowPass.SetCutoff(send.lowPassHz, 0);
                }

                send.lowPass.Process(filtered);
            }

            if (send.highPassEnabled) {
                if (send.highPass.ChannelCount() != source.channelCount) {
                    auto created =
                        OnePoleHighPass::TryCreate(config_.sampleRate, source.channelCount);
                    ROCKS_ASSERT(created);
                    send.highPass = created.Value();
                    (void)send.highPass.SetCutoff(send.highPassHz, 0);
                }

                send.highPass.Process(filtered);
            }

            source = filtered;
        }

        const PlanarView destination = BusInput(send.bus.index);
        for (uint32 output = 0; output < source.channelCount; ++output) {
            GainRamp level = send.level;
            level.MixAdd(source.channels[output], destination.channels[output] + offset, frames);
        }

        send.level.Advance(frames);
        rtBuses_[send.bus.index].touched = true;
    }
}

void AudioMixer::AdvanceRemovingSends(VoiceSlot& slot, uint32 frames) noexcept {
    for (SendSlot& send : slot.sends) {
        if (send.used && !send.active) {
            send.level.Advance(frames);
        }
    }
}

void AudioMixer::FreeFinishedSends(VoiceSlot& slot, bool all) noexcept {
    for (SendSlot& send : slot.sends) {
        if (send.used && !send.active &&
            (all || (!send.level.IsRamping() && send.level.Current() == 0.0f))) {
            send.used = false;
        }
    }
}

// --- RT 쪽: plan·버스 ---

PlanarView AudioMixer::BusInput(uint32 index) noexcept {
    return index == MasterBusIndex ? master_.View()
                                   : WithChannels(busInputs_[index].View(), BusChannelCount(index));
}

void AudioMixer::AdoptPlan() noexcept {
    // 지난 블록에 더해진 입력을 비운다(처리는 제자리라 출력이 남아 있다). Master는 늘 비운다.
    for (uint32 slot = 0; slot < rtBuses_.Size(); ++slot) {
        RtBus& bus = rtBuses_[slot];
        if (bus.touched && slot != MasterBusIndex) {
            busInputs_[slot].Clear();
        }

        bus.touched = false;
    }

    master_.Clear();
    const uint64 word = AtomicLoad<MemoryOrder::Acquire>(&planWord_);
    const uint64 serial = word >> PlanWordBufferBits;
    if (serial == plans_[rtPlan_].serial) {
        return;
    }

    rtPlan_ = static_cast<uint32>(word & BusPlanBufferMask);
    const BusPlan& plan = plans_[rtPlan_];
    uint64 active = 0;
    for (uint32 slot = 0; slot < rtBuses_.Size(); ++slot) {
        RtBus& bus = rtBuses_[slot];
        const uint32 generation = plan.generation[slot];
        bus.adoptedFresh = generation != bus.generation && generation != 0;
        if (generation != bus.generation) {
            // 새 generation은 plan의 첫 값으로 ramp 없이 시작한다(3.45.4절).
            bus.generation = generation;
            bus.lastVersion = 0;
            if (generation != 0) {
                const AudioBusParams& initial = plan.initial[slot];
                bus.output.Reset(initial.outputGain);
                bus.wet.Reset(initial.wetGain);
                bus.dry.Reset(initial.dryGain);
                bus.fresh = true;
            }
        }

        active += generation != 0 ? 1u : 0u;
    }

    counters_.activeBuses = active;
    counters_.ambisonicBuses = plan.ambisonicCount;
    // 체인 fade를 id로 잇는다(fresh 칸은 새로 — 3.47.6절).
    AdoptPlanEffects(plan);
    AtomicStore<MemoryOrder::Release>(&adoptedPlanSerial_, serial);
}

void AudioMixer::ProcessBusSeqlocks() noexcept {
    uint64& clamped = counters_.clampedParams;
    const AudioBusParams defaults;
    for (uint32 slot = 0; slot < rtBuses_.Size(); ++slot) {
        RtBus& bus = rtBuses_[slot];
        if (bus.generation == 0) {
            bus.fresh = false;
            continue;
        }

        // fresh는 이 generation의 값을 읽었거나 읽을 값이 없을 때만 내린다(찢어진 읽기면 다음
        // 블록에 그 값을 ramp 없이 쓴다 — 3.45.4절).
        const bool fresh = bus.fresh;
        const SharedBus& shared = sharedBuses_[slot];
        const uint32 before = AtomicLoad<MemoryOrder::Acquire>(&shared.version);
        if (before == 0 || before == bus.lastVersion) {
            bus.fresh = false;
            continue;
        }

        if ((before & SeqlockWritingBit) != 0) {
            ++counters_.skippedSeqlockReads;
            continue;
        }

        uint32 words[BusSeqlockWords] = {};
        for (uint32 word = 0; word < BusSeqlockWords; ++word) {
            words[word] = AtomicLoad<MemoryOrder::Relaxed>(&shared.contents[word]);
        }

        AtomicThreadFence<MemoryOrder::Acquire>();
        if (AtomicLoad<MemoryOrder::Relaxed>(&shared.version) != before) {
            ++counters_.skippedSeqlockReads;
            continue;
        }

        bus.lastVersion = before;
        bus.fresh = false;
        if (words[BusSeqlockGeneration] != bus.generation) {
            continue;
        }

        const float output = ClampCounted(BitsFloat(words[BusSeqlockOutput]), 0.0f, MaxBusGain,
                                          defaults.outputGain, clamped);
        const float wet = ClampCounted(BitsFloat(words[BusSeqlockWet]), 0.0f, MaxBusGain,
                                       defaults.wetGain, clamped);
        const float dry = ClampCounted(BitsFloat(words[BusSeqlockDry]), 0.0f, MaxBusGain,
                                       defaults.dryGain, clamped);
        if (fresh) {
            bus.output.Reset(output);
            bus.wet.Reset(wet);
            bus.dry.Reset(dry);
        } else {
            // UE ArrayFade처럼 한 블록에 걸쳐 바꾼다(게시 값이 ramp 길이를 실으면 그 길이 —
            // 모듈레이션 묶음 간격, 3.53.5절).
            const uint32 requested = words[BusSeqlockRampFrames];
            const uint32 ramp =
                requested == 0 ? config_.blockFrames
                               : (requested < MaxParamRampFrames ? requested : MaxParamRampFrames);
            bus.output.SetTarget(output, ramp);
            bus.wet.SetTarget(wet, ramp);
            bus.dry.SetTarget(dry, ramp);
        }
    }
}

void AudioMixer::ProcessBuses() noexcept {
    const BusPlan& plan = plans_[rtPlan_];
    const uint32 frames = config_.blockFrames;
    // key 버퍼를 비운다(건너뛴 key 버스의 key는 0이다 — 3.47.6절).
    for (uint32 buffer = 0; buffer < plan.keyBufferCount; ++buffer) {
        keyBuffers_[buffer].Clear();
    }

    uint64 disabled = 0;
    for (uint32 position = 0; position < plan.orderCount; ++position) {
        const uint32 slot = plan.order[position];
        RtBus& bus = rtBuses_[slot];
        const bool hasEffects = plan.chainCount[slot] > 0;
        // 이번 블록에 입력이 들어왔는지다(무음 frame은 입력이 끊긴 뒤부터 센다 — 3.48.3절).
        const bool received = bus.touched;
        // 입력이 없으면: 효과가 없는 버스는 출력 0이다. 효과 버스는 무음이 autoDisableFrames를 넘을
        // 때까지 꼬리를 낸다(UE bAutoDisable — 3.47.6절). 건너뛰면 ramp만 한 블록 진행한다.
        if (!bus.touched && (!hasEffects || (plan.autoDisable[slot] != 0 &&
                                             bus.silentFrames >= plan.autoDisableFrames[slot]))) {
            bus.output.Advance(frames);
            bus.wet.Advance(frames);
            bus.dry.Advance(frames);
            for (RtChain& chain : bus.chains) {
                chain.fade.Advance(frames);
            }

            bus.silentFrames += frames;
            bus.effectsIdle = bus.effectsIdle || hasEffects;
            disabled += hasEffects ? 1u : 0u;
            PublishBusMeter(slot, bus, nullptr);
            PublishBusTail(slot, plan, bus);
            continue;
        }

        const PlanarView input = BusInput(slot);
        // dry 경로는 UE 조건(목표 ≠ 현재 또는 현재 ≠ 0, 허용치 1e−8)일 때만 쓴다(3.45.3절).
        const float dryNow = bus.dry.Current();
        const bool dryActive = math::Abs(bus.dry.Target() - dryNow) > NegligibleBusGain ||
                               math::Abs(dryNow) > NegligibleBusGain;
        const PlanarView dry = WithChannels(dryScratch_.View(frames), input.channelCount);
        if (dryActive) {
            CopyView(dry, input);
            bus.dry.Apply(dry);
        } else {
            bus.dry.Advance(frames);
        }

        // wet 경로: 체인이 있으면 효과 출력에 wet을 건다. 체인이 없으면 입력 그대로이고 wet을 걸지
        // 않는다(UE — 3.45.3·3.47.6절).
        if (hasEffects) {
            // 자동 비활성으로 건너뛰었던 효과는 상태를 지우고 다시 돈다(3.56.2절).
            if (bus.effectsIdle) {
                bus.effectsIdle = false;
                for (uint32 c = 0; c < plan.chainCount[slot]; ++c) {
                    ResetChainEffects(
                        plan.chains[static_cast<usize>(slot) * MaxBusEffectChains + c]);
                }
            }

            RunBusEffects(slot, plan, bus, input);
        } else {
            bus.wet.Advance(frames);
        }

        if (dryActive) {
            MixAdd(input, dry, 1.0f);
        }

        bus.output.Apply(input);
        // 처리한 칸은 다음 블록에 비운다(입력이 없던 꼬리 버스도 출력이 남는다).
        bus.touched = true;
        if (plan.keyBuffer[slot] != NumericLimits<uint32>::Max()) {
            CopyView(keyBuffers_[plan.keyBuffer[slot]].View(frames), input);
        }

        bus.silentFrames = !received && IsBusOutputSilent(input) ? bus.silentFrames + frames : 0;
        PublishBusMeter(slot, bus, &input);
        PublishBusTail(slot, plan, bus);
        if (slot != MasterBusIndex) {
            const uint32 parent = plan.parent[slot];
            // 앰비소닉 버스 → 스피커 부모는 회전 없는 가상 decode다(장이 청자 기준 — 3.55.3절).
            if (IsAmbisonicBus(slot) && !IsAmbisonicBus(parent)) {
                DecodeAmbisonicBus(input, BusInput(parent));
            } else {
                MixAdd(BusInput(parent), input, 1.0f);
            }

            rtBuses_[parent].touched = true;
        }
    }

    counters_.disabledBuses = disabled;
}

} // namespace rocks::audio
