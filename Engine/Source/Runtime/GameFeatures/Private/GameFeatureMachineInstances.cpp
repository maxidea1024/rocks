#include "GameFeatureMachine.h"
#include "GameFeaturesLog.h"

#include <Core/Error.h>

// 켜진 기능과 게임(GameInstance)을 잇는다(Docs/Design/ModularGameplay 6.7절).
namespace rocks::detail {

Result<void> GameFeatureMachine::AddInstance(GameFeatureInstance& instance) noexcept {
    if (running_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 기능을 켜는 길이 할당에 실패하지 않게 자리를 먼저 잡는다.
    const usize needed = instances_.Size() + 1;
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        if (auto reserved = record->instances.TryReserve(needed); !reserved) {
            return reserved;
        }
    }

    if (auto listed = instances_.TryPushBack(&instance); !listed) {
        return listed;
    }

    running_ = true;
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        // 끄는 중인 기능은 이미 다른 instance에서 나갔다.
        if (record->state != GameFeatureState::Active || record->step != GameFeatureStep::None) {
            continue;
        }

        usize failed = 0;
        if (auto joined = Join(*record, instance, failed); !joined) {
            Log::Error(LogGameFeatures,
                       "{Feature} does not work in the game that just started: action {Action} "
                       "failed ({Error})",
                       record->name.View(), failed, ErrorCodeName(joined.Error()));
        }
    }

    running_ = false;
    return Result<void>::Success();
}

void GameFeatureMachine::ChangeInstanceNetMode(GameFeatureInstance& instance) noexcept {
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        if (!record->instances.Contains(&instance)) {
            continue;
        }

        for (const UniquePtr<GameFeatureActionRun>& run : record->runs) {
            run->OnInstanceNetModeChanged(instance);
        }
    }
}

void GameFeatureMachine::RemoveInstance(GameFeatureInstance& instance) noexcept {
    for (usize index = records_.Size(); index-- > 0;) {
        GameFeatureRecord& record = Record(index);
        for (usize at = record.instances.Size(); at-- > 0;) {
            if (record.instances[at] == &instance) {
                Leave(record, instance, record.runs.Size());
                (void)record.instances.TryRemoveAt(at);
            }
        }
    }

    for (usize at = instances_.Size(); at-- > 0;) {
        if (instances_[at] == &instance) {
            (void)instances_.TryRemoveAt(at);
        }
    }
}

Result<void> GameFeatureMachine::Join(GameFeatureRecord& record, GameFeatureInstance& instance,
                                      usize& failed) noexcept {
    for (usize at = 0; at < record.runs.Size(); ++at) {
        if (auto added = record.runs[at]->OnInstanceAdded(instance); !added) {
            Leave(record, instance, at);
            failed = at;
            return added;
        }
    }

    return record.instances.TryPushBack(&instance);
}

void GameFeatureMachine::Leave(GameFeatureRecord& record, GameFeatureInstance& instance,
                               usize count) noexcept {
    for (usize at = count; at-- > 0;) {
        record.runs[at]->OnInstanceRemoved(instance);
    }
}

void GameFeatureMachine::LeaveAll(GameFeatureRecord& record) noexcept {
    while (!record.instances.IsEmpty()) {
        GameFeatureInstance& instance = *record.instances.Last();
        (void)record.instances.TryPopBack();
        Leave(record, instance, record.runs.Size());
    }
}

} // namespace rocks::detail
