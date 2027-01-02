#include "AudioEngineSettingsInternal.h"
#include "GraphParameterValues.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/BusEffectPreset.generated.h>
#include <AudioAssets/BusEffectPreset.h>
#include <AudioAssets/ConcurrencyGroup.generated.h>
#include <AudioAssets/ConcurrencyGroup.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/ImpulseResponse.h>
#include <AudioAssets/MixBus.generated.h>
#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlModulator.h>
#include <AudioAssets/MixBus.h>
#include <AudioAssets/MixSnapshot.generated.h>
#include <AudioAssets/MixSnapshot.h>
#include <AudioAssets/ReverbPreset.generated.h>
#include <AudioAssets/ReverbPreset.h>
#include <AudioAssets/SoundCategory.generated.h>
#include <AudioAssets/SoundCategory.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/SoundEffectChain.generated.h>
#include <AudioAssets/SoundEffectChain.h>
#include <AudioAssets/SoundSource.generated.h>
#include <AudioAssets/SoundSource.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>

// 로드한 사운드 에셋을 재생할 수 있게 준비한다(Docs/Design/AudioSystem 3.60.4절).
namespace rocks {

namespace {

// handle이 T(파생 포함)면 그 객체, 다른 형식이면 null이다. 읽기로만 빌려 변경 마커를 올리지 않는다.
// 부르는 쪽이 lease로 객체를 살려 둔다. 오류: 형식과 상관없는 조회 실패(그대로 — 다른 형식으로
// 보지 않는다).
template <class T>
Result<T*> LoadedAssetAs(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), handle);
    if (!borrowed) {
        return borrowed.Error() == ErrorCode::TypeMismatch ? Result<T*>::Success(nullptr)
                                                           : Result<T*>::Failure(borrowed.Error());
    }

    return borrowed.Value().Get();
}

// 데이터를 올릴 객체를 쓰기로 빌린다(encode 고정 중이면 Busy).
template <class T>
Result<T*> WritableAsset(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrowed = registry.ResolveForWrite<T>(registry.OwnerAccess(), handle);
    return borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
}

Result<Span<const uint8>> ReadPackageBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<const Package*>(context)->BulkBytes(ref);
}

} // namespace

Result<void> AudioEngineSubsystem::PrepareLoadedAsset(AssetManager& assets,
                                                      const AssetLease& lease) noexcept {
    // bulk는 lease가 쥔 패키지에서 읽는다. id로 찾으면 그사이 새 판으로 바뀐 에셋의 패키지가
    // 나온다(AssetSystem 22.9절).
    SoundClip* clip = nullptr;
    Package* package = nullptr;
    auto loaded = Result<void>::Success();
    auto opened = assets.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        auto owner = LoadedAssetAs<Package>(registry, lease.Package());
        if (!owner || owner.Value() == nullptr) {
            loaded = Result<void>::Failure(owner ? ErrorCode::StaleHandle : owner.Error());
            return;
        }

        package = owner.Value();

        // 쿠킹 데이터가 없는 에셋은 지나간다(코드로 채운 에셋일 수 있다). 정말 비었으면 재생
        // 스냅숏이 NotReady다.
        const auto load = [&]<class T>(BulkDataRef T::* data, auto&& run) noexcept {
            auto asset = LoadedAssetAs<T>(registry, object);
            if (!asset) {
                loaded = Result<void>::Failure(asset.Error());
                return true;
            }

            if (asset.Value() == nullptr) {
                return false;
            }

            if (!(asset.Value()->*data).IsEmpty()) {
                auto writable = WritableAsset<T>(registry, object);
                loaded =
                    writable ? run(*writable.Value()) : Result<void>::Failure(writable.Error());
            }

            return true;
        };
        // LoadCookedClip은 With를 스스로 열므로 범위 밖에서 부른다.
        (void)(load(&SoundClip::platformData,
                    [&](SoundClip& asset) noexcept {
                        clip = &asset;
                        return Result<void>::Success();
                    }) ||
               load(&SoundGraph::program,
                    [&](SoundGraph& asset) noexcept {
                        return asset.LoadProgram(allocator_, &ReadPackageBulk, package);
                    }) ||
               load(&WaveTableBank::tables,
                    [&](WaveTableBank& asset) noexcept {
                        return asset.LoadTables(allocator_, &ReadPackageBulk, package);
                    }) ||
               load(&ImpulseResponse::samples, [&](ImpulseResponse& asset) noexcept {
                   return asset.LoadSamples(allocator_, &ReadPackageBulk, package);
               }));
    });
    if (!opened) {
        return opened;
    }

    if (clip == nullptr) {
        return loaded;
    }

    return LoadCookedClip(*clip, *package, assets, lease);
}

bool AudioEngineSubsystem::HasPreparedRecord(const AssetManager& assets,
                                             const AssetLease& lease) const noexcept {
    const PreparedAudioData* prepared = preparedAssets_.Find(lease.Asset());
    return prepared != nullptr && prepared->manager == &assets &&
           prepared->object == lease.Object();
}

Result<void> AudioEngineSubsystem::PrepareAudioData(AssetManager& assets,
                                                    const AssetLease& lease) noexcept {
    const AssetId root = lease.Asset();
    // 실패는 모두 여기서 남긴다(부르는 쪽이 결과를 버려도 원인이 보인다).
    const auto fail = [root](AssetId asset, ErrorCode error) noexcept {
        Log::Warning(LogEngineAudio,
                     "The audio data of {Asset}, needed by {Root}, could not be prepared ({Error})",
                     asset, root, ErrorCodeName(error));
        return Result<void>::Failure(error);
    };
    auto own = assets.DuplicateLease(lease);
    if (!own) {
        return fail(root, own.Error());
    }

    // 닿는 에셋을 먼저 모두 모은다(너비 우선, 에셋마다 한 번 — 순환이 있어도 끝난다).
    HashSet<AssetId, SeededHash<AssetId>> seen(allocator_);
    Array<AssetLease> reached(allocator_);
    if (auto added = seen.Add(root); !added) {
        return fail(root, added.Error());
    }

    if (auto pushed = reached.TryPushBack(Move(own.Value())); !pushed) {
        return fail(root, pushed.Error());
    }

    for (usize next = 0; next < reached.Size(); ++next) {
        Array<AssetLease> direct(allocator_);
        if (auto listed = assets.AppendLoadedHardDependencies(reached[next], direct); !listed) {
            return fail(reached[next].Asset(), listed.Error());
        }

        for (AssetLease& dependency : direct) {
            const AssetId asset = dependency.Asset();
            auto added = seen.Add(asset);
            if (!added) {
                return fail(asset, added.Error());
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                continue;
            }

            if (auto pushed = reached.TryPushBack(Move(dependency)); !pushed) {
                return fail(asset, pushed.Error());
            }
        }
    }

    for (const AssetLease& asset : reached) {
        if (auto loaded = PrepareLoadedAsset(assets, asset); !loaded) {
            return fail(asset.Asset(), loaded.Error());
        }
    }

    // 기록하지 못해도 준비는 끝났다. 다음 재생이 의존을 다시 찾을 뿐이다.
    (void)preparedAssets_.InsertOrAssign(root, PreparedAudioData{&assets, lease.Object()});
    return Result<void>::Success();
}

Result<SoundSourceRef> AudioEngineSubsystem::MakeLoadedPlayable(AssetManager& assets,
                                                                const AssetLease& lease) noexcept {
    return MakeLoadedPlayable(assets, lease, allocator_);
}

template <class Asset, class Value, class Make>
Result<Value> AudioEngineSubsystem::MakeLoadedValue(AssetManager& assets, const AssetLease& lease,
                                                    Make make) noexcept {
    using Output = Result<Value>;
    auto source = Result<Asset*>::Success(nullptr);
    auto opened = assets.With(lease, [&](ObjectHandle object) noexcept {
        source = LoadedAssetAs<Asset>(assets.Registry(), object);
    });
    if (!opened || !source) {
        return Output::Failure(opened ? source.Error() : opened.Error());
    }

    if (source.Value() == nullptr) {
        return Output::Failure(ErrorCode::TypeMismatch);
    }

    const auto makeNow = [&]() noexcept -> Output {
        Output made = Output::Failure(ErrorCode::NotFound);
        auto accessed = assets.With(lease, [&](ObjectHandle) noexcept {
            ObjectRegistry& registry = assets.Registry();
            made = make(*source.Value(), registry, registry.OwnerAccess());
        });
        return accessed ? Move(made) : Output::Failure(accessed.Error());
    };

    // 한 번 준비한 에셋은 의존을 다시 찾지 않고 만든다. NotReady면 그 뒤에 하드 참조가
    // 바뀌었을 수 있으므로 지금 참조로 다시 준비한다(3.67.5절).
    if (HasPreparedRecord(assets, lease)) {
        Output made = makeNow();
        if (made || made.Error() != ErrorCode::NotReady) {
            return made;
        }
    }

    if (auto ready = PrepareAudioData(assets, lease); !ready) {
        return Output::Failure(ready.Error());
    }

    return makeNow();
}

Result<SoundSourceRef> AudioEngineSubsystem::MakeLoadedPlayable(AssetManager& assets,
                                                                const AssetLease& lease,
                                                                Allocator& allocator) noexcept {
    return MakeLoadedValue<SoundSource, SoundSourceRef>(
        assets, lease,
        [&](SoundSource& sound, ObjectRegistry& registry,
            const ObjectAccessContext& access) noexcept {
            return sound.MakePlayable(allocator, registry, access);
        });
}

Result<SoundAttenuationRef>
AudioEngineSubsystem::MakeLoadedAttenuation(AssetManager& assets,
                                            const AssetLease& lease) noexcept {
    return MakeLoadedValue<AttenuationSettings, SoundAttenuationRef>(
        assets, lease,
        [this](AttenuationSettings& settings, ObjectRegistry& registry,
               const ObjectAccessContext& access) noexcept {
            return settings.MakeRef(allocator_, registry, access);
        });
}

Result<SoundCategoryChainRef>
AudioEngineSubsystem::MakeLoadedCategory(AssetManager& assets, const AssetLease& lease) noexcept {
    return MakeLoadedValue<SoundCategory, SoundCategoryChainRef>(
        assets, lease,
        [this](SoundCategory& category, ObjectRegistry& registry,
               const ObjectAccessContext& access) noexcept {
            return category.MakeChain(allocator_, registry, access);
        });
}

Result<SoundEffectChainRef>
AudioEngineSubsystem::MakeLoadedEffectChain(AssetManager& assets,
                                            const AssetLease& lease) noexcept {
    return MakeLoadedValue<SoundEffectChain, SoundEffectChainRef>(
        assets, lease,
        [this](SoundEffectChain& chain, ObjectRegistry& registry,
               const ObjectAccessContext& access) noexcept {
            return chain.MakeRef(allocator_, registry, access);
        });
}

Result<SoundConcurrencyEntry>
AudioEngineSubsystem::MakeLoadedConcurrency(AssetManager& assets,
                                            const AssetLease& lease) noexcept {
    return MakeLoadedValue<ConcurrencyGroup, SoundConcurrencyEntry>(
        assets, lease,
        [](ConcurrencyGroup& group, ObjectRegistry&, const ObjectAccessContext&) noexcept {
            return group.MakeEntry();
        });
}

Result<ReverbPresetValue>
AudioEngineSubsystem::MakeLoadedReverbPreset(AssetManager& assets,
                                             const AssetLease& lease) noexcept {
    return MakeLoadedValue<ReverbPreset, ReverbPresetValue>(
        assets, lease,
        [](ReverbPreset& preset, ObjectRegistry& registry,
           const ObjectAccessContext& access) noexcept {
            using Made = Result<ReverbPresetValue>;
            ReverbPresetValue value;
            auto made = preset.MakeValue(value, registry, access);
            return made ? Made::Success(Move(value)) : Made::Failure(made.Error());
        });
}

Result<MixBusRef> AudioEngineSubsystem::MakeLoadedBus(AssetManager& assets,
                                                      const AssetLease& lease) noexcept {
    return MakeLoadedValue<MixBus, MixBusRef>(
        assets, lease,
        [this](MixBus& bus, ObjectRegistry& registry, const ObjectAccessContext& access) noexcept {
            return bus.MakeRef(allocator_, registry, access);
        });
}

Result<soundgraph::SoundGraphClip>
AudioEngineSubsystem::MakeLoadedGraphClip(AssetManager& assets, const AssetLease& lease) noexcept {
    return MakeLoadedValue<SoundClip, soundgraph::SoundGraphClip>(
        assets, lease,
        [this](SoundClip& clip, ObjectRegistry&, const ObjectAccessContext&) noexcept {
            return engine_audio_detail::GraphClipOf(allocator_, &clip);
        });
}

Result<ControlModulatorRef>
AudioEngineSubsystem::MakeLoadedModulator(AssetManager& assets, const AssetLease& lease) noexcept {
    return MakeLoadedValue<ControlModulator, ControlModulatorRef>(
        assets, lease,
        [this](ControlModulator& modulator, ObjectRegistry& registry,
               const ObjectAccessContext& access) noexcept {
            return modulator.MakeRef(allocator_, registry, access);
        });
}

Result<WaveTableBankRef>
AudioEngineSubsystem::MakeLoadedWaveTableBank(AssetManager& assets,
                                              const AssetLease& lease) noexcept {
    return MakeLoadedValue<WaveTableBank, WaveTableBankRef>(
        assets, lease,
        [](WaveTableBank& bank, ObjectRegistry&, const ObjectAccessContext&) noexcept {
            return engine_audio_detail::GraphBankOf(&bank);
        });
}

Result<MixSnapshotRef> AudioEngineSubsystem::MakeLoadedMix(AssetManager& assets,
                                                           const AssetLease& lease) noexcept {
    return MakeLoadedValue<MixSnapshot, MixSnapshotRef>(
        assets, lease,
        [this](MixSnapshot& mix, ObjectRegistry& registry,
               const ObjectAccessContext& access) noexcept {
            return mix.MakeRef(allocator_, registry, access);
        });
}

Result<SharedPtr<const BusEffectValue>>
AudioEngineSubsystem::MakeLoadedBusEffect(AssetManager& assets, const AssetLease& lease) noexcept {
    using Value = SharedPtr<const BusEffectValue>;
    return MakeLoadedValue<BusEffectPreset, Value>(
        assets, lease,
        [this](BusEffectPreset& preset, ObjectRegistry& registry,
               const ObjectAccessContext& access) noexcept {
            auto made = SharedPtr<BusEffectValue>::TryMake(allocator_);
            if (!made) {
                return Result<Value>::Failure(made.Error());
            }

            auto filled = preset.MakeEffectValue(*made.Value().Get(), registry, access);
            return filled ? Result<Value>::Success(Value(Move(made.Value())))
                          : Result<Value>::Failure(filled.Error());
        });
}

Result<BusEffectChainRef> AudioEngineSubsystem::MakeBusEffectChain(
    Span<const SharedPtr<const BusEffectValue>> effects) noexcept {
    using Made = Result<BusEffectChainRef>;
    auto made = SharedPtr<BusEffectChainValue>::TryMake(allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    BusEffectChainValue& chain = *made.Value().Get();
    chain.serial = NextMixBusSerial();
    for (const SharedPtr<const BusEffectValue>& effect : effects) {
        if (!effect) {
            continue;
        }

        if (chain.count >= audio::MaxBusEffects) {
            return Made::Failure(ErrorCode::CapacityExceeded);
        }

        chain.entries[chain.count++] = *effect.Get();
    }

    return Made::Success(BusEffectChainRef(Move(made.Value())));
}

Result<SharedPtr<const TangentCurve>>
AudioEngineSubsystem::MakeLoadedCurve(AssetManager& assets, const AssetLease& lease) noexcept {
    using Value = SharedPtr<const TangentCurve>;
    return MakeLoadedValue<FloatCurveAsset, Value>(
        assets, lease,
        [this](FloatCurveAsset& asset, ObjectRegistry&, const ObjectAccessContext&) noexcept {
            auto made = SharedPtr<TangentCurve>::TryMake(allocator_, allocator_);
            if (!made) {
                return Result<Value>::Failure(made.Error());
            }

            auto copied = made.Value()->TryCopyFrom(asset.curve);
            return copied ? Result<Value>::Success(Value(Move(made.Value())))
                          : Result<Value>::Failure(copied.Error());
        });
}

} // namespace rocks
