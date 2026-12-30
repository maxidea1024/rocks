#include "ComponentAudioAssets.h"
#include "ValueRange.h"

#include <AudioAssets/BusEffectPreset.generated.h>
#include <AudioAssets/MixBus.generated.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/ReverbZoneComponent.generated.h>
#include <EngineAudio/ReverbZoneComponent.h>
#include <EngineAudio/ZoneBusOverride.generated.h>
#include <EngineAudio/ZoneBusSend.generated.h>

// ReverbZoneComponent의 에셋 참조다(Docs/Design/AudioSystem 3.63.9절 AU11d): 프리셋, 버스 효과
// 교체, 버스 send. 에셋 하나가 준비될 때마다 재생 값 하나를 만들어 그 자리에 두고, 한 종류의 로드가
// 모두 끝나면 영역 값을 짜서 다시 등록한다.
namespace rocks {

using engine_audio_detail::IsAudioAssetLoading;
using engine_audio_detail::ReadSharedValue;
using engine_audio_detail::ReleaseAudioAsset;
using engine_audio_detail::RequestAudioAsset;

namespace {

// 영역 slot 범위 안의 자리다.
constexpr uint32 PresetSlot = ComponentReverbZoneAssetSlotFirst;
constexpr uint32 OverrideBusSlotFirst = PresetSlot + 1;
constexpr uint32 OverrideEffectSlotFirst = OverrideBusSlotFirst + MaxZoneBusOverrides;
constexpr uint32 OverrideEffectSlotCount = MaxZoneBusOverrides * audio::MaxBusEffects;
constexpr uint32 SendBusSlotFirst = OverrideEffectSlotFirst + OverrideEffectSlotCount;
constexpr uint32 SendCurveSlotFirst = SendBusSlotFirst + MaxZoneBusSends;
static_assert(SendCurveSlotFirst + MaxZoneBusSends ==
                  ComponentReverbZoneAssetSlotFirst + ComponentReverbZoneAssetSlotCount,
              "each asset of a reverb zone needs its own asset slot");

// 목록에서 실제로 쓰는 앞쪽 수다. 읽은 데이터가 상한을 넘으면 Warning을 남긴다.
uint32 UsedCount(usize size, uint32 limit, const char* what) noexcept {
    if (size > limit) {
        Log::Warning(LogEngineAudio,
                     "Reverb zone lists {Count} {What}; only the first {Limit} are used", size,
                     what, limit);
    }

    return static_cast<uint32>(math::Min(size, static_cast<usize>(limit)));
}

uint32 Limited(usize size, uint32 limit) noexcept {
    return static_cast<uint32>(math::Min(size, static_cast<usize>(limit)));
}

template <class T>
Result<Array<T>> CloneList(Span<const T> values, Allocator& allocator) noexcept {
    using Made = Result<Array<T>>;
    Array<T> copies(allocator);
    for (const T& value : values) {
        auto copy = value.TryClone(allocator);
        if (!copy) {
            return Made::Failure(copy.Error());
        }

        if (auto added = copies.TryPushBack(Move(copy.Value())); !added) {
            return Made::Failure(added.Error());
        }
    }

    return Made::Success(Move(copies));
}

bool SameEntry(const ZoneBusOverride& a, const ZoneBusOverride& b) noexcept {
    if (a.crossfadeTime != b.crossfadeTime || !(a.bus == b.bus) ||
        a.effects.Size() != b.effects.Size()) {
        return false;
    }

    for (usize index = 0; index < a.effects.Size(); ++index) {
        if (!(a.effects[index] == b.effects[index])) {
            return false;
        }
    }

    return true;
}

bool SameEntry(const ZoneBusSend& a, const ZoneBusSend& b) noexcept {
    return a.listenerInside == b.listenerInside && a.bus == b.bus && a.levelCurve == b.levelCurve &&
           static_cast<const MixBusSendSettings&>(a) == b;
}

template <class T>
bool SameList(Span<const T> a, Span<const T> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!SameEntry(a[index], b[index])) {
            return false;
        }
    }

    return true;
}

// 준비된 값을 컴포넌트에 넣는다(실패면 Warning 뒤 빈 값). 컴포넌트가 사라졌으면 할 일이 없다.
template <class Value, class Apply>
void Deliver(const ComponentAssetReady& ready, Result<Value> value, Apply apply) noexcept {
    if (engine_audio_detail::KeepsCurrentAudioAsset(ready, value)) {
        return;
    }

    if (!value) {
        engine_audio_detail::WarnAudioAssetFailed(ready, value.Error());
    }

    (void)ready.world->With<ReverbZoneComponent>(
        ready.component, [&](ReverbZoneComponent& component) noexcept {
            apply(component, value ? Move(value.Value()) : Value{});
        });
}

Result<MixBusRef> ReadBus(const ComponentAssetReady& ready) noexcept {
    return ReadSharedValue<MixBusRef>(ready, [](AudioEngineSubsystem& engine, AssetManager& assets,
                                                const AssetLease& lease) noexcept {
        return engine.MakeLoadedBus(assets, lease);
    });
}

} // namespace

Result<ZoneBusOverride> ZoneBusOverride::TryClone(Allocator& allocator) const noexcept {
    using Made = Result<ZoneBusOverride>;
    ZoneBusOverride copy(allocator);
    copy.crossfadeTime = crossfadeTime;
    if (auto assigned = copy.bus.TryAssign(bus); !assigned) {
        return Made::Failure(assigned.Error());
    }

    for (const SoftObjectRef<BusEffectPreset>& effect : effects) {
        auto cloned = effect.TryClone(allocator);
        if (!cloned) {
            return Made::Failure(cloned.Error());
        }

        if (auto added = copy.effects.TryPushBack(Move(cloned.Value())); !added) {
            return Made::Failure(added.Error());
        }
    }

    return Made::Success(Move(copy));
}

Result<ZoneBusSend> ZoneBusSend::TryClone(Allocator& allocator) const noexcept {
    using Made = Result<ZoneBusSend>;
    ZoneBusSend copy(allocator);
    static_cast<MixBusSendSettings&>(copy) = *this;
    copy.listenerInside = listenerInside;
    if (auto assigned = copy.bus.TryAssign(bus); !assigned) {
        return Made::Failure(assigned.Error());
    }

    if (auto assigned = copy.levelCurve.TryAssign(levelCurve); !assigned) {
        return Made::Failure(assigned.Error());
    }

    return Made::Success(Move(copy));
}

Result<void> ReverbZoneComponent::OnRegister() noexcept {
    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

    RequestPreset();
    RequestBusOverrides();
    RequestBusSends();
    awaitingFirstLoad_ = true;
    return Result<void>::Success();
}

void ReverbZoneComponent::OnUnregister() noexcept {
    ReleaseAudioAsset(*this, PresetSlot);
    DropBusOverrideAssets();
    DropBusSendAssets();
    if (presetFromAsset_) {
        preset_.Reset();
        presetFromAsset_ = false;
    }

    if (overridesFromAssets_) {
        for (ZoneBusOverrideValue& value : overrides_) {
            value = ZoneBusOverrideValue{};
        }

        overrideCount_ = 0;
        overridesFromAssets_ = false;
    }

    if (sendsFromAssets_) {
        for (ZoneBusSendValue& value : sends_) {
            value = ZoneBusSendValue{};
        }

        sendCount_ = 0;
        sendsFromAssets_ = false;
    }

    awaitingFirstLoad_ = false;
    // 마지막으로 낸 값도 에셋에서 온 참조를 쥔다.
    sent_ = ReverbZoneValue{};
    SceneComponent::OnUnregister();
}

Result<void>
ReverbZoneComponent::SetPresetAsset(const SoftObjectRef<ReverbPreset>& preset) noexcept {
    if (presetAsset_ == preset && (presetFromAsset_ || IsAudioAssetLoading(*this, PresetSlot))) {
        return Result<void>::Success();
    }

    if (auto assigned = presetAsset_.TryAssign(preset); !assigned) {
        return assigned;
    }

    RestartPresetLoad();
    return Result<void>::Success();
}

Result<void>
ReverbZoneComponent::SetBusOverrideAssets(Span<const ZoneBusOverride> overrides) noexcept {
    bool fits = overrides.Size() <= MaxZoneBusOverrides;
    for (const ZoneBusOverride& entry : overrides) {
        fits = fits && entry.effects.Size() <= audio::MaxBusEffects;
    }

    if (!fits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 같은 목록이면 다시 로드하지 않는다. 효과 사슬이 새로 만들어지면 crossfade가 다시 들린다.
    if ((overridesFromAssets_ || AreBusOverridesLoading()) &&
        SameList(BusOverrideAssets(), overrides)) {
        return Result<void>::Success();
    }

    auto copies = CloneList(overrides, *allocator_);
    if (!copies) {
        return Result<void>::Failure(copies.Error());
    }

    busOverrideAssets_ = Move(copies.Value());
    RestartBusOverrideLoad();
    return Result<void>::Success();
}

Result<void> ReverbZoneComponent::SetBusSendAssets(Span<const ZoneBusSend> sends) noexcept {
    if (sends.Size() > MaxZoneBusSends) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if ((sendsFromAssets_ || AreBusSendsLoading()) && SameList(BusSendAssets(), sends)) {
        return Result<void>::Success();
    }

    auto copies = CloneList(sends, *allocator_);
    if (!copies) {
        return Result<void>::Failure(copies.Error());
    }

    busSendAssets_ = Move(copies.Value());
    RestartBusSendLoad();
    return Result<void>::Success();
}

bool ReverbZoneComponent::IsAssetLoadPending() const noexcept {
    return IsAudioAssetLoading(*this, PresetSlot) || AreBusOverridesLoading() ||
           AreBusSendsLoading();
}

bool ReverbZoneComponent::AwaitsFirstLoad() noexcept {
    awaitingFirstLoad_ = awaitingFirstLoad_ && IsAssetLoadPending();
    return awaitingFirstLoad_;
}

bool ReverbZoneComponent::AreBusOverridesLoading() const noexcept {
    const uint32 count = Limited(busOverrideAssets_.Size(), MaxZoneBusOverrides);
    for (uint32 index = 0; index < count; ++index) {
        if (IsAudioAssetLoading(*this, OverrideBusSlotFirst + index)) {
            return true;
        }

        const uint32 effects =
            Limited(busOverrideAssets_[index].effects.Size(), audio::MaxBusEffects);
        for (uint32 effect = 0; effect < effects; ++effect) {
            if (IsAudioAssetLoading(*this, OverrideEffectSlotFirst + index * audio::MaxBusEffects +
                                               effect)) {
                return true;
            }
        }
    }

    return false;
}

bool ReverbZoneComponent::AreBusSendsLoading() const noexcept {
    const uint32 count = Limited(busSendAssets_.Size(), MaxZoneBusSends);
    for (uint32 index = 0; index < count; ++index) {
        if (IsAudioAssetLoading(*this, SendBusSlotFirst + index) ||
            IsAudioAssetLoading(*this, SendCurveSlotFirst + index)) {
            return true;
        }
    }

    return false;
}

void ReverbZoneComponent::DropBusOverrideAssets() noexcept {
    for (uint32 index = 0; index < MaxZoneBusOverrides; ++index) {
        ReleaseAudioAsset(*this, OverrideBusSlotFirst + index);
        loadedOverrideBuses_[index] = MixBusRef{};
    }

    for (uint32 index = 0; index < OverrideEffectSlotCount; ++index) {
        ReleaseAudioAsset(*this, OverrideEffectSlotFirst + index);
        loadedEffects_[index] = SharedPtr<const BusEffectValue>{};
    }
}

void ReverbZoneComponent::DropBusSendAssets() noexcept {
    for (uint32 index = 0; index < MaxZoneBusSends; ++index) {
        ReleaseAudioAsset(*this, SendBusSlotFirst + index);
        ReleaseAudioAsset(*this, SendCurveSlotFirst + index);
        loadedSendBuses_[index] = MixBusRef{};
        loadedSendCurves_[index] = SharedPtr<const TangentCurve>{};
    }
}

void ReverbZoneComponent::RequestPreset() noexcept {
    RequestAudioAsset(*this, PresetSlot, presetAsset_, &OnPresetReady);
}

void ReverbZoneComponent::RequestBusOverrides() noexcept {
    const uint32 count = UsedCount(busOverrideAssets_.Size(), MaxZoneBusOverrides, "bus overrides");
    for (uint32 index = 0; index < count; ++index) {
        const ZoneBusOverride& entry = busOverrideAssets_[index];
        RequestAudioAsset(*this, OverrideBusSlotFirst + index, entry.bus, &OnOverrideBusReady);
        const uint32 effects =
            UsedCount(entry.effects.Size(), audio::MaxBusEffects, "effects of a bus override");
        for (uint32 effect = 0; effect < effects; ++effect) {
            RequestAudioAsset(*this,
                              OverrideEffectSlotFirst + index * audio::MaxBusEffects + effect,
                              entry.effects[effect], &OnOverrideEffectReady);
        }
    }
}

void ReverbZoneComponent::RequestBusSends() noexcept {
    const uint32 count = UsedCount(busSendAssets_.Size(), MaxZoneBusSends, "bus sends");
    for (uint32 index = 0; index < count; ++index) {
        const ZoneBusSend& entry = busSendAssets_[index];
        RequestAudioAsset(*this, SendBusSlotFirst + index, entry.bus, &OnSendBusReady);
        if (entry.levelMethod == MixBusSendLevelMethod::DistanceCurve) {
            RequestAudioAsset(*this, SendCurveSlotFirst + index, entry.levelCurve,
                              &OnSendCurveReady);
        }
    }
}

void ReverbZoneComponent::RestartPresetLoad() noexcept {
    ReleaseAudioAsset(*this, PresetSlot);
    if (IsRegistered()) {
        RequestPreset();
    }

    // 로드하는 동안 등록한 영역은 옛 프리셋을 쓴다.
    if (!IsAudioAssetLoading(*this, PresetSlot)) {
        preset_.Reset();
        presetFromAsset_ = false;
        RefreshAfterEdit();
    }
}

void ReverbZoneComponent::RestartBusOverrideLoad() noexcept {
    DropBusOverrideAssets();
    if (IsRegistered()) {
        RequestBusOverrides();
    }

    BuildBusOverrides();
}

void ReverbZoneComponent::RestartBusSendLoad() noexcept {
    DropBusSendAssets();
    if (IsRegistered()) {
        RequestBusSends();
    }

    BuildBusSends();
}

// 아래 다섯은 요청한 에셋을 지금 참조와 대조한다. 늦게 끝난 옛 요청이 바뀐 참조 자리에 들어가지
// 않게 한다(EngineRuntime ERD64).
void ReverbZoneComponent::OnPresetReady(const ComponentAssetReady& ready) noexcept {
    using Value = Optional<ReverbPresetValue>;
    const auto made = ReadSharedValue<ReverbPresetValue>(
        ready,
        [](AudioEngineSubsystem& engine, AssetManager& assets, const AssetLease& lease) noexcept {
            return engine.MakeLoadedReverbPreset(assets, lease);
        });
    Deliver(ready,
            made ? Result<Value>::Success(Value(made.Value()))
                 : Result<Value>::Failure(made.Error()),
            [&](ReverbZoneComponent& component, Value value) noexcept {
                if (component.presetAsset_.asset == ready.asset) {
                    component.presetFromAsset_ = value.HasValue();
                    component.preset_ = Move(value);
                    component.RefreshAfterEdit();
                }
            });
}

void ReverbZoneComponent::OnOverrideBusReady(const ComponentAssetReady& ready) noexcept {
    Deliver(ready, ReadBus(ready), [&](ReverbZoneComponent& component, MixBusRef bus) noexcept {
        const uint32 index = ready.slot - OverrideBusSlotFirst;
        if (index < component.busOverrideAssets_.Size() &&
            component.busOverrideAssets_[index].bus.asset == ready.asset) {
            component.loadedOverrideBuses_[index] = Move(bus);
            component.BuildBusOverrides();
        }
    });
}

void ReverbZoneComponent::OnOverrideEffectReady(const ComponentAssetReady& ready) noexcept {
    using Value = SharedPtr<const BusEffectValue>;
    Deliver(ready,
            ReadSharedValue<Value>(ready,
                                   [](AudioEngineSubsystem& engine, AssetManager& assets,
                                      const AssetLease& lease) noexcept {
                                       return engine.MakeLoadedBusEffect(assets, lease);
                                   }),
            [&](ReverbZoneComponent& component, Value value) noexcept {
                const uint32 position = ready.slot - OverrideEffectSlotFirst;
                const uint32 index = position / audio::MaxBusEffects;
                const uint32 effect = position % audio::MaxBusEffects;
                if (index < component.busOverrideAssets_.Size() &&
                    effect < component.busOverrideAssets_[index].effects.Size() &&
                    component.busOverrideAssets_[index].effects[effect].asset == ready.asset) {
                    component.loadedEffects_[position] = Move(value);
                    component.BuildBusOverrides();
                }
            });
}

void ReverbZoneComponent::OnSendBusReady(const ComponentAssetReady& ready) noexcept {
    Deliver(ready, ReadBus(ready), [&](ReverbZoneComponent& component, MixBusRef bus) noexcept {
        const uint32 index = ready.slot - SendBusSlotFirst;
        if (index < component.busSendAssets_.Size() &&
            component.busSendAssets_[index].bus.asset == ready.asset) {
            component.loadedSendBuses_[index] = Move(bus);
            component.BuildBusSends();
        }
    });
}

void ReverbZoneComponent::OnSendCurveReady(const ComponentAssetReady& ready) noexcept {
    using Value = SharedPtr<const TangentCurve>;
    Deliver(ready,
            ReadSharedValue<Value>(ready,
                                   [](AudioEngineSubsystem& engine, AssetManager& assets,
                                      const AssetLease& lease) noexcept {
                                       return engine.MakeLoadedCurve(assets, lease);
                                   }),
            [&](ReverbZoneComponent& component, Value value) noexcept {
                const uint32 index = ready.slot - SendCurveSlotFirst;
                if (index < component.busSendAssets_.Size() &&
                    component.busSendAssets_[index].levelCurve.asset == ready.asset) {
                    component.loadedSendCurves_[index] = Move(value);
                    component.BuildBusSends();
                }
            });
}

void ReverbZoneComponent::BuildBusOverrides() noexcept {
    if (AreBusOverridesLoading()) {
        return;
    }

    const AudioWorldSubsystem* audio = Subsystem();
    AudioEngineSubsystem* engine = audio != nullptr ? audio->EngineAudio() : nullptr;
    uint32 used = 0;
    const uint32 count = Limited(busOverrideAssets_.Size(), MaxZoneBusOverrides);
    for (uint32 index = 0; index < count; ++index) {
        const float crossfade = busOverrideAssets_[index].crossfadeTime;
        const SharedPtr<const BusEffectValue>* effects =
            &loadedEffects_[index * audio::MaxBusEffects];
        uint32 effectCount = 0;
        for (uint32 effect = 0; effect < audio::MaxBusEffects; ++effect) {
            effectCount += effects[effect] ? 1u : 0u;
        }

        // 버스나 효과가 없는 항목은 바꿀 것이 없다(실패한 로드는 이미 알렸다).
        if (engine == nullptr || !loadedOverrideBuses_[index] || effectCount == 0) {
            continue;
        }

        if (!engine_audio_detail::IsFiniteInRange(crossfade, 0.0f, NumericLimits<float>::Max())) {
            Log::Warning(LogEngineAudio,
                         "Reverb zone bus override {Index} is skipped: the crossfade time is "
                         "invalid",
                         index);
            continue;
        }

        auto chain = engine->MakeBusEffectChain(
            Span<const SharedPtr<const BusEffectValue>>(effects, audio::MaxBusEffects));
        if (!chain) {
            Log::Warning(LogEngineAudio, "Reverb zone bus override {Index} is skipped ({Error})",
                         index, ErrorCodeName(chain.Error()));
            continue;
        }

        overrides_[used].bus = loadedOverrideBuses_[index];
        overrides_[used].chain = Move(chain.Value());
        overrides_[used].crossfadeSeconds = crossfade;
        ++used;
    }

    overrideCount_ = used;
    for (uint32 index = used; index < MaxZoneBusOverrides; ++index) {
        overrides_[index] = ZoneBusOverrideValue{};
    }

    overridesFromAssets_ = used != 0;
    RefreshAfterEdit();
}

void ReverbZoneComponent::BuildBusSends() noexcept {
    if (AreBusSendsLoading()) {
        return;
    }

    uint32 used = 0;
    const uint32 count = Limited(busSendAssets_.Size(), MaxZoneBusSends);
    for (uint32 index = 0; index < count; ++index) {
        if (!loadedSendBuses_[index]) {
            continue;
        }

        const ZoneBusSend& entry = busSendAssets_[index];
        ZoneBusSendValue value;
        value.listenerInside = entry.listenerInside;
        static_cast<MixBusSendSettings&>(value.send) = entry;
        value.send.bus = loadedSendBuses_[index];
        value.send.levelCurve = loadedSendCurves_[index];
        if (auto valid = ValidateMixBusSendValue(value.send); !valid) {
            Log::Warning(LogEngineAudio, "Reverb zone bus send {Index} is skipped ({Error})", index,
                         ErrorCodeName(valid.Error()));
            continue;
        }

        sends_[used++] = Move(value);
    }

    sendCount_ = used;
    for (uint32 index = used; index < MaxZoneBusSends; ++index) {
        sends_[index] = ZoneBusSendValue{};
    }

    sendsFromAssets_ = used != 0;
    RefreshAfterEdit();
}

void ReverbZoneComponent::RefreshAfterEdit() noexcept {
    if (auto refreshed = RefreshZone(); !refreshed) {
        Log::Warning(LogEngineAudio, "Reverb zone could not be updated ({Error})",
                     ErrorCodeName(refreshed.Error()));
    }
}

} // namespace rocks
