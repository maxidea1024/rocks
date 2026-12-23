#include <SaveGame/SaveGameSubsystem.h>

#include <Config/ConfigContext.h>
#include <Core/App/ProcessCommandLine.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Time/DateTime.h>
#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <SaveGame/FileSaveSlotStore.h>
#include <World/World.h>
#include "SaveGameLog.h"
#include "SaveGameSettings.h"
#include "SaveRequest.h"
#include "SaveRequestQueue.h"

// 저장 Subsystem이다(Docs/Design/SaveGame.ko.md 6절).
namespace rocks {

EngineSubsystemType SaveGameSubsystem::Type() noexcept {
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<SaveGameSubsystem>();
    type.name = "SaveGame";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<SaveGameSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

SaveGameSubsystem::SaveGameSubsystem(Allocator& allocator) noexcept : allocator_(allocator) {
}

SaveGameSubsystem::~SaveGameSubsystem() {
    // 종료 단계를 거치지 않은 파괴다(초기화 실패). 받은 저장이 있으면 끝낸다.
    if (queue_) {
        static_cast<void>(queue_->Close());
    }
}

Result<void> SaveGameSubsystem::ResolveDirectory(Engine& engine, String& out) const noexcept {
    SaveDirectoryInputs inputs;
    inputs.configured = save_game_detail::DirectoryVar.Get();
    inputs.projectDirectory = engine.Settings()->ProjectDirectory();
    inputs.applicationName = engine.Settings()->ProjectName();
    inputs.release = IsReleaseBuild;

    // 없으면 비워 둔다. 그 폴더가 필요한 경우에만 ResolveSaveDirectory가 실패한다.
    String userData(allocator_);
    if (auto found = UserDataDirectory(userData); found) {
        inputs.userDataDirectory = userData.View();
    }

    if (inputs.applicationName.IsEmpty() && ProcessCommandLine::IsCaptured()) {
        if (auto name = Path::BaseFileName(ProcessCommandLine::Get().ExecutablePath()); name) {
            inputs.applicationName = name.Value();
        }
    }

    return ResolveSaveDirectory(inputs, out);
}

Result<void> SaveGameSubsystem::Initialize(Engine& engine) noexcept {
    if (engine.Settings() == nullptr) {
        Log::Error(LogSaveGame, "SaveGame requires an engine config context");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto fail = [](StringView stage, ErrorCode error) noexcept {
        Log::Error(LogSaveGame, "SaveGame initialization failed at {Stage}: {Error}", stage,
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    };

    String directory(allocator_);
    if (auto resolved = ResolveDirectory(engine, directory); !resolved) {
        return fail("save directory", resolved.Error());
    }

    auto store = UniquePtr<FileSaveSlotStore>::TryMake(allocator_, platform::PhysicalFileSystem(),
                                                       allocator_);
    if (!store) {
        return fail("save store", store.Error());
    }

    if (auto ready = store.Value()->Initialize(directory.View()); !ready) {
        return fail("save store", ready.Error());
    }

    auto queue = UniquePtr<SaveRequestQueue>::TryMake(allocator_, allocator_, *store.Value());
    if (!queue) {
        return fail("save queue", queue.Error());
    }

    if (auto started = queue.Value()->Start(); !started) {
        return fail("save thread", started.Error());
    }

    store_ = Move(store.Value());
    queue_ = Move(queue.Value());
    return Result<void>::Success();
}

void SaveGameSubsystem::OnFrameBegin(Engine&) noexcept {
    queue_->DeliverFinished();
}

void SaveGameSubsystem::OnWorldDestroyed(Engine&, World& world) noexcept {
    queue_->CancelLoadsInto(world.Objects());
}

Result<void> SaveGameSubsystem::CompleteInFlightWork(Engine&) noexcept {
    return queue_->Close();
}

void SaveGameSubsystem::Deinitialize(Engine&) noexcept {
    // 시작에 실패한 엔진은 CompleteInFlightWork 없이 정리한다.
    static_cast<void>(queue_->Close());
}

Result<void> SaveGameSubsystem::SubmitSave(ObjectRegistry& registry, ObjectHandle data,
                                           const SaveSlot& slot, SaveWrittenCallback&& callback,
                                           SaveTicket* ticket) noexcept {
    auto key = SaveSlotKey::TryMake(slot);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    Array<uint8> content(allocator_);
    SaveDescription description;
    {
        // 다른 Registry의 문맥 안에서 불러도 된다(결과 콜백은 엔진 객체의 문맥에서 온다).
        ObjectAccessScope scope(registry.OwnerAccess());
        if (auto encoded =
                EncodeSaveData(registry, registry.OwnerAccess(), data, content, description);
            !encoded) {
            return encoded;
        }
    }

    description.savedAt = DateTime::UtcNow();
    auto submitted =
        Submit<SaveWriteRequest>(key.Value(), description, Move(content), Move(callback));
    if (!submitted) {
        return Result<void>::Failure(submitted.Error());
    }

    if (ticket != nullptr) {
        *ticket = Move(submitted.Value());
    }

    return Result<void>::Success();
}

template <class Request, class... Args>
Result<SaveTicket> SaveGameSubsystem::Submit(Args&&... args) noexcept {
    if (!queue_) {
        return Result<SaveTicket>::Failure(ErrorCode::ShuttingDown);
    }

    auto made = SharedPtr<Request>::TryMake(allocator_, Forward<Args>(args)...);
    if (!made) {
        return Result<SaveTicket>::Failure(made.Error());
    }

    SharedPtr<SaveRequest> request = Move(made.Value());
    if (auto queued = queue_->Submit(request); !queued) {
        return Result<SaveTicket>::Failure(queued.Error());
    }

    return Result<SaveTicket>::Success(SaveTicket(Move(request)));
}

Result<SaveTicket> SaveGameSubsystem::Save(ObjectRegistry& registry, ObjectHandle data,
                                           const SaveSlot& slot,
                                           SaveWrittenCallback&& callback) noexcept {
    if (!callback) {
        return Result<SaveTicket>::Failure(ErrorCode::InvalidArgument);
    }

    SaveTicket ticket;
    if (auto saved = SubmitSave(registry, data, slot, Move(callback), &ticket); !saved) {
        return Result<SaveTicket>::Failure(saved.Error());
    }

    return Result<SaveTicket>::Success(Move(ticket));
}

Result<void> SaveGameSubsystem::Save(ObjectRegistry& registry, ObjectHandle data,
                                     const SaveSlot& slot) noexcept {
    return SubmitSave(registry, data, slot, {}, nullptr);
}

Result<SaveTicket> SaveGameSubsystem::Load(ObjectRegistry& registry, const SaveSlot& slot,
                                           const SaveDataLoadOptions& options,
                                           SaveLoadedCallback&& callback) noexcept {
    auto key = SaveSlotKey::TryMake(slot);
    if (!key || !callback) {
        return Result<SaveTicket>::Failure(ErrorCode::InvalidArgument);
    }

    // 끝나는 World의 취소 콜백이 같은 World로 다시 읽으려 할 수 있다. 받아 두면 World가 사라진 뒤에
    // 객체를 만들게 된다.
    if (registry.IsClosed()) {
        return Result<SaveTicket>::Failure(ErrorCode::ShuttingDown);
    }

    return Submit<SaveReadRequest>(allocator_, registry, key.Value(), options, Move(callback));
}

Result<SaveTicket> SaveGameSubsystem::Exists(const SaveSlot& slot,
                                             SaveFoundCallback&& callback) noexcept {
    auto key = SaveSlotKey::TryMake(slot);
    if (!key || !callback) {
        return Result<SaveTicket>::Failure(ErrorCode::InvalidArgument);
    }

    return Submit<SaveExistsRequest>(key.Value(), Move(callback));
}

Result<SaveTicket> SaveGameSubsystem::Delete(const SaveSlot& slot,
                                             SaveFoundCallback&& callback) noexcept {
    auto key = SaveSlotKey::TryMake(slot);
    if (!key || !callback) {
        return Result<SaveTicket>::Failure(ErrorCode::InvalidArgument);
    }

    return Submit<SaveDeleteRequest>(key.Value(), Move(callback));
}

Result<SaveTicket> SaveGameSubsystem::List(uint32 user, SaveListCallback&& callback) noexcept {
    if (!callback) {
        return Result<SaveTicket>::Failure(ErrorCode::InvalidArgument);
    }

    return Submit<SaveListRequest>(allocator_, user, Move(callback));
}

Result<void> SaveGameSubsystem::Flush() noexcept {
    return queue_ ? queue_->Flush() : Result<void>::Failure(ErrorCode::ShuttingDown);
}

StringView SaveGameSubsystem::Directory() const noexcept {
    return store_ ? store_->Root() : StringView();
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::SaveGameSubsystem)
