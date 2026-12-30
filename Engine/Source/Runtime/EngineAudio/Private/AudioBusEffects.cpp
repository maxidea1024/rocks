#include "AudioDeviceContext.h"

#include <Audio/ConvolutionEffect.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Clock.h>

// 버스 효과 인스턴스다(Docs/Design/AudioSystem 3.47.6절 AU7g2b, UE FMixerSubmix 효과 체인·
// SetSubmixEffectChainOverride·ClearSubmixEffectChainOverride, USoundEffectPreset::UpdateSettings).
// 버스 칸(과 Master)마다 기본 체인 하나와 재정의 체인을 두고, 효과는 제어 쪽에서 만들어 믹서 효과
// 칸에 둔다. plan에서 빠진 효과는 채택 ACK 뒤 돌려받아 제어 쪽에서 놓는다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioBusEffects{"AudioBusEffects"};

// ns → μs다(분할 생성 시간 통계).
constexpr uint64 BusEffectNanosecondsPerMicrosecond = 1000;

} // namespace

void AudioDeviceContext::SetChainTarget(BusEffectChainState& chain, float target,
                                        uint32 frames) noexcept {
    // 같은 목표면 그대로 둔다(RT도 같은 목표는 지금 ramp를 잇는다).
    if (chain.fadeTarget == target) {
        return;
    }

    chain.fadeTarget = target;
    chain.fadeFrames = frames;
    chain.retireSerial = 0;
    chain.retireFrame = 0;
    chain.retireArmed = false;
}

void AudioDeviceContext::EnsureBaseChain(BusEffectState& state) noexcept {
    if (state.chainCount == 0) {
        state.chainCount = 1;
        state.chains[0] = BusEffectChainState{};
    }

    state.chains[0].id = BaseEffectChainId;
}

bool AudioDeviceContext::SameEffectRow(const BusEffectSlot& slot,
                                       const BusEffectValue& value) noexcept {
    if (slot.presetKey != value.presetKey || slot.kind != value.params.kind) {
        return false;
    }

    // convolution은 생성 값과 IR 스냅숏 주소가 같아야 값만 게시한다(3.56.5절 — 생성 값이 조용히
    // 무시되지 않게).
    if (slot.kind == audio::AudioEffectKind::Convolution) {
        const audio::ConvolutionEffectLayout& layout = value.convolutionLayout;
        return slot.convolutionLayout.partitionFrames == layout.partitionFrames &&
               slot.convolutionLayout.mixInputToImpulse == layout.mixInputToImpulse &&
               slot.convolutionLayout.mixOutputToOutput == layout.mixOutputToOutput &&
               slot.impulse == value.impulse.Get();
    }

    return slot.kind != audio::AudioEffectKind::Delay ||
           slot.maximumDelayMs == value.params.delay.maximumDelayMs;
}

AudioDeviceContext::BusEffectState& AudioDeviceContext::EffectsOf(uint32 entry) noexcept {
    return entry == MasterBusEntry ? masterEffects_ : busEntries_[entry].effects;
}

uint64 AudioDeviceContext::BusKeyOf(uint32 entry) const noexcept {
    return entry == MasterBusEntry ? masterBusKey_ : busEntries_[entry].key;
}

bool AudioDeviceContext::HasBusEffects(const BusEffectState& state) noexcept {
    for (uint32 index = 0; index < state.chainCount; ++index) {
        if (state.chains[index].count != 0) {
            return true;
        }
    }

    return false;
}

uint32 AudioDeviceContext::AutoDisableFramesFor(float seconds) const noexcept {
    return SecondsToMixFrames(static_cast<double>(seconds));
}

const BusEffectValue& AudioDeviceContext::EffectValueFor(const BusEffectValue& value,
                                                         uint64 serial) const noexcept {
    for (const PresetUpdate& update : presetUpdates_) {
        if (update.value.presetKey == value.presetKey && update.serial > serial) {
            return update.value;
        }
    }

    return value;
}

audio::AudioEffectParams
AudioDeviceContext::EffectParamsOf(const BusEffectValue& value) const noexcept {
    audio::AudioEffectParams params = value.params;
    if (params.kind == audio::AudioEffectKind::Reverb) {
        params.reverb.quad = reverbQuad_;
    }

    return params;
}

Result<SharedPtr<const audio::PartitionedImpulse>>
AudioDeviceContext::AcquirePartitionedImpulse(const ImpulseResponseRef& impulse,
                                              uint32 partitionFrames) noexcept {
    using Acquired = Result<SharedPtr<const audio::PartitionedImpulse>>;
    const uint32 rate = mixer_.Config().sampleRate;
    for (const ConvolutionCacheEntry& entry : convolutionCache_) {
        if (entry.key != impulse.Get() || entry.partitionFrames != partitionFrames ||
            entry.sampleRate != rate) {
            continue;
        }

        // 주소가 같아도 그 스냅숏이 이미 놓이고 다시 쓰인 주소일 수 있어 원천 생존을 본다.
        SharedPtr<const ImpulseResponseData> source = entry.source.Lock();
        SharedPtr<const audio::PartitionedImpulse> partitioned = entry.partitioned.Lock();
        if (source.Get() == impulse.Get() && partitioned) {
            return Acquired::Success(Move(partitioned));
        }
    }

    RefreshConvolutionStats();
    if (auto reserved = convolutionCache_.TryReserve(convolutionCache_.Size() + 1); !reserved) {
        return Acquired::Failure(reserved.Error());
    }

    const float* channels[audio::MaxClipChannels] = {};
    const uint64 started = platform::MonotonicNanoseconds();
    auto made = audio::PartitionedImpulse::TryCreate(impulse->Source(channels), partitionFrames,
                                                     rate, allocator_);
    if (!made) {
        return made;
    }

    const uint64 micros =
        (platform::MonotonicNanoseconds() - started) / BusEffectNanosecondsPerMicrosecond;
    stats_.convolutionBuildMicroseconds = micros;
    if (micros > stats_.convolutionBuildMaxMicroseconds) {
        stats_.convolutionBuildMaxMicroseconds = micros;
    }

    ConvolutionCacheEntry entry;
    entry.source = WeakPtr<const ImpulseResponseData>(impulse);
    entry.key = impulse.Get();
    entry.partitionFrames = partitionFrames;
    entry.sampleRate = rate;
    entry.partitioned = WeakPtr<const audio::PartitionedImpulse>(made.Value());
    (void)convolutionCache_.TryPushBack(Move(entry));
    stats_.convolutionImpulseBytes += made.Value()->ByteSize();
    return made;
}

void AudioDeviceContext::RefreshConvolutionStats() noexcept {
    uint64 bytes = 0;
    for (usize index = 0; index < convolutionCache_.Size();) {
        SharedPtr<const audio::PartitionedImpulse> partitioned =
            convolutionCache_[index].partitioned.Lock();
        if (!partitioned) {
            (void)convolutionCache_.TryRemoveAt(index);
            continue;
        }

        bytes += partitioned->ByteSize();
        ++index;
    }

    stats_.convolutionImpulseBytes = bytes;
    stats_.convolutionEffects = convolutionEffects_;
    stats_.convolutionPartitions = convolutionPartitions_;
}

void AudioDeviceContext::ForgetSlotConvolution(BusEffectSlot& slot) noexcept {
    if (slot.kind != audio::AudioEffectKind::Convolution || !slot.handle.IsValid()) {
        return;
    }

    --convolutionEffects_;
    convolutionPartitions_ -= slot.convolutionPartitions;
    slot.convolutionPartitions = 0;
}

Result<audio::AudioEffectHandle> AudioDeviceContext::CreateBusEffect(const BusEffectValue& value,
                                                                     BusEffectSlot& slot) noexcept {
    // 효과 생성(할당)은 제어 쪽이다(3.47.6절). 블록 길이·출력 채널은 믹서 것이다.
    using Created = Result<audio::AudioEffectHandle>;
    const audio::AudioMixerConfig& config = mixer_.Config();
    const audio::AudioEffectParams params = EffectParamsOf(value);
    const uint32 channels = mixer_.OutputChannelCount();
    Result<UniquePtr<audio::AudioEffect>> made =
        Result<UniquePtr<audio::AudioEffect>>::Failure(ErrorCode::InvalidArgument);
    audio::ConvolutionDescription description;
    if (params.kind == audio::AudioEffectKind::Convolution) {
        SharedPtr<const audio::PartitionedImpulse> partitioned;
        if (value.impulse) {
            auto acquired =
                AcquirePartitionedImpulse(value.impulse, value.convolutionLayout.partitionFrames);
            if (!acquired) {
                return Created::Failure(acquired.Error());
            }

            partitioned = Move(acquired.Value());
        }

        auto described = audio::DescribeConvolution(value.convolutionLayout, partitioned.Get(),
                                                    channels, config.blockFrames);
        if (!described) {
            return Created::Failure(described.Error());
        }

        description = described.Value();
        made = audio::CreateConvolutionEffect(params, value.convolutionLayout, Move(partitioned),
                                              config.sampleRate, channels, config.blockFrames,
                                              allocator_);
    } else {
        made = audio::CreateAudioEffect(params, config.sampleRate, channels, config.blockFrames,
                                        allocator_);
    }

    if (!made) {
        return Created::Failure(made.Error());
    }

    auto acquired = mixer_.AcquireEffect(Move(made.Value()));
    if (!acquired) {
        return acquired;
    }

    ++liveEffects_;
    slot.kind = params.kind;
    slot.maximumDelayMs = params.delay.maximumDelayMs;
    slot.convolutionLayout = value.convolutionLayout;
    slot.impulse = value.impulse.Get();
    slot.convolutionPartitions = description.partitionCount;
    slot.convolutionLatency = description.latencyFrames;
    slot.convolutionOutput = description.outputMode;
    if (params.kind == audio::AudioEffectKind::Convolution) {
        ++convolutionEffects_;
        convolutionPartitions_ += description.partitionCount;
    }

    return acquired;
}

void AudioDeviceContext::WarnEffectCreateFailure(const BusEffectValue& value,
                                                 ErrorCode error) noexcept {
    ++stats_.effectCreateFailures;
    if (effectFailureWarned_) {
        return;
    }

    // 원인에 kind·presetKey를 남긴다(convolution의 IR 길이 상한·메모리 — 3.56.5절).
    effectFailureWarned_ = true;
    Log::Warning(LogAudioBusEffects,
                 "Bus effect kind {Kind} preset {Preset} could not be created ({Error}); the bus "
                 "runs without that effect chain (audio.mixer.maxeffects is {Slots})",
                 static_cast<uint32>(value.params.kind), value.presetKey, ErrorCodeName(error),
                 mixer_.Config().maxEffects);
}

void AudioDeviceContext::BuildEffectChain(BusEffectChainState& chain,
                                          const BusEffectChainValue& value,
                                          uint64 serial) noexcept {
    // 하나라도 실패하면 체인 전체를 비운다(그 버스는 그 체인 없이 간다 — 3.47.6절).
    ReleaseEffectChain(chain);
    for (uint32 index = 0; index < value.count; ++index) {
        const BusEffectValue& effect = EffectValueFor(value.entries[index], serial);
        BusEffectSlot made;
        auto created = CreateBusEffect(effect, made);
        if (!created) {
            WarnEffectCreateFailure(effect, created.Error());
            ReleaseEffectChain(chain);
            return;
        }

        BusEffectSlot& slot = chain.slots[chain.count++];
        slot = made;
        slot.handle = created.Value();
        slot.presetKey = effect.presetKey;
        slot.keyBusKey = effect.keyBusKey;
    }
}

void AudioDeviceContext::SetEffectKey(BusEffectSlot& slot, uint64 keyBusKey) noexcept {
    if (slot.keyBusKey == keyBusKey) {
        return;
    }

    const uint32 held = slot.keyHeld ? slot.keyEntry : NoBusEntry;
    slot.keyBusKey = keyBusKey;
    slot.keyEntry = NoBusEntry;
    slot.keyHeld = false;
    slot.keyWarned = false;
    busPlanDirty_ = true;
    effectsSyncNeeded_ = true;
    if (held != NoBusEntry) {
        ReleaseBusRef(held);
    }
}

void AudioDeviceContext::ReleaseEffectSlot(BusEffectSlot& slot) noexcept {
    ForgetSlotConvolution(slot);
    const uint32 held = slot.keyHeld ? slot.keyEntry : NoBusEntry;
    if (slot.handle.IsValid() && !releasingEffects_.TryPushBack(slot.handle)) {
        // 놓기 대기 표는 효과 칸 수만큼 잡아 두어 넘칠 수 없다(계약 위반).
        Log::Error(LogAudioBusEffects, "Bus effect release queue overflowed; an effect leaks");
    }

    slot = BusEffectSlot{};
    if (held != NoBusEntry) {
        ReleaseBusRef(held);
    }
}

void AudioDeviceContext::ReleaseEffectChain(BusEffectChainState& chain) noexcept {
    const uint32 count = chain.count;
    chain.count = 0;
    for (uint32 index = 0; index < count; ++index) {
        ReleaseEffectSlot(chain.slots[index]);
    }
}

void AudioDeviceContext::ReleaseBusEffects(BusEffectState& state) noexcept {
    for (uint32 index = 0; index < state.chainCount; ++index) {
        ReleaseEffectChain(state.chains[index]);
    }

    state = BusEffectState{};
}

void AudioDeviceContext::SyncBaseEffects(uint32 entry) noexcept {
    // 더 새 스냅숏의 기본 체인을 맞춘다(3.47.6절): 같은 프리셋 열이면 값만 게시하고, 다르면 새로
    // 만든다(UE도 체인을 다시 만든다 — 교차 페이드 없음).
    BusEffectChainRef ref;
    uint64 serial = 0;
    if (entry == MasterBusEntry) {
        if (masterBus_) {
            ref = masterBus_.Get()->links[0].effects;
            serial = masterBus_.Get()->serial;
        }
    } else {
        ref = busEntries_[entry].value.effects;
        serial = busEntries_[entry].serial;
    }

    BusEffectState& state = EffectsOf(entry);
    EnsureBaseChain(state);
    const BusEffectChainValue* value = ref ? ref.Get() : nullptr;
    const bool autoDisable = value != nullptr ? value->autoDisable : true;
    const uint32 autoDisableFrames =
        AutoDisableFramesFor(value != nullptr ? value->autoDisableTime : DefaultBusAutoDisableTime);
    if (autoDisable != state.autoDisable || autoDisableFrames != state.autoDisableFrames) {
        state.autoDisable = autoDisable;
        state.autoDisableFrames = autoDisableFrames;
        busPlanDirty_ = true;
    }

    BusEffectChainState& base = state.chains[0];
    const uint32 count = value != nullptr ? value->count : 0u;
    bool same = base.count == count;
    for (uint32 index = 0; same && index < count; ++index) {
        same = SameEffectRow(base.slots[index], EffectValueFor(value->entries[index], serial));
    }

    if (same) {
        for (uint32 index = 0; index < count; ++index) {
            BusEffectSlot& slot = base.slots[index];
            const BusEffectValue& effect = EffectValueFor(value->entries[index], serial);
            if (auto published = mixer_.PublishEffectParams(slot.handle, EffectParamsOf(effect));
                !published) {
                Log::Error(LogAudioBusEffects, "Bus effect value was rejected ({Error})",
                           ErrorCodeName(published.Error()));
            }

            SetEffectKey(slot, effect.keyBusKey);
        }

        return;
    }

    if (base.count != 0) {
        ++stats_.effectRebuilds;
    }

    if (value != nullptr) {
        BuildEffectChain(base, *value, serial);
    } else {
        ReleaseEffectChain(base);
    }

    busPlanDirty_ = true;
}

void AudioDeviceContext::ApplyChainOverrideTo(uint32 entry) noexcept {
    // 재정의 표의 지금 순번을 이 버스에 적용한다(UE SetSubmixEffectChainOverride·
    // ClearSubmixEffectChainOverride — 3.47.6절).
    const uint64 key = BusKeyOf(entry);
    const BusChainOverride* found = nullptr;
    for (const BusChainOverride& entryOverride : chainOverrides_) {
        if (key != 0 && entryOverride.key == key) {
            found = &entryOverride;
            break;
        }
    }

    BusEffectState& state = EffectsOf(entry);
    const uint64 sequence = found != nullptr ? found->sequence : 0u;
    if (sequence == state.overrideSequence) {
        return;
    }

    state.overrideSequence = sequence;
    EnsureBaseChain(state);
    // 처음 실리는 버스는 fade 없이 바로 그 상태다.
    const uint32 fade = state.published && found != nullptr ? found->fadeFrames : 0u;
    if (found != nullptr && found->chain) {
        if (state.chainCount >= audio::MaxBusEffectChains) {
            // 가장 오래된 재정의 체인(줄어드는 중)을 바로 뺀다.
            if (!chainOverflowWarned_) {
                chainOverflowWarned_ = true;
                Log::Warning(
                    LogAudioBusEffects,
                    "Bus {Key} has more than {Limit} effect chains crossfading; the oldest "
                    "override chain is cut",
                    key, audio::MaxBusEffectChains);
            }

            ReleaseEffectChain(state.chains[1]);
            for (uint32 index = 1; index + 1 < state.chainCount; ++index) {
                state.chains[index] = state.chains[index + 1];
            }

            --state.chainCount;
        }

        for (uint32 index = 0; index < state.chainCount; ++index) {
            SetChainTarget(state.chains[index], 0.0f, fade);
        }

        BusEffectChainState& added = state.chains[state.chainCount++];
        added = BusEffectChainState{};
        added.id = state.nextChainId++;
        added.fadeTarget = 1.0f;
        added.fadeFrames = fade;
        BuildEffectChain(added, *found->chain.Get(), found->serial);
    } else {
        SetChainTarget(state.chains[0], 1.0f, fade);
        for (uint32 index = 1; index < state.chainCount; ++index) {
            SetChainTarget(state.chains[index], 0.0f, fade);
        }
    }

    busPlanDirty_ = true;
}

bool AudioDeviceContext::ProcessingPathExists(uint32 from, uint32 to) noexcept {
    // Master는 나가는 간선이 없다(모든 버스의 조상이라 key로 쓰이지 않는다).
    if (from == MasterBusEntry) {
        return false;
    }

    for (uint8& visited : keyVisited_) {
        visited = 0;
    }

    keyWalk_.Clear();
    (void)keyWalk_.TryPushBack(from);
    keyVisited_[from] = 1;
    while (!keyWalk_.IsEmpty()) {
        const uint32 node = keyWalk_[keyWalk_.Size() - 1];
        (void)keyWalk_.TryRemoveAt(keyWalk_.Size() - 1);
        if (node == to) {
            return true;
        }

        const uint32 parent = busEntries_[node].parent;
        if (parent != MasterBusEntry && parent < busEntries_.Size() && keyVisited_[parent] == 0) {
            keyVisited_[parent] = 1;
            (void)keyWalk_.TryPushBack(parent);
        }

        for (uint32 other = 0; other < busEntries_.Size(); ++other) {
            const BusEntry& candidate = busEntries_[other];
            if (keyVisited_[other] != 0 || candidate.key == 0 || candidate.retiring) {
                continue;
            }

            bool keyed = false;
            for (uint32 chain = 0; chain < candidate.effects.chainCount && !keyed; ++chain) {
                const BusEffectChainState& state = candidate.effects.chains[chain];
                for (uint32 slot = 0; slot < state.count && !keyed; ++slot) {
                    keyed = state.slots[slot].keyEntry == node;
                }
            }

            if (keyed) {
                keyVisited_[other] = 1;
                (void)keyWalk_.TryPushBack(other);
            }
        }
    }

    return false;
}

bool AudioDeviceContext::IsKeyBus(uint32 entry) const noexcept {
    const auto uses = [entry](const BusEffectState& state) noexcept {
        for (uint32 chain = 0; chain < state.chainCount; ++chain) {
            for (uint32 index = 0; index < state.chains[chain].count; ++index) {
                if (state.chains[chain].slots[index].keyEntry == entry) {
                    return true;
                }
            }
        }

        return false;
    };

    for (const BusEntry& user : busEntries_) {
        if (user.key != 0 && !user.retiring && uses(user.effects)) {
            return true;
        }
    }

    return uses(masterEffects_);
}

uint32 AudioDeviceContext::CountKeyBuses() noexcept {
    for (uint8& marked : keyVisited_) {
        marked = 0;
    }

    uint32 count = 0;
    const auto mark = [&](const BusEffectState& state) noexcept {
        for (uint32 chain = 0; chain < state.chainCount; ++chain) {
            for (uint32 index = 0; index < state.chains[chain].count; ++index) {
                const uint32 key = state.chains[chain].slots[index].keyEntry;
                if (key != NoBusEntry && keyVisited_[key] == 0) {
                    keyVisited_[key] = 1;
                    ++count;
                }
            }
        }
    };

    for (const BusEntry& user : busEntries_) {
        if (user.key != 0 && !user.retiring) {
            mark(user.effects);
        }
    }

    mark(masterEffects_);
    return count;
}

void AudioDeviceContext::ResolveEffectKeys(uint32 entry) noexcept {
    // dynamics key 버스(3.47.6절): 장치에 등록된 버스이고 순환(조상·자기 자신·서로 key)이 생기지
    // 않고 plan의 key 버스가 audio::MaxKeyBuses를 넘지 않으면 그 버스를 key로 쓴다. 아니면 입력이
    // key다(UE도 key submix가 없으면 입력 — 원인마다 효과당 처음 한 번 Warning).
    if (effectKeysDisabled_) {
        return;
    }

    BusEffectState& state = EffectsOf(entry);
    for (uint32 chain = 0; chain < state.chainCount; ++chain) {
        BusEffectChainState& effects = state.chains[chain];
        for (uint32 index = 0; index < effects.count; ++index) {
            BusEffectSlot& slot = effects.slots[index];
            if (slot.keyBusKey == 0 || slot.keyEntry != NoBusEntry) {
                continue;
            }

            const uint32 key = FindBusEntry(slot.keyBusKey);
            const bool registered = key != NoBusEntry && !busEntries_[key].retiring;
            const bool cycle = registered && (key == entry || ProcessingPathExists(entry, key));
            const bool full =
                registered && !cycle && !IsKeyBus(key) && CountKeyBuses() >= audio::MaxKeyBuses;
            if (registered && !cycle && !full) {
                // 자손 key는 참조를 쥐지 않는다(Master는 참조 수가 없어 늘 쥔다).
                slot.keyHeld = entry == MasterBusEntry || !BusHasAncestor(key, entry);
                if (slot.keyHeld) {
                    RetainBus(key);
                }

                slot.keyEntry = key;
                busPlanDirty_ = true;
                continue;
            }

            if (slot.keyWarned) {
                continue;
            }

            slot.keyWarned = true;
            ++stats_.effectKeyFallbacks;
            if (!registered) {
                Log::Warning(LogAudioBusEffects,
                             "Bus {Key} effect key bus {KeyBus} is not a registered bus; the "
                             "effect input is its key until that bus plays",
                             BusKeyOf(entry), slot.keyBusKey);
            } else if (cycle) {
                Log::Warning(LogAudioBusEffects,
                             "Bus {Key} effect key bus {KeyBus} is the bus itself, an ancestor or "
                             "keyed by it (processing cycle); the effect input is its key",
                             BusKeyOf(entry), slot.keyBusKey);
            } else {
                Log::Warning(LogAudioBusEffects,
                             "Bus {Key} effect key bus {KeyBus} would exceed {Limit} key buses; "
                             "the effect input is its key",
                             BusKeyOf(entry), slot.keyBusKey, audio::MaxKeyBuses);
            }
        }
    }
}

void AudioDeviceContext::RebalanceEffectKeys() noexcept {
    // 쥐기를 먼저 한다(먼저 놓으면 그 버스가 바로 빠질 수 있다). Master는 늘 쥔다.
    for (uint32 pass = 0; pass < 2; ++pass) {
        const bool acquire = pass == 0;
        for (uint32 user = 0; user < busEntries_.Size(); ++user) {
            BusEntry& owner = busEntries_[user];
            if (owner.key == 0 || owner.retiring) {
                continue;
            }

            for (uint32 chain = 0; chain < owner.effects.chainCount; ++chain) {
                BusEffectChainState& effects = owner.effects.chains[chain];
                for (uint32 index = 0; index < effects.count; ++index) {
                    BusEffectSlot& slot = effects.slots[index];
                    if (slot.keyEntry == NoBusEntry) {
                        continue;
                    }

                    const bool descendant = BusHasAncestor(slot.keyEntry, user);
                    if (acquire && !slot.keyHeld && !descendant) {
                        slot.keyHeld = true;
                        RetainBus(slot.keyEntry);
                    } else if (!acquire && slot.keyHeld && descendant) {
                        slot.keyHeld = false;
                        ReleaseBusRef(slot.keyEntry);
                    }
                }
            }
        }
    }
}

bool AudioDeviceContext::DisableEffectKeys() noexcept {
    if (effectKeysDisabled_) {
        return false;
    }

    bool any = false;
    const auto drop = [&](BusEffectState& state) noexcept {
        for (uint32 chain = 0; chain < state.chainCount; ++chain) {
            BusEffectChainState& effects = state.chains[chain];
            for (uint32 index = 0; index < effects.count; ++index) {
                BusEffectSlot& slot = effects.slots[index];
                if (slot.keyEntry == NoBusEntry) {
                    continue;
                }

                any = true;
                const uint32 held = slot.keyHeld ? slot.keyEntry : NoBusEntry;
                slot.keyEntry = NoBusEntry;
                slot.keyHeld = false;
                if (held != NoBusEntry) {
                    ReleaseBusRef(held);
                }
            }
        }
    };

    for (BusEntry& user : busEntries_) {
        if (user.key != 0 && !user.retiring) {
            drop(user.effects);
        }
    }

    drop(masterEffects_);
    if (!any) {
        return false;
    }

    effectKeysDisabled_ = true;
    busPlanDirty_ = true;
    Log::Error(LogAudioBusEffects,
               "Mixer rejected a bus plan with effect key buses; effect key buses are disabled "
               "for this device (effects use their input as key) and the plan is published again");
    return true;
}

void AudioDeviceContext::DropEffectKeysOn(uint32 entry) noexcept {
    const auto drop = [&](BusEffectState& state) noexcept {
        for (uint32 chain = 0; chain < state.chainCount; ++chain) {
            BusEffectChainState& effects = state.chains[chain];
            for (uint32 index = 0; index < effects.count; ++index) {
                BusEffectSlot& slot = effects.slots[index];
                if (slot.keyEntry == entry) {
                    ROCKS_ASSERT(!slot.keyHeld);
                    // 다시 풀 때 원인(등록되지 않음)을 알린다.
                    slot.keyEntry = NoBusEntry;
                    slot.keyWarned = false;
                    busPlanDirty_ = true;
                    effectsSyncNeeded_ = true;
                }
            }
        }
    };

    for (BusEntry& user : busEntries_) {
        if (user.key != 0) {
            drop(user.effects);
        }
    }

    drop(masterEffects_);
}

void AudioDeviceContext::SyncBusEffects() noexcept {
    if (!effectsSyncNeeded_) {
        return;
    }

    effectsSyncNeeded_ = false;
    for (uint32 index = 0; index < busEntries_.Size(); ++index) {
        BusEntry& entry = busEntries_[index];
        if (entry.key == 0 || entry.retiring) {
            continue;
        }

        if (entry.effectsDirty) {
            entry.effectsDirty = false;
            SyncBaseEffects(index);
        }

        ApplyChainOverrideTo(index);
    }

    if (masterEffectsDirty_) {
        masterEffectsDirty_ = false;
        SyncBaseEffects(MasterBusEntry);
    }

    ApplyChainOverrideTo(MasterBusEntry);
    for (BusChainOverride& entry : chainOverrides_) {
        entry.settled = true;
    }

    if (keyHoldDirty_) {
        keyHoldDirty_ = false;
        RebalanceEffectKeys();
    }

    // 새 버스가 다 등록된 뒤에 key를 푼다.
    for (uint32 index = 0; index < busEntries_.Size(); ++index) {
        if (busEntries_[index].key != 0 && !busEntries_[index].retiring) {
            ResolveEffectKeys(index);
        }
    }

    ResolveEffectKeys(MasterBusEntry);
}

audio::AudioBusEffects
AudioDeviceContext::EffectsLinkOf(const BusEffectState& state) const noexcept {
    // 효과가 있는 체인만 싣는다(빈 체인은 RT에서 입력을 그대로 내므로 — 효과 없는 버스에 wet이
    // 걸리지 않게). 빈 기본 체인의 몫은 RT가 fade 합 < 1만큼 입력을 섞어 채운다.
    audio::AudioBusEffects effects;
    effects.autoDisable = state.autoDisable;
    effects.autoDisableFrames = state.autoDisableFrames;
    for (uint32 index = 0; index < state.chainCount; ++index) {
        const BusEffectChainState& source = state.chains[index];
        if (source.count == 0) {
            continue;
        }

        audio::AudioBusEffectChain& chain = effects.chains[effects.chainCount++];
        chain.id = source.id;
        chain.effectCount = source.count;
        chain.fadeTarget = source.fadeTarget;
        chain.fadeFrames = source.fadeFrames;
        for (uint32 slot = 0; slot < source.count; ++slot) {
            chain.effects[slot] = source.slots[slot].handle;
            // 앰비소닉 버스는 key가 될 수 없다(3.55.3절 — 입력이 key).
            const uint32 keyEntry = source.slots[slot].keyEntry;
            const bool ambisonicKey =
                keyEntry != NoBusEntry && keyEntry != MasterBusEntry &&
                busEntries_[keyEntry].value.format == MixBusFormat::Ambisonics;
            chain.keys[slot] = keyEntry != NoBusEntry && !ambisonicKey ? BusHandleOf(keyEntry)
                                                                       : audio::AudioBusHandle{};
        }
    }

    return effects;
}

void AudioDeviceContext::MarkEffectsPublished(BusEffectState& state, uint64 serial) noexcept {
    state.published = true;
    for (uint32 index = 1; index < state.chainCount; ++index) {
        BusEffectChainState& chain = state.chains[index];
        if (chain.fadeTarget == 0.0f && chain.retireSerial == 0) {
            chain.retireSerial = serial;
        }
    }
}

void AudioDeviceContext::RetireFadedChains(BusEffectState& state) noexcept {
    // 다 줄어든 재정의 체인을 뺀다(3.47.6절): 목표 0을 실은 plan의 채택을 본 묶음의 mix frame +
    // fade frame이 지난 뒤다. 기본 체인은 남는다(UE).
    const uint64 adopted = mixer_.AdoptedPlanSerial();
    const uint64 now = mixer_.CompletedMixFrame();
    for (uint32 index = 1; index < state.chainCount;) {
        BusEffectChainState& chain = state.chains[index];
        bool remove = false;
        if (chain.fadeTarget == 0.0f) {
            if (chain.count == 0) {
                remove = true;
            } else if (chain.retireSerial != 0 && adopted >= chain.retireSerial) {
                if (!chain.retireArmed) {
                    chain.retireArmed = true;
                    chain.retireFrame = now + chain.fadeFrames;
                }

                remove = now >= chain.retireFrame;
            }
        }

        if (!remove) {
            ++index;
            continue;
        }

        ReleaseEffectChain(chain);
        for (uint32 next = index; next + 1 < state.chainCount; ++next) {
            state.chains[next] = state.chains[next + 1];
        }

        --state.chainCount;
        busPlanDirty_ = true;
    }
}

void AudioDeviceContext::ReleasePendingEffects() noexcept {
    // plan에서 빠진 효과를 채택 ACK 뒤 돌려받아 여기서 놓는다(Busy면 다음 묶음에 다시).
    for (usize index = 0; index < releasingEffects_.Size();) {
        auto released = mixer_.ReleaseEffect(releasingEffects_[index]);
        if (!released && released.Error() == ErrorCode::Busy) {
            ++index;
            continue;
        }

        if (released) {
            --liveEffects_;
        } else {
            Log::Error(LogAudioBusEffects, "Mixer effect release failed ({Error})",
                       ErrorCodeName(released.Error()));
        }

        (void)releasingEffects_.TryRemoveAt(index);
    }
}

void AudioDeviceContext::ApplyBusEffectChainOverride(const ControlCommand& command) noexcept {
    BusChainOverride* found = nullptr;
    for (BusChainOverride& entry : chainOverrides_) {
        if (entry.key == command.busKey) {
            found = &entry;
            break;
        }
    }

    if (found == nullptr) {
        // 재정의가 없는 버스의 해제는 할 일이 없다.
        if (!command.effectChain) {
            return;
        }

        // 해제가 모든 버스에 적용된 칸만 다시 쓴다(같은 묶음의 해제 fade가 사라지지 않게).
        for (BusChainOverride& entry : chainOverrides_) {
            if (!entry.chain && entry.settled) {
                found = &entry;
                break;
            }
        }

        if (found == nullptr) {
            if (!chainOverrides_.TryPushBack(BusChainOverride{})) {
                if (!overrideTableWarned_) {
                    overrideTableWarned_ = true;
                    Log::Warning(LogAudioBusEffects,
                                 "Bus effect chain override table is full ({Limit} buses); "
                                 "ignoring the override for bus {Key}",
                                 MaxBusChainOverrides, command.busKey);
                }

                return;
            }

            found = &chainOverrides_[chainOverrides_.Size() - 1];
        }
    }

    found->key = command.busKey;
    found->chain = command.effectChain;
    found->serial = command.effectSerial;
    found->fadeFrames = SecondsToMixFrames(static_cast<double>(command.seconds));
    found->sequence = ++nextOverrideSequence_;
    found->settled = false;
    effectsSyncNeeded_ = true;
}

void AudioDeviceContext::UpdatePresetTable(uint64 serial, const BusEffectValue& value) noexcept {
    PresetUpdate* found = nullptr;
    for (PresetUpdate& update : presetUpdates_) {
        if (update.value.presetKey == value.presetKey) {
            found = &update;
            break;
        }
    }

    if (found == nullptr && !presetUpdates_.TryPushBack(PresetUpdate{})) {
        // 표가 차면 가장 오래된 갱신을 덮는다(그 프리셋의 오래된 스냅숏은 스냅숏 값을 쓴다).
        found = &presetUpdates_[0];
        for (PresetUpdate& update : presetUpdates_) {
            if (update.serial < found->serial) {
                found = &update;
            }
        }

        if (!presetTableWarned_) {
            presetTableWarned_ = true;
            Log::Warning(LogAudioBusEffects,
                         "Bus effect preset update table is full ({Limit} presets); the oldest "
                         "update is forgotten for snapshots made before it",
                         MaxPresetUpdates);
        }
    } else if (found == nullptr) {
        found = &presetUpdates_[presetUpdates_.Size() - 1];
    }

    found->serial = serial;
    found->value = value;
}

void AudioDeviceContext::ApplyUpdateBusEffectPreset(const ControlCommand& command) noexcept {
    // 그 프리셋으로 만든 모든 효과에 값을 게시한다(UE UpdateSettings). kind나 delay 최대 길이가
    // 바뀐 효과만 새로 만든다(3.47.6절).
    if (!command.effectChain || command.effectChain.Get()->count == 0) {
        return;
    }

    const BusEffectValue& value = command.effectChain.Get()->entries[0];
    if (auto valid = ValidateBusEffectValue(value); !valid) {
        Log::Error(LogAudioBusEffects, "Bus effect preset update was rejected ({Error})",
                   ErrorCodeName(valid.Error()));
        return;
    }

    UpdatePresetTable(command.effectSerial, value);
    const audio::AudioEffectParams params = EffectParamsOf(value);

    const auto update = [&](BusEffectState& state) noexcept {
        for (uint32 chain = 0; chain < state.chainCount; ++chain) {
            BusEffectChainState& effects = state.chains[chain];
            for (uint32 index = 0; index < effects.count; ++index) {
                BusEffectSlot& slot = effects.slots[index];
                if (slot.presetKey != value.presetKey) {
                    continue;
                }

                if (SameEffectRow(slot, value)) {
                    if (auto published = mixer_.PublishEffectParams(slot.handle, params);
                        !published) {
                        Log::Error(LogAudioBusEffects, "Bus effect value was rejected ({Error})",
                                   ErrorCodeName(published.Error()));
                    }
                } else {
                    BusEffectSlot replacement;
                    auto made = CreateBusEffect(value, replacement);
                    if (!made) {
                        WarnEffectCreateFailure(value, made.Error());
                        continue;
                    }

                    ForgetSlotConvolution(slot);
                    if (!releasingEffects_.TryPushBack(slot.handle)) {
                        Log::Error(LogAudioBusEffects,
                                   "Bus effect release queue overflowed; an effect leaks");
                    }

                    slot.handle = made.Value();
                    slot.kind = replacement.kind;
                    slot.maximumDelayMs = replacement.maximumDelayMs;
                    slot.convolutionLayout = replacement.convolutionLayout;
                    slot.impulse = replacement.impulse;
                    slot.convolutionPartitions = replacement.convolutionPartitions;
                    slot.convolutionLatency = replacement.convolutionLatency;
                    slot.convolutionOutput = replacement.convolutionOutput;
                    ++stats_.effectRebuilds;
                    busPlanDirty_ = true;
                }

                SetEffectKey(slot, value.keyBusKey);
            }
        }
    };

    for (BusEntry& entry : busEntries_) {
        if (entry.key != 0 && !entry.retiring) {
            update(entry.effects);
        }
    }

    update(masterEffects_);
}

} // namespace rocks
