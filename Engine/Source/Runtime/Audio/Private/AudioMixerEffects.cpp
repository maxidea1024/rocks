#include "AudioMixerInternal.h"

#include <Audio/AudioMixer.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>

// 믹서 버스 효과 체인이다(Docs/Design/AudioSystem 3.47.6절, UE FMixerSubmix::ProcessAudio
// 1540–1660· GenerateEffectChainAudio 1902–1961). 제어 쪽(효과 칸·plan 효과 검사·위상 정렬)과 RT
// 쪽(체인 fade 채택·효과 seqlock·체인 실행·자동 비활성·꼬리 게시)이 함께 있다.
namespace rocks::audio {

namespace {

// plan 체인에서 입력이 key인 효과다.
constexpr uint32 NoKeyBus = NumericLimits<uint32>::Max();
// 칸이 key로 쓰이지 않는다.
constexpr uint32 NoKeyBuffer = NumericLimits<uint32>::Max();
// plan 게시 scratch에서 links에 없는 칸이다(AudioMixerBuses.cpp BusNoLink와 같은 값).
constexpr uint32 PlanNoLink = NumericLimits<uint32>::Max();
// links 색인이 아닌 Master 마디다(위상 정렬).
constexpr uint32 MasterNode = NumericLimits<uint32>::Max();
// 꼬리 word의 무음 bit와 generation 자리다.
constexpr uint32 TailSilentBit = 1;
constexpr uint32 TailGenerationShift = 1;
// stereo 다운믹스 채널 수다(리버브 — UE GetDesiredInputChannelCountOverride).
constexpr uint32 StereoChannels = 2;
// mono → stereo 이득(UE Linear 업믹스)과 AC-3 → stereo 행렬(UE ChannelMap.cpp ToStereoMatrix — 열
// 순서 FL·FR·FC·LFE·SL·SR·BL·BR = Rocks AudioChannel 순서)이다.
constexpr float MonoUpmixGain = 0.5f;
constexpr float ToStereoMatrix[StereoChannels][MaxOutputChannels] = {
    {1.0f, 0.0f, 0.707f, 0.0f, 0.707f, 0.0f, 0.707f, 0.0f},
    {0.0f, 1.0f, 0.707f, 0.0f, 0.0f, 0.707f, 0.0f, 0.707f}};

bool SameBusHandle(AudioBusHandle a, AudioBusHandle b) noexcept {
    return a.index == b.index && a.generation == b.generation;
}

// layout 배치의 source를 stereo로 바꾼다(UE FMixerSubmix::DownmixBuffer — Get2DChannelMap). 표의
// 열은 칸의 위치로 고른다(3.50.2절 — Quad의 SL·SR은 칸 2·3이다).
void DownmixToStereo(ChannelLayout layout, const PlanarConstView& source,
                     const PlanarView& target) noexcept {
    const uint32 frames = target.frameCount;
    if (source.channelCount == 1) {
        for (uint32 frame = 0; frame < frames; ++frame) {
            const float sample = source.channels[0][frame] * MonoUpmixGain;
            target.channels[0][frame] = sample;
            target.channels[1][frame] = sample;
        }

        return;
    }

    for (uint32 output = 0; output < StereoChannels; ++output) {
        float* destination = target.channels[output];
        for (uint32 frame = 0; frame < frames; ++frame) {
            float sum = 0.0f;
            for (uint32 input = 0; input < source.channelCount; ++input) {
                const uint32 column = static_cast<uint32>(ChannelAt(layout, input));
                sum += source.channels[input][frame] * ToStereoMatrix[output][column];
            }

            destination[frame] = sum;
        }
    }
}

} // namespace

Result<void> AudioMixer::CreateEffects(Allocator& allocator) noexcept {
    // 효과 칸·seqlock·plan 효과 배열·scratch·key 버퍼를 미리 잡는다(블록 처리와 plan 게시는
    // 할당하지 않는다 — 3.47.6절).
    // voice 효과 칸은 버스 칸 뒤에 잇는다(3.72.2절).
    const uint32 effects = config_.maxEffects + config_.maxVoiceEffects;
    const uint32 buses = config_.maxBuses;
    const uint32 outputs = OutputChannelCount();
    const uint32 frames = config_.blockFrames;
    if (!controlEffects_.TryResize(effects) || !sharedEffects_.TryResize(effects) ||
        !rtEffects_.TryResize(effects) || !planEffectStamp_.TryResize(effects) ||
        !busTailWords_.TryResize(buses) ||
        !busMeterWords_.TryResize(static_cast<usize>(buses) * BusMeterWordCount) ||
        !rtMeterPeak_.TryResize(buses) || !rtMeterSquares_.TryResize(buses) ||
        !rtMeterFrames_.TryResize(buses) || !planIndegree_.TryResize(buses) ||
        !planDone_.TryResize(buses) || !planKeyBufferOf_.TryResize(buses) ||
        !keyBuffers_.TryResize(MaxKeyBuses)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (BusPlan& plan : plans_) {
        if (!plan.chainCount.TryResize(buses) ||
            !plan.chains.TryResize(static_cast<usize>(buses) * MaxBusEffectChains) ||
            !plan.autoDisable.TryResize(buses) || !plan.autoDisableFrames.TryResize(buses) ||
            !plan.keyBuffer.TryResize(buses)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 slot = 0; slot < buses; ++slot) {
            plan.chainCount[slot] = 0;
            plan.autoDisable[slot] = 1;
            plan.autoDisableFrames[slot] = DefaultAutoDisableFrames;
            plan.keyBuffer[slot] = NoKeyBuffer;
        }
    }

    PlanarBuffer* const scratches[] = {&chainMix_, &effectWorkA_, &effectWorkB_};
    for (PlanarBuffer* scratch : scratches) {
        auto created = PlanarBuffer::TryCreate(outputs, frames, allocator);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        *scratch = Move(created.Value());
    }

    auto downmix = PlanarBuffer::TryCreate(StereoChannels, frames, allocator);
    if (!downmix) {
        return Result<void>::Failure(downmix.Error());
    }

    effectDownmix_ = Move(downmix.Value());
    auto voiceScratch = PlanarBuffer::TryCreate(MaxVoiceEffectChannels, frames, allocator);
    if (!voiceScratch) {
        return Result<void>::Failure(voiceScratch.Error());
    }

    voiceEffectScratch_ = Move(voiceScratch.Value());
    for (PlanarBuffer& buffer : keyBuffers_) {
        auto created = PlanarBuffer::TryCreate(outputs, frames, allocator);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        buffer = Move(created.Value());
    }

    return Result<void>::Success();
}

// --- 제어 쪽: 효과 칸 ---

Result<AudioEffectHandle> AudioMixer::AcquireEffect(UniquePtr<AudioEffect> effect) noexcept {
    // 채널·frame·입력 재정의가 맞지 않는 효과는 RT가 버퍼 밖을 쓰게 되므로 받지 않는다(효과는
    // 여기서 놓인다 — 제어 쪽).
    const uint32 outputs = OutputChannelCount();
    if (!effect || effect->Channels() != outputs || effect->MaxFrames() < config_.blockFrames) {
        return Result<AudioEffectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // convolution은 분할 맞추기가 블록 크기에 묶여 있어 믹서 블록과 같아야 한다(3.56.3절).
    if (effect->Kind() == AudioEffectKind::Convolution &&
        effect->MaxFrames() != config_.blockFrames) {
        return Result<AudioEffectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 wanted = effect->InputChannelOverride();
    if (wanted != 0 && wanted != outputs && wanted != StereoChannels) {
        return Result<AudioEffectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < config_.maxEffects; ++index) {
        ControlEffect& slot = controlEffects_[index];
        if (!slot.acquired) {
            slot.acquired = true;
            slot.inLatestPlan = false;
            slot.removedAtSerial = 0;
            slot.kind = effect->Kind();
            slot.effect = Move(effect);
            return Result<AudioEffectHandle>::Success(AudioEffectHandle{index, slot.generation});
        }
    }

    return Result<AudioEffectHandle>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> AudioMixer::PublishEffectParams(AudioEffectHandle effect,
                                             const AudioEffectParams& params) noexcept {
    if (effect.index >= controlEffects_.Size() || !controlEffects_[effect.index].acquired ||
        controlEffects_[effect.index].generation != effect.generation) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (params.kind != controlEffects_[effect.index].kind || !ValidateAudioEffectParams(params)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 words[EffectParamWords] = {};
    platform::MemoryCopy(words, &params, sizeof(AudioEffectParams));
    SharedEffect& shared = sharedEffects_[effect.index];
    const uint32 version = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.version);
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.version, version + 1);
    platform::AtomicThreadFence<platform::MemoryOrder::Release>();
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.generation, effect.generation);
    for (uint32 word = 0; word < EffectParamWords; ++word) {
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&shared.contents[word], words[word]);
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&shared.version, version + 2);
    return Result<void>::Success();
}

Result<UniquePtr<AudioEffect>> AudioMixer::ReleaseEffect(AudioEffectHandle effect) noexcept {
    using Released = Result<UniquePtr<AudioEffect>>;
    if (effect.index >= controlEffects_.Size() || !controlEffects_[effect.index].acquired ||
        controlEffects_[effect.index].generation != effect.generation) {
        return Released::Failure(ErrorCode::StaleHandle);
    }

    // RT가 이 효과가 든 plan을 아직 쓸 수 있으면 놓지 않는다(버스 칸과 같은 규칙).
    ControlEffect& slot = controlEffects_[effect.index];
    if (slot.bound || slot.inLatestPlan ||
        (slot.removedAtSerial != 0 && AdoptedPlanSerial() < slot.removedAtSerial)) {
        return Released::Failure(ErrorCode::Busy);
    }

    UniquePtr<AudioEffect> released = Move(slot.effect);
    slot.acquired = false;
    slot.inLatestPlan = false;
    slot.removedAtSerial = 0;
    slot.generation = mixer_internal::NextGeneration(slot.generation);
    return Released::Success(Move(released));
}

bool AudioMixer::IsBusTailSilent(AudioBusHandle bus) const noexcept {
    if (bus.index >= busTailWords_.Size()) {
        return false;
    }

    const uint32 word =
        platform::AtomicLoad<platform::MemoryOrder::Acquire>(&busTailWords_[bus.index]);
    // word는 generation 하위 31 bit를 한 bit 밀어 담는다(2^31 떨어진 generation끼리만 겹친다 — 칸
    // 재사용 수로는 닿지 않는다).
    const uint32 expected = (bus.generation << TailGenerationShift) | TailSilentBit;
    return word == expected;
}

// --- 제어 쪽: plan 효과 ---

Result<void> AudioMixer::ValidatePlanEffects(Span<const AudioBusLink> links,
                                             const AudioBusEffects& masterEffects) noexcept {
    const uint32 slots = static_cast<uint32>(controlBuses_.Size());
    ++planStamp_;
    uint32 keyBuffers = 0;
    for (uint32 slot = 0; slot < slots; ++slot) {
        planKeyBufferOf_[slot] = NoKeyBuffer;
    }

    // 링크 마디 하나(MasterNode면 Master)의 효과 묶음을 본다.
    const auto check = [&](const AudioBusEffects& effects, AudioBusHandle owner) -> Result<void> {
        if (effects.chainCount > MaxBusEffectChains) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (uint32 c = 0; c < effects.chainCount; ++c) {
            const AudioBusEffectChain& chain = effects.chains[c];
            if (chain.effectCount > MaxBusEffects || !math::IsFinite(chain.fadeTarget) ||
                chain.fadeTarget < 0.0f || chain.fadeTarget > 1.0f) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            for (uint32 other = 0; other < c; ++other) {
                if (effects.chains[other].id == chain.id) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }

            for (uint32 e = 0; e < chain.effectCount; ++e) {
                const AudioEffectHandle effect = chain.effects[e];
                if (effect.index >= controlEffects_.Size() ||
                    !controlEffects_[effect.index].acquired ||
                    controlEffects_[effect.index].generation != effect.generation) {
                    return Result<void>::Failure(ErrorCode::StaleHandle);
                }

                // 효과는 버스 칸 하나·체인 하나에만 둔다. voice 효과는 넣을 수 없다.
                if (effect.index >= config_.maxEffects ||
                    planEffectStamp_[effect.index] == planStamp_) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                planEffectStamp_[effect.index] = planStamp_;
                const AudioBusHandle key = chain.keys[e];
                if (key.generation == 0) {
                    continue;
                }

                // key는 plan의 다른 보통 버스이고 dynamics 효과에만 둔다.
                if (controlEffects_[effect.index].kind != AudioEffectKind::Dynamics ||
                    key.index == MasterBusIndex || key.index >= slots ||
                    planLinkOf_[key.index] == PlanNoLink ||
                    !SameBusHandle(links[planLinkOf_[key.index]].bus, key) ||
                    SameBusHandle(key, owner)) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (planKeyBufferOf_[key.index] == NoKeyBuffer) {
                    if (keyBuffers == MaxKeyBuses) {
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }

                    planKeyBufferOf_[key.index] = keyBuffers++;
                }
            }
        }

        return Result<void>::Success();
    };

    for (const AudioBusLink& link : links) {
        if (auto valid = check(link.effects, link.bus); !valid) {
            return valid;
        }
    }

    return check(masterEffects, MasterBus());
}

Result<uint32> AudioMixer::SortPlan(Span<const AudioBusLink> links,
                                    const AudioBusEffects& masterEffects, uint32* order) noexcept {
    // 진입 수: 자식 → 부모, key 버스 → key를 쓰는 버스(Kahn — 3.47.6절). links 순서로 고르므로
    // 결과가 결정적이다. Master는 모든 마디 뒤다.
    const uint32 count = static_cast<uint32>(links.Size());
    for (uint32 index = 0; index < count; ++index) {
        planIndegree_[index] = 0;
        planDone_[index] = 0;
    }

    uint32 masterIndegree = 0;
    const auto addKeyEdges = [&](const AudioBusEffects& effects, uint32 node) noexcept {
        for (uint32 c = 0; c < effects.chainCount; ++c) {
            const AudioBusEffectChain& chain = effects.chains[c];
            for (uint32 e = 0; e < chain.effectCount; ++e) {
                if (chain.keys[e].generation != 0) {
                    if (node == MasterNode) {
                        ++masterIndegree;
                    } else {
                        ++planIndegree_[node];
                    }
                }
            }
        }
    };

    for (uint32 index = 0; index < count; ++index) {
        const AudioBusLink& link = links[index];
        if (SameBusHandle(link.parent, MasterBus())) {
            ++masterIndegree;
        } else {
            ++planIndegree_[planLinkOf_[link.parent.index]];
        }

        addKeyEdges(link.effects, index);
    }

    addKeyEdges(masterEffects, MasterNode);
    // 마디 index를 처리했을 때 그 마디를 기다리는 마디의 진입 수를 내린다.
    const auto release = [&](uint32 index) noexcept {
        const AudioBusLink& link = links[index];
        if (SameBusHandle(link.parent, MasterBus())) {
            --masterIndegree;
        } else {
            --planIndegree_[planLinkOf_[link.parent.index]];
        }

        const auto dropKeyUsers = [&](const AudioBusEffects& effects, uint32 user) noexcept {
            for (uint32 c = 0; c < effects.chainCount; ++c) {
                const AudioBusEffectChain& chain = effects.chains[c];
                for (uint32 e = 0; e < chain.effectCount; ++e) {
                    if (chain.keys[e].generation != 0 &&
                        planLinkOf_[chain.keys[e].index] == index) {
                        if (user == MasterNode) {
                            --masterIndegree;
                        } else {
                            --planIndegree_[user];
                        }
                    }
                }
            }
        };

        for (uint32 user = 0; user < count; ++user) {
            dropKeyUsers(links[user].effects, user);
        }

        dropKeyUsers(masterEffects, MasterNode);
    };

    uint32 written = 0;
    bool progressed = true;
    while (written < count && progressed) {
        progressed = false;
        for (uint32 index = 0; index < count; ++index) {
            if (planDone_[index] == 0 && planIndegree_[index] == 0) {
                planDone_[index] = 1;
                order[written++] = links[index].bus.index;
                release(index);
                progressed = true;
            }
        }
    }

    // 순환(부모 사슬 또는 key 간선)이면 남는 마디가 있다.
    if (written < count || masterIndegree != 0) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    order[written++] = MasterBusIndex;
    return Result<uint32>::Success(written);
}

void AudioMixer::WritePlanEffects(BusPlan& plan, Span<const AudioBusLink> links,
                                  const AudioBusEffects& masterEffects) noexcept {
    const uint32 slots = static_cast<uint32>(controlBuses_.Size());
    for (uint32 slot = 0; slot < slots; ++slot) {
        plan.chainCount[slot] = 0;
        plan.autoDisable[slot] = 1;
        plan.autoDisableFrames[slot] = DefaultAutoDisableFrames;
        plan.keyBuffer[slot] = planKeyBufferOf_[slot];
    }

    uint32 keyBuffers = 0;
    for (uint32 slot = 0; slot < slots; ++slot) {
        keyBuffers += planKeyBufferOf_[slot] != NoKeyBuffer ? 1u : 0u;
    }

    plan.keyBufferCount = keyBuffers;
    uint32 effectCount = 0;
    const auto write = [&](uint32 slot, const AudioBusEffects& effects) noexcept {
        plan.chainCount[slot] = effects.chainCount;
        plan.autoDisable[slot] = effects.autoDisable ? 1 : 0;
        // 자동 비활성 판정은 체인 효과 꼬리(convolution IR 길이)보다 짧지 않다(3.56.2절).
        uint32 disableFrames = effects.autoDisableFrames;
        for (uint32 c = 0; c < effects.chainCount; ++c) {
            const AudioBusEffectChain& source = effects.chains[c];
            for (uint32 e = 0; e < source.effectCount; ++e) {
                const uint32 tail = controlEffects_[source.effects[e].index].effect->TailFrames();
                disableFrames = tail > disableFrames ? tail : disableFrames;
            }
        }

        plan.autoDisableFrames[slot] = disableFrames;
        for (uint32 c = 0; c < effects.chainCount; ++c) {
            const AudioBusEffectChain& source = effects.chains[c];
            PlanChain& target = plan.chains[static_cast<usize>(slot) * MaxBusEffectChains + c];
            target.id = source.id;
            target.effectCount = source.effectCount;
            target.fadeTarget = source.fadeTarget;
            target.fadeFrames = source.fadeFrames;
            for (uint32 e = 0; e < source.effectCount; ++e) {
                const AudioEffectHandle effect = source.effects[e];
                target.effectSlots[e] = effect.index;
                target.effectGenerations[e] = effect.generation;
                target.effects[e] = controlEffects_[effect.index].effect.Get();
                target.keySlots[e] =
                    source.keys[e].generation != 0 ? source.keys[e].index : NoKeyBus;
            }

            effectCount += source.effectCount;
        }
    };

    for (const AudioBusLink& link : links) {
        write(link.bus.index, link.effects);
    }

    write(MasterBusIndex, masterEffects);
    plan.effectCount = effectCount;
}

void AudioMixer::MarkPlanEffects(Span<const AudioBusLink> links,
                                 const AudioBusEffects& masterEffects, uint64 serial) noexcept {
    // 이번 plan에 든 효과는 planEffectStamp_ == planStamp_다(ValidatePlanEffects).
    (void)links;
    (void)masterEffects;
    for (uint32 index = 0; index < controlEffects_.Size(); ++index) {
        ControlEffect& effect = controlEffects_[index];
        if (!effect.acquired) {
            continue;
        }

        const bool inPlan = planEffectStamp_[index] == planStamp_;
        if (effect.inLatestPlan && !inPlan) {
            effect.removedAtSerial = serial;
        }

        effect.inLatestPlan = inPlan;
    }
}

// --- RT 쪽 ---

void AudioMixer::AdoptPlanEffects(const BusPlan& plan) noexcept {
    // 체인 fade를 id로 잇는다(3.47.6절). 새 generation 칸(fresh)은 옛 상태를 쓰지 않는다.
    for (uint32 slot = 0; slot < rtBuses_.Size(); ++slot) {
        RtBus& bus = rtBuses_[slot];
        if (plan.generation[slot] == 0) {
            continue;
        }

        RtChain next[MaxBusEffectChains];
        const uint32 count = plan.chainCount[slot];
        for (uint32 c = 0; c < count; ++c) {
            const PlanChain& chain = plan.chains[static_cast<usize>(slot) * MaxBusEffectChains + c];
            const RtChain* found = nullptr;
            if (!bus.adoptedFresh) {
                for (const RtChain& old : bus.chains) {
                    if (old.live && old.id == chain.id) {
                        found = &old;
                        break;
                    }
                }
            }

            if (found != nullptr) {
                next[c] = *found;
                if (next[c].fade.Target() != chain.fadeTarget) {
                    if (chain.fadeFrames == 0) {
                        next[c].fade.Reset(chain.fadeTarget);
                    } else {
                        next[c].fade.SetTarget(chain.fadeTarget, chain.fadeFrames);
                    }
                }
            } else {
                next[c].id = chain.id;
                next[c].live = true;
                next[c].fade.Reset(chain.fadeFrames == 0 ? chain.fadeTarget : 0.0f);
                if (chain.fadeFrames != 0) {
                    next[c].fade.SetTarget(chain.fadeTarget, chain.fadeFrames);
                }
            }

            for (uint32 e = 0; e < chain.effectCount; ++e) {
                RtEffect& effect = rtEffects_[chain.effectSlots[e]];
                if (effect.generation != chain.effectGenerations[e]) {
                    effect.generation = chain.effectGenerations[e];
                    effect.lastVersion = 0;
                }
            }
        }

        for (uint32 c = 0; c < MaxBusEffectChains; ++c) {
            bus.chains[c] = c < count ? next[c] : RtChain{};
        }

        if (bus.adoptedFresh) {
            bus.silentFrames = 0;
        }
    }

    counters_.activeEffects = plan.effectCount;
}

void AudioMixer::ApplyEffectSeqlock(uint32 index, uint32 generation, AudioEffect& effect) noexcept {
    RtEffect& rt = rtEffects_[index];
    const SharedEffect& shared = sharedEffects_[index];
    const uint32 before = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&shared.version);
    if (before == 0 || before == rt.lastVersion) {
        return;
    }

    if ((before & mixer_internal::SeqlockWritingBit) != 0) {
        ++counters_.skippedSeqlockReads;
        return;
    }

    uint32 words[EffectParamWords] = {};
    const uint32 owner = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.generation);
    for (uint32 word = 0; word < EffectParamWords; ++word) {
        words[word] = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.contents[word]);
    }

    platform::AtomicThreadFence<platform::MemoryOrder::Acquire>();
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&shared.version) != before) {
        ++counters_.skippedSeqlockReads;
        return;
    }

    rt.lastVersion = before;
    if (owner != generation) {
        return;
    }

    AudioEffectParams params;
    platform::MemoryCopy(&params, words, sizeof(AudioEffectParams));
    effect.SetParameters(params);
}

void AudioMixer::ProcessEffectSeqlocks() noexcept {
    const BusPlan& plan = plans_[rtPlan_];
    for (uint32 position = 0; position < plan.orderCount; ++position) {
        const uint32 slot = plan.order[position];
        for (uint32 c = 0; c < plan.chainCount[slot]; ++c) {
            const PlanChain& chain = plan.chains[static_cast<usize>(slot) * MaxBusEffectChains + c];
            for (uint32 e = 0; e < chain.effectCount; ++e) {
                ApplyEffectSeqlock(chain.effectSlots[e], chain.effectGenerations[e],
                                   *chain.effects[e]);
            }
        }
    }
}

PlanarConstView AudioMixer::RunChain(const PlanChain& chain, const BusPlan& plan,
                                     const PlanarView& x, bool& processed) noexcept {
    const uint32 frames = x.frameCount;
    const uint32 outputs = x.channelCount;
    PlanarConstView current = x;
    bool useA = true;
    for (uint32 e = 0; e < chain.effectCount; ++e) {
        AudioEffect* effect = chain.effects[e];
        const PlanarView output = (useA ? effectWorkA_ : effectWorkB_).View(frames);
        useA = !useA;
        PlanarConstView input = current;
        const uint32 wanted = effect->InputChannelOverride();
        if (wanted != 0 && wanted != outputs) {
            // 효과가 원하는 채널로 바꾼다(UE — 지금은 리버브의 stereo뿐이다).
            ROCKS_ASSERT(wanted == StereoChannels);
            const PlanarView downmixed = effectDownmix_.View(frames);
            DownmixToStereo(config_.layout, current, downmixed);
            input = downmixed;
        }

        PlanarConstView keyView;
        const PlanarConstView* key = nullptr;
        if (chain.keySlots[e] != NoKeyBus) {
            keyView = keyBuffers_[plan.keyBuffer[chain.keySlots[e]]].View(frames);
            key = &keyView;
        }

        effect->Process(input, key, output);
        // UE: 효과의 dry level만큼 그 효과 입력(버스 채널)을 출력에 더한다.
        const float dry = effect->DryLevel();
        if (dry > 0.0f) {
            for (uint32 channel = 0; channel < outputs; ++channel) {
                const float* from = current.channels[channel];
                float* to = output.channels[channel];
                for (uint32 frame = 0; frame < frames; ++frame) {
                    to[frame] += from[frame] * dry;
                }
            }
        }

        current = output;
        processed = true;
        ++counters_.effectsProcessed;
    }

    return current;
}

void AudioMixer::RunBusEffects(uint32 slot, const BusPlan& plan, RtBus& bus,
                               const PlanarView& x) noexcept {
    const uint32 frames = x.frameCount;
    const PlanarView mix = chainMix_.View(frames);
    Clear(mix);
    float totalStart = 0.0f;
    float totalEnd = 0.0f;
    bool processed = false;
    const uint32 count = plan.chainCount[slot];
    // UE 반복 방향(뒤에서부터)이다.
    for (uint32 c = count; c > 0; --c) {
        const PlanChain& chain =
            plan.chains[static_cast<usize>(slot) * MaxBusEffectChains + (c - 1)];
        RtChain& state = bus.chains[c - 1];
        // 효과 없는 체인은 건너뛴다(UE — fade도 진행하지 않는다).
        if (chain.effectCount == 0) {
            continue;
        }

        // 다 줄어든 체인(현재·목표 0)은 돌리지 않는다(UE 기본 체인). 다시 돌 때 효과 상태를 지운다
        // (얼어 있던 지연선이 옛 꼬리를 내지 않게 — 3.56.2절, UE는 옛 꼬리가 난다).
        const float start = state.fade.Current();
        if (start == 0.0f && state.fade.Target() == 0.0f) {
            state.idle = true;
            continue;
        }

        if (state.idle) {
            state.idle = false;
            ResetChainEffects(chain);
        }

        bool chainProcessed = false;
        const PlanarConstView output = RunChain(chain, plan, x, chainProcessed);
        processed = processed || chainProcessed;
        state.fade.Advance(frames);
        const float end = state.fade.Current();
        totalStart += start;
        totalEnd += end;
        MixAddRamp(mix, output, start, end);
    }

    if (processed) {
        // fade 합이 1보다 작으면 모자란 만큼 입력을 섞는다(UE-378714).
        const float startDry = math::Clamp(1.0f - totalStart, 0.0f, 1.0f);
        const float endDry = math::Clamp(1.0f - totalEnd, 0.0f, 1.0f);
        if (startDry > 0.0f || endDry > 0.0f) {
            MixAddRamp(mix, x, startDry, endDry);
        }

        mixer_internal::CopyView(x, mix);
    }

    // 체인이 있으면 wet을 건다(UE — 효과를 돌리지 않았어도).
    bus.wet.Apply(x);
}

void AudioMixer::ResetChainEffects(const PlanChain& chain) noexcept {
    for (uint32 e = 0; e < chain.effectCount; ++e) {
        chain.effects[e]->Reset();
    }

    counters_.effectResets += chain.effectCount;
}

void AudioMixer::PublishBusMeter(uint32 slot, const RtBus& bus, const PlanarView* output) noexcept {
    // meter(3.49.3절): 켜졌을 때만, 지난 ResetBusMeters 이후 처리한 블록을 칸마다 누적한다(묶음
    // 사이 transient peak를 잃지 않게). 건너뛴 칸은 누적을 그대로 둔다(relaxed — 진단용).
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busMetering_) == 0) {
        return;
    }

    const uint64 epoch = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&busMeterEpoch_);
    if (epoch != rtMeterEpoch_) {
        rtMeterEpoch_ = epoch;
        for (usize index = 0; index < rtMeterPeak_.Size(); ++index) {
            rtMeterPeak_[index] = 0.0f;
            rtMeterSquares_[index] = 0.0;
            rtMeterFrames_[index] = 0;
            const usize at = index * BusMeterWordCount;
            platform::AtomicStore<platform::MemoryOrder::Relaxed>(&busMeterWords_[at + 1], 0u);
            platform::AtomicStore<platform::MemoryOrder::Relaxed>(&busMeterWords_[at + 2], 0u);
        }
    }

    if (output != nullptr) {
        for (uint32 channel = 0; channel < output->channelCount; ++channel) {
            const float* samples = output->channels[channel];
            for (uint32 frame = 0; frame < output->frameCount; ++frame) {
                const float value = samples[frame];
                rtMeterPeak_[slot] = math::Max(rtMeterPeak_[slot], math::Abs(value));
                rtMeterSquares_[slot] += static_cast<double>(value) * static_cast<double>(value);
            }

            rtMeterFrames_[slot] += output->frameCount;
        }
    }

    const float peak = rtMeterPeak_[slot];
    const float rms = rtMeterFrames_[slot] != 0
                          ? static_cast<float>(math::Sqrt(
                                rtMeterSquares_[slot] / static_cast<double>(rtMeterFrames_[slot])))
                          : 0.0f;
    const usize base = static_cast<usize>(slot) * BusMeterWordCount;
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&busMeterWords_[base + 1],
                                                          platform::BitCast<uint32>(peak));
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&busMeterWords_[base + 2],
                                                          platform::BitCast<uint32>(rms));
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&busMeterWords_[base], bus.generation);
}

void AudioMixer::PublishBusTail(uint32 slot, const BusPlan& plan, RtBus& bus) noexcept {
    const bool silent = bus.silentFrames >= plan.autoDisableFrames[slot];
    const uint32 word = (bus.generation << TailGenerationShift) | (silent ? TailSilentBit : 0u);
    if (word != bus.tailWord) {
        bus.tailWord = word;
        platform::AtomicStore<platform::MemoryOrder::Release>(&busTailWords_[slot], word);
    }
}

} // namespace rocks::audio
