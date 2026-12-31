#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <StaticLighting/LevelLightingSearch.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include "LevelLightingRegistryInternal.h"
#include "LightingValiditySerial.h"

// 등록부의 유효성 판정이다(Docs/Design/Ignis 14.9.10절). 에디터 데이터 빌드에만 있다.
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace {

// keys에 sorted(LightBakeKeyLess 순)의 키가 하나라도 있는지다.
bool LevelLightingHasAnyKey(Span<const LightBakeKey> keys,
                            Span<const LightBakeKey> sorted) noexcept {
    for (const LightBakeKey& key : keys) {
        const usize at = algo::LowerBound(sorted, key, &LightBakeKeyLess);
        if (at < sorted.Size() && sorted[at] == key) {
            return true;
        }
    }

    return false;
}

// table의 인스턴스나 볼륨이 sorted의 광원을 하나라도 쓰는지다.
bool LevelLightingUsesAnyLight(const LightingValidityTable& table,
                               Span<const LightBakeKey> sorted) noexcept {
    for (const LightmapInstanceEntry& entry : table.Instances()) {
        if (LevelLightingHasAnyKey(entry.relevantStaticLights.View(), sorted)) {
            return true;
        }
    }

    for (const VolumeLightmapEntry& entry : table.Volumes()) {
        if (LevelLightingHasAnyKey(entry.data.includedStaticLights.View(), sorted)) {
            return true;
        }
    }

    return false;
}

} // namespace

#endif

Result<void> LevelLightingRegistry::UpdateValidity() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (notifying_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (closed_ || world_ == nullptr) {
        return Result<void>::Success();
    }

    // 끝난 굽기의 것은 게시한 판을 기다린다. 세션은 끝날 때 늘 자기 표지를 취소한다.
    if (preview_.Get() != nullptr && !isPreviewFinishing_ && preview_->IsCancelled()) {
        EndPreview();
    }

    ++stats_.validityUpdates;
    LightingValidityProvider* provider = GetLightingValidityProvider();
    const uint64 serial = LightingValiditySerial();
    const uint64 revision = provider != nullptr ? provider->Revision() : 0;
    const bool reset = serial != validitySerial_ || revision != validityRevision_ ||
                       (provider != nullptr && levelsChanged_);
    validitySerial_ = serial;
    validityRevision_ = revision;
    levelsChanged_ = false;
    // 광원 답은 지난 자료를 무효로 본 것과 함께 바뀌어야 한다. 표지가 바뀌면 모두 다시 본다.
    if (const bool outdatedChanged = UpdateOutdated(provider); reset || outdatedChanged) {
        for (usize index = 0; index < data_.Size(); ++index) {
            LevelData& data = *data_[index];
            for (LightAnswer& answer : data.tables.lightAnswers) {
                answer = LightAnswer::Unknown;
            }

            data.validityChanged = data.state == DataState::Registered;
        }
    } else if (provider != nullptr) {
        UpdateLightAnswers(*provider);
    }

    UpdatePreviewPublishes();
    NotifyValidity();
#endif
    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA

bool LevelLightingRegistry::UpdateOutdated(LightingValidityProvider* provider) noexcept {
    bool changed = false;
    for (usize index = 0; index < data_.Size(); ++index) {
        LevelData& data = *data_[index];
        if (data.state != DataState::Registered || data.part != nullptr) {
            continue;
        }

        const LightingValidityTable* table =
            provider != nullptr ? provider->FindTable(data.asset) : nullptr;
        bool isOutdated = data.isOutdated && provider != nullptr;
        // 테이블이 없으면(다시 읽는 중이거나 파일을 읽지 못한다) 앞의 답을 둔다. 지문 정의 버전이
        // 달라도 견준다.
        if (table != nullptr) {
            isOutdated = !(table->PublishId() == data.tables.publishId);
            // 기다리는 동안 또 구웠으면 처음부터 센다.
            if (isOutdated && !(table->PublishId() == data.awaitedPublishId)) {
                data.awaitedPublishId = table->PublishId();
                data.outdatedUpdates = 0;
            }
        }

        if (isOutdated != data.isOutdated) {
            data.isOutdated = isOutdated;
            data.outdatedUpdates = 0;
            changed = true;
        }

        // 새 판을 읽는 중이면 세지 않는다. 큰 atlas의 쿠킹은 이 수보다 오래 걸릴 수 있고, 요청은
        // 반드시 끝난다.
        if (!isOutdated || data.nextSerial != 0 || data.outdatedUpdates > MaxOutdatedUpdates) {
            continue;
        }

        if (++data.outdatedUpdates > MaxOutdatedUpdates) {
            Log::Warning(LogLevelLightingRegistry,
                         "The newly baked version of lighting data {Asset} of level {Level} did "
                         "not arrive after {Updates} updates; the level is drawn unbuilt until "
                         "it does",
                         data.asset.value, data.levelAsset.value, MaxOutdatedUpdates);
        }
    }

    return changed;
}

const LightingValidityTable*
LevelLightingRegistry::FindUsableTable(LightingValidityProvider& provider,
                                       const LevelData& data) const noexcept {
    const LightingValidityTable* table = provider.FindTable(data.asset);
    return table != nullptr && table->FingerprintVersion() == provider.FingerprintVersion()
               ? table
               : nullptr;
}

bool LevelLightingRegistry::RefreshLightComponents() noexcept {
    const uint64 revision = world_->LightRevision();
    if (lightComponentsBuilt_ && lightRevision_ == revision) {
        return true;
    }

    lightComponents_.Clear();
    lightComponentsBuilt_ = false;
    ++stats_.lightScans;
    bool failed = false;
    auto add = [&](ObjectHandle component) noexcept {
        if (failed || world_->IsPendingDestroy(component) ||
            !world_->Resolve<LightComponent>(component)) {
            return;
        }

        auto key = MakeLightBakeKey(*world_, allocator_, component);
        if (!key) {
            failed = key.Error() == ErrorCode::OutOfMemory;
            return;
        }

        failed = !lightComponents_.InsertOrAssign(LevelLightingKeyGuid(key.Value()), component);
    };
    world_->ForEachActor([&](ObjectHandle actor) noexcept {
        (void)world_->With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                add(component);
            }
        });
    });
    if (failed) {
        lightComponents_.Clear();
        return false;
    }

    lightRevision_ = revision;
    lightComponentsBuilt_ = true;
    return true;
}

bool LevelLightingRegistry::FindLightComponent(const LightBakeKey& key,
                                               ObjectHandle& out) noexcept {
    out = ObjectHandle{};
    if (!RefreshLightComponents()) {
        return false;
    }

    // 광원이 빠져도 LightRevision은 오르지 않는다. 장부에 없거나 파괴 대기면 없는 광원이다.
    const ObjectHandle* found = lightComponents_.Find(LevelLightingKeyGuid(key));
    if (found != nullptr && !world_->GetOwningActor(*found).IsNull() &&
        !world_->IsPendingDestroy(*found)) {
        out = *found;
    }

    return true;
}

LevelLightingRegistry::LightAnswer
LevelLightingRegistry::JudgeLight(LightingValidityProvider& provider, const LevelData& data,
                                  usize light) noexcept {
    const LightBakeKey& key = data.Lights()[light].key;
    ObjectHandle component;
    if (!FindLightComponent(key, component)) {
        return LightAnswer::Unknown;
    }

    const LightingValidityTable* table = FindUsableTable(provider, data);
    // 항목이 올라 있으면 그 Level은 열려 있다. 구울 때 있던 Level 인스턴스까지 다 있으면 지워진
    // 광원이고(11.3절), 아니면 빠진 인스턴스의 광원일 수 있다.
    if (component.IsNull()) {
        const bool isDeleted =
            table != nullptr && !CanLightBeUnloaded() && AreBakedInstancesPresent(*table);
        return isDeleted ? LightAnswer::Invalid : LightAnswer::Unknown;
    }

    const LightBakeLightEntry* judged = table != nullptr ? table->FindLight(key) : nullptr;
    if (judged == nullptr) {
        return LightAnswer::Unknown;
    }

    return provider.IsLightValid(*world_, component, *judged) ? LightAnswer::Valid
                                                              : LightAnswer::Invalid;
}

bool LevelLightingRegistry::IsLightEntryValid(LightingValidityProvider& provider, LevelData& data,
                                              usize light) noexcept {
    LightAnswer& answer = data.tables.lightAnswers[light];
    if (answer == LightAnswer::Unknown) {
        answer = JudgeLight(provider, data, light);
    }

    return answer != LightAnswer::Invalid;
}

bool LevelLightingRegistry::AreLightsValid(LightingValidityProvider& provider,
                                           const LightingValidityTable& asking,
                                           Span<const LightBakeKey> lights) noexcept {
    for (const LightBakeKey& light : lights) {
        if (!IsRelevantLightValid(provider, asking, light)) {
            return false;
        }
    }

    return true;
}

bool LevelLightingRegistry::IsRelevantLightValid(LightingValidityProvider& provider,
                                                 const LightingValidityTable& asking,
                                                 const LightBakeKey& light) noexcept {
    // 줄의 순서는 14.9.10절 "관련 광원 판정" 표와 같다.
    if (const LightBakeLightFound found = FindLight(light); found.IsFound()) {
        LevelData& data = *FindData(found.level);
        if (data.isOutdated) {
            return false;
        }

        return IsLightEntryValid(provider, data,
                                 static_cast<usize>(found.entry - data.Lights().Data()));
    }

    if (stats_.pending != 0) {
        return true;
    }

    ObjectHandle component;
    if (!FindLightComponent(light, component)) {
        return true;
    }

    return component.IsNull() && (CanLightBeUnloaded() || !AreBakedLevelsPresent(asking));
}

bool LevelLightingRegistry::CanLightBeUnloaded() const noexcept {
    // 편집 World는 셀로 나누지 않고 모두 편입한다.
    if (world_->Kind() == WorldKind::Editor) {
        return false;
    }

    const auto isStreaming = world_->With<WorldSettings>(
        world_->LevelWorldSettings(world_->MainLevel()),
        [](const WorldSettings& settings) noexcept { return settings.streaming.enabled; });
    return isStreaming && isStreaming.Value();
}

bool LevelLightingRegistry::AreBakedLevelsPresent(const LightingValidityTable& table) noexcept {
    for (const Guid& baked : table.BakedLevels()) {
        bool present = false;
        world_->ForEachLevel([&](ObjectHandle level) noexcept {
            const auto pending = world_->IsLevelPendingDestroy(level);
            const auto instance = world_->GetLevelInstanceGuid(level);
            const auto asset = world_->GetLevelAsset(level);
            // 셀은 주 Level의 일부라 Level로 세지 않는다.
            const auto cell = world_->GetLevelStreamingCell(level);
            const bool isWhole = pending && !pending.Value() && instance &&
                                 instance.Value() == Guid{} && cell &&
                                 cell.Value() == NoStreamingCell;
            present = present || (isWhole && asset && asset.Value().value == baked);
        });
        if (!present) {
            return false;
        }
    }

    return true;
}

bool LevelLightingRegistry::AreBakedInstancesPresent(
    const LightingValidityTable& table) const noexcept {
    for (const Guid& baked : table.BakedLevelInstances()) {
        bool present = false;
        for (const InstanceLevel& instance : instanceLevels_) {
            present = present || instance.guid == baked;
        }

        if (!present) {
            return false;
        }
    }

    return true;
}

void LevelLightingRegistry::UpdateLightAnswers(LightingValidityProvider& provider) noexcept {
    Array<LightBakeKey> flipped(allocator_);
    // 뒤집힌 키를 담지 못하면 모든 자료에 알린다.
    bool all = false;
    for (usize index = 0; index < data_.Size(); ++index) {
        LevelData& data = *data_[index];
        if (data.state != DataState::Registered) {
            continue;
        }

        for (usize light = 0; light < data.tables.lightAnswers.Size(); ++light) {
            LightAnswer& answer = data.tables.lightAnswers[light];
            // 모름은 아무도 묻지 않았거나 유효로 답한 것이다.
            if (answer == LightAnswer::Unknown) {
                continue;
            }

            // 이번에 판정할 수 없으면 앞선 답을 둔다.
            const LightAnswer judged = JudgeLight(provider, data, light);
            if (judged == LightAnswer::Unknown || judged == answer) {
                continue;
            }

            answer = judged;
            // 관련 광원으로 쓰는 곳이 없어도 광원 자신의 그리기가 바뀐다.
            data.validityChanged = true;
            if (!flipped.TryPushBack(data.Lights()[light].key)) {
                all = true;
            }
        }
    }

    if (!all && flipped.IsEmpty()) {
        return;
    }

    algo::Sort(flipped.View(), &LightBakeKeyLess);
    const Span<const LightBakeKey> sorted(flipped.Data(), flipped.Size());
    for (usize index = 0; index < data_.Size(); ++index) {
        LevelData& data = *data_[index];
        if (data.state != DataState::Registered) {
            continue;
        }

        const LightingValidityTable* table = FindUsableTable(provider, data);
        data.validityChanged = data.validityChanged || all ||
                               (table != nullptr && LevelLightingUsesAnyLight(*table, sorted));
    }
}

void LevelLightingRegistry::NotifyValidity() noexcept {
    bool notified = false;
    for (usize index = 0; index < data_.Size(); ++index) {
        LevelData& data = *data_[index];
        if (!data.validityChanged) {
            continue;
        }

        data.validityChanged = false;
        notified = true;
        ++changeRevision_;
        ++volumeRevision_;
        if (!data.isCell) {
            Notify(data.level, LevelLightingChange::ValidityChanged);
        }
    }

    // 인스턴스 Level의 결과는 주 Level 자료에 있다(9.6절). 셀은 자기 몫이 있어도 여기서 알린다.
    if (notified) {
        NotifyInstanceLevels(LevelLightingChange::ValidityChanged);
    }
}

#endif

} // namespace rocks
