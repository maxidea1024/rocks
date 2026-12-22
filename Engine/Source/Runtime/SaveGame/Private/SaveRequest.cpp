#include "SaveRequest.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Platform/Atomics.h>
#include "SaveGameLog.h"

// 저장 요청의 실행과 결과 전달이다(Docs/Design/SaveGame.ko.md SV-D5·SV-D12·SV-D13).
namespace rocks {

void SaveRequest::Execute(SaveSlotStore& store) noexcept {
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&skip_) != 0) {
        skipped_ = true;
    } else {
        Run(store);
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&finished_, 1u);
}

bool SaveRequest::IsFinished() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&finished_) != 0;
}

void SaveRequest::Deliver() noexcept {
    if (skipped_ || cancelled_) {
        Cancel();
    } else {
        // 놓은 요청도 Publish를 부른다. 받는 쪽이 없는 저장 실패를 로그로 남기기 위해서다.
        delivered_ = true;
        Publish();
    }

    ReleaseContent();
}

void SaveRequest::Cancel() noexcept {
    delivered_ = true;
    SkipIfOptional();
    PublishError(ErrorCode::Cancelled);
}

void SaveRequest::Drop() noexcept {
    SkipIfOptional();
    ClearCallback();
}

bool SaveRequest::CreatesIn(const ObjectRegistry& registry) const noexcept {
    static_cast<void>(registry);
    return false;
}

bool SaveRequest::MustComplete() const noexcept {
    return false;
}

void SaveRequest::CancelIfOptional() noexcept {
    if (!MustComplete()) {
        cancelled_ = true;
        SkipIfOptional();
    }
}

void SaveRequest::SkipIfOptional() noexcept {
    if (!MustComplete()) {
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&skip_, 1u);
    }
}

SaveWriteRequest::SaveWriteRequest(const SaveSlotKey& slot, const SaveDescription& description,
                                   Array<uint8>&& content, SaveWrittenCallback&& callback) noexcept
    : SaveRequestOf(Move(callback)), slot_(slot), description_(description),
      content_(Move(content)), outcome_(Result<SaveWriteOutcome>::Failure(ErrorCode::Cancelled)) {
}

bool SaveWriteRequest::MustComplete() const noexcept {
    return true;
}

void SaveWriteRequest::Run(SaveSlotStore& store) noexcept {
    outcome_ = store.Write(slot_, description_, content_.View());
}

void SaveWriteRequest::Publish() noexcept {
    if (!outcome_) {
        if (!HasCallback()) {
            Log::Error(LogSaveGame, "The save slot '{Slot}' could not be saved: {Error}",
                       slot_.Name(), ErrorCodeName(outcome_.Error()));
        }
    } else if (outcome_.Value().previousDamaged) {
        Log::Warning(LogSaveGame,
                     "The previous save of the slot '{Slot}' was damaged and was replaced. The "
                     "older backup was kept",
                     slot_.Name());
    } else if (outcome_.Value().previousUnreadable) {
        Log::Warning(LogSaveGame,
                     "The previous save of the slot '{Slot}' could not be read and was not kept "
                     "as a backup",
                     slot_.Name());
    }

    if (outcome_ && outcome_.Value().notDurable) {
        Log::Warning(LogSaveGame,
                     "The save slot '{Slot}' was saved but the storage did not confirm it. A "
                     "power loss may bring back the previous save",
                     slot_.Name());
    }

    Send(Move(outcome_));
}

void SaveWriteRequest::ReleaseContent() noexcept {
    content_.Empty();
}

SaveReadRequest::SaveReadRequest(Allocator& allocator, ObjectRegistry& registry,
                                 const SaveSlotKey& slot, const SaveDataLoadOptions& options,
                                 SaveLoadedCallback&& callback) noexcept
    : SaveRequestOf(Move(callback)), allocator_(allocator), registry_(registry), slot_(slot),
      options_(options), content_(allocator),
      outcome_(Result<SaveReadOutcome>::Failure(ErrorCode::Cancelled)) {
}

bool SaveReadRequest::CreatesIn(const ObjectRegistry& registry) const noexcept {
    return &registry_ == &registry;
}

void SaveReadRequest::Run(SaveSlotStore& store) noexcept {
    outcome_ = store.Read(slot_, content_);
}

void SaveReadRequest::Publish() noexcept {
    // 놓은 읽기는 객체를 만들지 않는다. Registry가 이미 없을 수도 있다.
    if (!HasCallback()) {
        return;
    }

    // World 정리가 시작됐지만 아직 파괴되지 않았다(보유가 남아 기다리는 중). 새 객체를 받지 않는다.
    if (registry_.IsClosed()) {
        PublishError(ErrorCode::Cancelled);
        return;
    }

    // 엔진은 프레임 시작 작업을 엔진 객체의 문맥에서 부른다. 객체를 만들 Registry의 문맥으로
    // 바꾸고, 콜백도 그 안에서 불러 받은 객체를 바로 쓸 수 있게 한다.
    ObjectAccessScope scope(registry_.OwnerAccess());
    if (!outcome_) {
        Send(Result<LoadedSave>::Failure(outcome_.Error()));
        return;
    }

    LoadedSave loaded(allocator_);
    loaded.description = outcome_.Value().header.description;
    loaded.restoredFromBackup = outcome_.Value().restoredFromBackup;
    if (loaded.restoredFromBackup) {
        Log::Warning(LogSaveGame,
                     "The save slot '{Slot}' was missing or damaged and was loaded from its backup",
                     slot_.Name());
    }

    auto data = DecodeSaveData(registry_, registry_.OwnerAccess(), loaded.description,
                               content_.View(), options_, allocator_, &loaded.issues);
    if (!data) {
        Send(Result<LoadedSave>::Failure(data.Error()));
        return;
    }

    loaded.data = Move(data.Value());
    Send(Result<LoadedSave>::Success(Move(loaded)));
}

void SaveReadRequest::ReleaseContent() noexcept {
    content_.Empty();
}

SaveExistsRequest::SaveExistsRequest(const SaveSlotKey& slot, SaveFoundCallback&& callback) noexcept
    : SaveRequestOf(Move(callback)), slot_(slot),
      outcome_(Result<bool>::Failure(ErrorCode::Cancelled)) {
}

void SaveExistsRequest::Run(SaveSlotStore& store) noexcept {
    outcome_ = store.Exists(slot_);
}

void SaveExistsRequest::Publish() noexcept {
    Send(Move(outcome_));
}

SaveDeleteRequest::SaveDeleteRequest(const SaveSlotKey& slot, SaveFoundCallback&& callback) noexcept
    : SaveRequestOf(Move(callback)), slot_(slot),
      outcome_(Result<bool>::Failure(ErrorCode::Cancelled)) {
}

bool SaveDeleteRequest::MustComplete() const noexcept {
    return true;
}

void SaveDeleteRequest::Run(SaveSlotStore& store) noexcept {
    outcome_ = store.Delete(slot_);
}

void SaveDeleteRequest::Publish() noexcept {
    if (!outcome_ && !HasCallback()) {
        Log::Error(LogSaveGame, "The save slot '{Slot}' could not be deleted: {Error}",
                   slot_.Name(), ErrorCodeName(outcome_.Error()));
    }

    Send(Move(outcome_));
}

SaveListRequest::SaveListRequest(Allocator& allocator, uint32 user,
                                 SaveListCallback&& callback) noexcept
    : SaveRequestOf(Move(callback)), user_(user), slots_(allocator),
      outcome_(Result<void>::Failure(ErrorCode::Cancelled)) {
}

void SaveListRequest::Run(SaveSlotStore& store) noexcept {
    outcome_ = store.List(user_, slots_);
}

void SaveListRequest::Publish() noexcept {
    using Out = Result<Array<SaveSlotInfo>>;
    Send(outcome_ ? Out::Success(Move(slots_)) : Out::Failure(outcome_.Error()));
}

} // namespace rocks
