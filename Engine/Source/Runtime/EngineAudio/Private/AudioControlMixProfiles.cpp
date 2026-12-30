#include "AudioEngineSettingsInternal.h"
#include "AudioModulationState.h"
#include "ControlBatch.h"

#include <AssetRuntime/AssetManager.h>
#include <AudioAssets/Modulation/ControlBus.generated.h>
#include <AudioAssets/Modulation/ControlBus.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlMix.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/ControlMixProfile.h>
#include <EngineAudio/ControlMixProfileStage.h>
#include <EngineAudio/ControlMixProfiles.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>

// 컨트롤 믹스 프로필의 엔진 쪽이다(Docs/Design/AudioSystem 3.65.3절, UE SaveMixToProfile·
// LoadMixFromProfile). 켜진 믹스의 지금 값은 제어 쪽에만 있어 저장은 명령을 보내고 답을 받아
// 끝낸다.
namespace rocks {

namespace {

// 단계마다 자기 attack으로 옮긴다(UE UpdateMix의 기본값).
constexpr float KeepStageFade = -1.0f;

template <class T>
Result<T*> ResidentAs(AssetManager& assets, AssetId asset) noexcept {
    auto object = assets.FindLoadedObject(asset, {});
    if (!object) {
        return Result<T*>::Failure(object.Error());
    }

    ObjectRegistry& registry = assets.Registry();
    auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), object.Value());
    return borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
}

ControlModulatorRef BusOfMix(const ControlMixData& mix, AssetId bus) noexcept {
    for (uint32 index = 0; index < mix.stageCount; ++index) {
        if (mix.stages[index].bus->asset == bus) {
            return mix.stages[index].bus;
        }
    }

    return {};
}

// 저장할 단계를 모은다. 에셋이 아닌 버스는 다시 찾을 수 없어 뺀다.
template <class Stage, class ReadBus>
Result<void> CollectStages(const ControlMixData& mix, const Stage* stages, uint32 count,
                           ReadBus readBus, Array<ControlMixProfileStage>& out) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        const Stage& stage = stages[index];
        const AssetId bus = readBus(stage);
        if (bus.IsNull()) {
            Log::Warning(LogEngineAudio,
                         "A stage of control mix {Mix} uses a control bus that is not an asset; it "
                         "is not saved to the profile",
                         mix.Name());
            continue;
        }

        if (auto pushed = out.TryPushBack({.bus = bus,
                                           .value = stage.value,
                                           .attackSeconds = stage.attackSeconds,
                                           .releaseSeconds = stage.releaseSeconds});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void>
AudioEngineSubsystem::SaveControlMixProfile(const ControlMixRef& mix, uint32 index,
                                            ControlMixProfileCallback callback) noexcept {
    if (!mix || mix->asset.IsNull() || index > MaxControlMixProfileIndex) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!accepting_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (boundSettings_ == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto ready = CheckControlMixProfileStorage(*boundSettings_); !ready) {
        return ready;
    }

    if (auto started = StartModulationState(); !started) {
        return started;
    }

    Array<ModulationState::ProfileSave>& saves = modulation_->profileSaves;
    if (saves.Size() >= engine_audio_detail::MaxMixCaptures) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 명령을 보낸 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    if (auto reserved = saves.TryReserve(engine_audio_detail::MaxMixCaptures); !reserved) {
        return reserved;
    }

    engine_audio_detail::ModulationCommand command;
    command.type = engine_audio_detail::ModulationCommandType::CaptureMix;
    command.mix = mix;
    command.activation = modulation_->nextProfileSave;
    if (auto pushed = PushModulationCommand(command); !pushed) {
        return pushed;
    }

    ++modulation_->nextProfileSave;
    ModulationState::ProfileSave save;
    save.request = command.activation;
    save.mix = mix;
    save.index = index;
    save.callback = Move(callback);
    if (auto kept = saves.TryPushBack(Move(save)); !kept) {
        return kept;
    }

    if (suspended_) {
        FinishControlMixProfileSavesInBackground();
    }

    return Result<void>::Success();
}

void AudioEngineSubsystem::CollectMixCaptures(const ControlBatch& batch) noexcept {
    for (const engine_audio_detail::ModulationMixCapture& capture : batch.modulationMixCaptures) {
        for (ModulationState::ProfileSave& save : modulation_->profileSaves) {
            if (save.request == capture.request) {
                save.capture = capture;
                save.answered = true;
                break;
            }
        }
    }
}

void AudioEngineSubsystem::FinishControlMixProfileSaves(bool stopping) noexcept {
    // callback이 새로 청한 저장은 아직 답이 없으므로 여기서 멈춘다. 끄는 중에는 새로 받지 않는다.
    while (modulation_ != nullptr && !modulation_->profileSaves.IsEmpty() &&
           (stopping || modulation_->profileSaves[0].answered)) {
        ModulationState::ProfileSave save = Move(modulation_->profileSaves[0]);
        (void)modulation_->profileSaves.TryRemoveAt(0, 1);
        Result<void> saved = Result<void>::Failure(ErrorCode::Cancelled);
        if (save.answered && boundSettings_ != nullptr) {
            const ControlMixData& mix = *save.mix;
            Array<ControlMixProfileStage> stages(allocator_);
            saved =
                save.capture.active
                    ? CollectStages(
                          mix, save.capture.stages, save.capture.stageCount,
                          [](const engine_audio_detail::ModulationMixCaptureStage& stage) noexcept {
                              return stage.bus;
                          },
                          stages)
                    : CollectStages(
                          mix, mix.stages, mix.stageCount,
                          [](const ControlMixStageValue& stage) noexcept {
                              return stage.bus->asset;
                          },
                          stages);
            if (saved) {
                saved = StoreControlMixProfile(*boundSettings_, platform::PhysicalFileSystem(),
                                               mix.asset, save.index, stages.View());
            }
        }

        const ErrorCode error = saved ? ErrorCode::None : saved.Error();
        if (saved) {
            Log::Info(LogEngineAudio, "Control mix {Mix} was saved to profile {Index}",
                      save.mix->Name(), save.index);
        } else {
            Log::Error(LogEngineAudio,
                       "Control mix {Mix} could not be saved to profile {Index} ({Error})",
                       save.mix->Name(), save.index, ErrorCodeName(error));
        }

        if (save.callback) {
            save.callback(error);
        }
    }
}

Result<ControlMixRef> AudioEngineSubsystem::LoadControlMixProfile(const ControlMixRef& mix,
                                                                  uint32 index,
                                                                  bool activate) noexcept {
    using Loaded = Result<ControlMixRef>;
    if (!mix || mix->asset.IsNull() || index > MaxControlMixProfileIndex) {
        return Loaded::Failure(ErrorCode::InvalidArgument);
    }

    if (boundSettings_ == nullptr) {
        return Loaded::Failure(ErrorCode::Unsupported);
    }

    const ControlMixProfile* profile = FindControlMixProfile(*boundSettings_, mix->asset, index);
    if (profile == nullptr) {
        return Loaded::Failure(ErrorCode::NotFound);
    }

    if (profile->stages.Size() > MaxControlMixStages) {
        return Loaded::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<ControlMixData>::TryMake(allocator_, *mix);
    if (!made) {
        return Loaded::Failure(made.Error());
    }

    ControlMixData& data = *made.Value();
    data.serial = NextControlModulationSerial();
    data.stageCount = 0;
    for (ControlMixStageValue& stage : data.stages) {
        stage = ControlMixStageValue{};
    }

    for (const ControlMixProfileStage& saved : profile->stages) {
        ControlModulatorRef bus = BusOfMix(*mix, saved.bus);
        if (!bus && assets_ != nullptr) {
            AssetManager& assets = assets_->Manager();
            if (auto resident = ResidentAs<ControlBus>(assets, saved.bus)) {
                auto ref = resident.Value()->MakeRef(allocator_, assets.Registry(),
                                                     assets.Registry().OwnerAccess());
                if (!ref) {
                    return Loaded::Failure(ref.Error());
                }

                bus = ref.Value();
            }
        }

        if (!bus) {
            Log::Warning(LogEngineAudio,
                         "Profile {Index} of control mix {Mix} names control bus {Bus}, which is "
                         "not loaded; the stage is skipped",
                         index, mix->Name(), saved.bus);
            continue;
        }

        data.stages[data.stageCount++] = {.bus = Move(bus),
                                          .value = saved.value,
                                          .attackSeconds = saved.attackSeconds,
                                          .releaseSeconds = saved.releaseSeconds};
    }

    if (auto valid = ValidateControlMixData(data); !valid) {
        Log::Error(LogEngineAudio,
                   "Profile {Index} of control mix {Mix} has values that cannot be used ({Error})",
                   index, mix->Name(), ErrorCodeName(valid.Error()));
        return Loaded::Failure(valid.Error());
    }

    ControlMixRef loaded(Move(made.Value()));
    const Result<void> applied = activate ? ActivateControlMix(loaded)
                                 : IsControlMixActive(loaded->key)
                                     ? UpdateControlMix(loaded, KeepStageFade)
                                     : Result<void>::Success();
    return applied ? Loaded::Success(Move(loaded)) : Loaded::Failure(applied.Error());
}

Result<void> AudioEngineSubsystem::DeleteControlMixProfile(AssetId mix, uint32 index) noexcept {
    return boundSettings_ != nullptr
               ? EraseControlMixProfile(*boundSettings_, platform::PhysicalFileSystem(), mix, index)
               : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<ControlMixRef> AudioEngineSubsystem::FindControlMix(StringView text) const noexcept {
    using Found = Result<ControlMixRef>;
    auto asset = ResolveSoundAsset(text);
    if (!asset) {
        return Found::Failure(asset.Error());
    }

    if (assets_ != nullptr) {
        AssetManager& assets = assets_->Manager();
        auto resident = ResidentAs<ControlMix>(assets, asset.Value());
        if (resident) {
            return resident.Value()->MakeRef(allocator_, assets.Registry(),
                                             assets.Registry().OwnerAccess());
        }

        if (resident.Error() == ErrorCode::TypeMismatch) {
            return Found::Failure(ErrorCode::TypeMismatch);
        }
    }

    if (modulation_ != nullptr) {
        for (const ModulationState::ActiveMix& active : modulation_->mixes) {
            if (active.live && active.data->asset == asset.Value()) {
                return Found::Success(active.data);
            }
        }
    }

    return Found::Failure(ErrorCode::NotReady);
}

} // namespace rocks
