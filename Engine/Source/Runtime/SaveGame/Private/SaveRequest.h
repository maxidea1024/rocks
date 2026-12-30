#pragma once

#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <SaveGame/SaveGameSubsystem.h>
#include <SaveGame/SaveSlotStore.h>

namespace rocks {

// 줄에 선 요청 하나다. 게임 스레드가 만들고, IO 스레드가 Run을 한 번 부르고, 게임 스레드가
// Deliver로 결과를 전한다. IO 스레드는 Finish를 끝낸 뒤 이 객체를 만지지 않는다. 그 전까지 만지는
// 것은 저장소에 넘길 입력과 결과 칸뿐이고, 콜백과 Registry는 게임 스레드만 만진다.
class ROCKS_SAVEGAME_API SaveRequest {
public:
    SaveRequest() noexcept = default;
    virtual ~SaveRequest() = default;
    SaveRequest(const SaveRequest&) = delete;
    SaveRequest& operator=(const SaveRequest&) = delete;

    // IO 스레드: 저장소 일을 하고 끝났음을 알린다.
    void Execute(SaveSlotStore& store) noexcept;

    // 어느 스레드에서나: Execute가 끝났는지다. 참이면 결과 칸을 게임 스레드가 읽어도 된다.
    bool IsFinished() const noexcept;

    // 게임 스레드: 결과를 콜백에 한 번 전한다. 이미 전했거나 놓았으면 결과만 정리한다. 전제:
    // IsFinished.
    void Deliver() noexcept;

    // 게임 스레드: 콜백에 Cancelled를 전하고 관심을 끊는다. 아직 끝나지 않은 요청에도 부를 수 있다.
    void Cancel() noexcept;

    // 게임 스레드: 콜백을 부르지 않고 놓는다(티켓을 놓음).
    void Drop() noexcept;

    // 게임 스레드: 엔진이 끝날 때 부른다. 읽기는 이미 끝났어도 Deliver가 Cancelled를 전하고, 아직
    // 시작하지 않았으면 건너뛴다. 저장과 지우기는 그대로다. 결과가 IO 스레드의 빠르기에 달리지 않게
    // 하기 위해서다.
    void CancelIfOptional() noexcept;

    bool IsDelivered() const noexcept {
        return delivered_;
    }

    // 결과로 registry에 객체를 만드는 요청인지다.
    virtual bool CreatesIn(const ObjectRegistry& registry) const noexcept;

    // 엔진이 끝날 때 끝까지 해야 하는 일인지다. 거짓이면(읽기) 건너뛸 수 있다.
    virtual bool MustComplete() const noexcept;

protected:
    // IO 스레드에서 저장소를 부른다. 건너뛴 요청에는 부르지 않는다.
    virtual void Run(SaveSlotStore& store) noexcept = 0;
    // 결과를 콜백에 넘긴다. 콜백이 비었으면 남길 로그만 남긴다.
    virtual void Publish() noexcept = 0;
    // 콜백에 error를 넘긴다. 콜백이 비었으면 아무것도 하지 않는다.
    virtual void PublishError(ErrorCode error) noexcept = 0;
    // 콜백을 비운다. 콜백이 쥔 것을 게임 스레드에서 놓기 위해서다.
    virtual void ClearCallback() noexcept = 0;
    // 다 쓴 내용의 메모리를 놓는다. 끝난 티켓이 오래 살아도 저장 내용을 붙잡지 않게 Deliver가
    // 마지막에 부른다.
    virtual void ReleaseContent() noexcept {
    }

private:
    // 시작하지 않은 읽기를 건너뛰게 한다.
    void SkipIfOptional() noexcept;

    // 0·1이다. IO 스레드가 release로 쓰고 게임 스레드가 acquire로 읽는다.
    uint32 finished_ = 0;
    // 0·1이다. 게임 스레드가 쓰고 IO 스레드가 읽는다. 늦게 보여도 헛일을 한 번 할 뿐이다.
    uint32 skip_ = 0;
    bool skipped_ = false;
    // CancelIfOptional이 정했다. 게임 스레드만 만진다.
    bool cancelled_ = false;
    bool delivered_ = false;
};

// 결과 타입이 T인 요청의 콜백과 결과다.
template <class T>
class SaveRequestOf : public SaveRequest {
public:
    explicit SaveRequestOf(Function<void(Result<T>&&)>&& callback) noexcept
        : callback_(Move(callback)) {
    }

protected:
    void PublishError(ErrorCode error) noexcept final {
        Send(Result<T>::Failure(error));
    }

    void ClearCallback() noexcept final {
        callback_.Reset();
    }

    bool HasCallback() const noexcept {
        return static_cast<bool>(callback_);
    }

    // 콜백을 비운 뒤 부른다. 그래서 콜백 안에서 티켓을 놓아도 실행 중인 콜백이 사라지지 않는다.
    void Send(Result<T>&& result) noexcept {
        if (!callback_) {
            return;
        }

        Function<void(Result<T>&&)> callback = Move(callback_);
        callback(Move(result));
    }

private:
    Function<void(Result<T>&&)> callback_;
};

class ROCKS_SAVEGAME_API SaveWriteRequest final : public SaveRequestOf<SaveWriteOutcome> {
public:
    SaveWriteRequest(const SaveSlotKey& slot, const SaveDescription& description,
                     Array<uint8>&& content, SaveWrittenCallback&& callback) noexcept;
    bool MustComplete() const noexcept override;

protected:
    void Run(SaveSlotStore& store) noexcept override;
    void Publish() noexcept override;
    void ReleaseContent() noexcept override;

private:
    SaveSlotKey slot_;
    SaveDescription description_;
    Array<uint8> content_;
    Result<SaveWriteOutcome> outcome_;
};

class ROCKS_SAVEGAME_API SaveReadRequest final : public SaveRequestOf<LoadedSave> {
public:
    SaveReadRequest(Allocator& allocator, ObjectRegistry& registry, const SaveSlotKey& slot,
                    const SaveDataLoadOptions& options, SaveLoadedCallback&& callback) noexcept;
    bool CreatesIn(const ObjectRegistry& registry) const noexcept override;

protected:
    void Run(SaveSlotStore& store) noexcept override;
    void Publish() noexcept override;
    void ReleaseContent() noexcept override;

private:
    Allocator& allocator_;
    ObjectRegistry& registry_;
    SaveSlotKey slot_;
    SaveDataLoadOptions options_;
    Array<uint8> content_;
    Result<SaveReadOutcome> outcome_;
};

class ROCKS_SAVEGAME_API SaveExistsRequest final : public SaveRequestOf<bool> {
public:
    SaveExistsRequest(const SaveSlotKey& slot, SaveFoundCallback&& callback) noexcept;

protected:
    void Run(SaveSlotStore& store) noexcept override;
    void Publish() noexcept override;

private:
    SaveSlotKey slot_;
    Result<bool> outcome_;
};

class ROCKS_SAVEGAME_API SaveDeleteRequest final : public SaveRequestOf<bool> {
public:
    SaveDeleteRequest(const SaveSlotKey& slot, SaveFoundCallback&& callback) noexcept;
    bool MustComplete() const noexcept override;

protected:
    void Run(SaveSlotStore& store) noexcept override;
    void Publish() noexcept override;

private:
    SaveSlotKey slot_;
    Result<bool> outcome_;
};

class SaveListRequest final : public SaveRequestOf<Array<SaveSlotInfo>> {
public:
    SaveListRequest(Allocator& allocator, uint32 user, SaveListCallback&& callback) noexcept;

protected:
    void Run(SaveSlotStore& store) noexcept override;
    void Publish() noexcept override;

private:
    uint32 user_;
    Array<SaveSlotInfo> slots_;
    Result<void> outcome_;
};

} // namespace rocks
