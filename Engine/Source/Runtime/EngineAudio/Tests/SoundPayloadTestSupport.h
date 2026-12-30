#pragma once

#include <Audio/AudioPlatformData.h>
#include <AudioAssets/SoundStreamData.h>
#include <AudioAssets/SoundStreamedPayload.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Sync.h>

#include <string.h>

// sidecar 시험 도구다(Docs/Design/AudioSystem 3.46.8절): 완료를 시험이 내보내는 가짜
// SoundStreamedPayload(gate)와 그 payload로 만든 sidecar 형태 SoundStreamData. 시간 대기 없이
// 순서를 시험이 정한다. 완료는 시험 스레드(CompleteAll)나 Read·Cancel 안(그 자리)에서 온다.
namespace rocks::engine_audio_test {

class GatePayload;

// 읽기 하나다(손잡이 — Pending 소멸은 시험 실패로 센다).
class GateRequest final : public SoundPayloadRequest {
public:
    GateRequest(GatePayload& owner, uint32 id) noexcept : owner_(owner), id_(id) {
    }

    ~GateRequest() override;

    SoundReadState State() const noexcept override;
    void Cancel() noexcept override;
    void SetPriority(SoundReadPriority priority) noexcept override;

private:
    GatePayload& owner_;
    uint32 id_ = 0;
};

class GatePayload final : public SoundStreamedPayload {
public:
    struct Pending {
        uint32 id = 0;
        uint64 offset = 0;
        Span<uint8> destination{};
        SoundReadCallback callback = nullptr;
        void* context = nullptr;
        SoundReadPriority priority = SoundReadPriority::Normal;
        bool cancelled = false;
    };

    explicit GatePayload(Allocator& allocator) noexcept
        : bytes(allocator), pending(allocator), states(allocator), priorities(allocator),
          raised(allocator) {
    }

    uint64 Bytes() const noexcept override {
        return bytes.Size();
    }

    Result<SoundPayloadRead> Read(uint64 offset, Span<uint8> destination,
                                  SoundReadPriority priority, SoundReadCallback callback,
                                  void* context) noexcept override {
        using Started = Result<SoundPayloadRead>;
        if (callback == nullptr || offset + destination.Size() > bytes.Size()) {
            return Started::Failure(ErrorCode::InvalidArgument);
        }

        if (failRead != ErrorCode::None) {
            return Started::Failure(failRead);
        }

        const uint32 id = static_cast<uint32>(states.Size());
        auto request = UniquePtr<GateRequest>::TryMake(bytes.GetAllocator(), *this, id);
        if (!request || !states.TryPushBack(SoundReadState::Pending) ||
            !priorities.TryPushBack(priority)) {
            return Started::Failure(ErrorCode::OutOfMemory);
        }

        ++reads;
        ++liveRequests;
        Pending entry{id, offset, destination, callback, context, priority, false};
        if (completeInline) {
            // Read가 손잡이를 돌려주기 전에 그 자리에서 끝낸다.
            Finish(entry, ErrorCode::None);
        } else if (!pending.TryPushBack(entry)) {
            return Started::Failure(ErrorCode::OutOfMemory);
        }

        return Started::Success(SoundPayloadRead(Move(request.Value())));
    }

    // 쌓인 읽기를 모두 error(None이면 byte를 채운다)로 끝낸다.
    void CompleteAll(ErrorCode error = ErrorCode::None) noexcept {
        while (!pending.IsEmpty()) {
            const Pending entry = pending[0];
            (void)pending.TryRemoveAt(0);
            Finish(entry, entry.cancelled ? ErrorCode::Cancelled : error);
        }
    }

    // 쌓인 읽기 중 offset이 같은 첫 것을 끝낸다(없으면 false).
    bool CompleteAt(uint64 offset, ErrorCode error = ErrorCode::None) noexcept {
        for (usize index = 0; index < pending.Size(); ++index) {
            if (pending[index].offset == offset) {
                const Pending entry = pending[index];
                (void)pending.TryRemoveAt(index);
                Finish(entry, error);
                return true;
            }
        }

        return false;
    }

    void CancelRequest(uint32 id) noexcept {
        // Cancel은 그 자리에서 Cancelled로 끝낸다(callback이 Cancel 안에서 온다 — 3.46.3절).
        for (usize index = 0; index < pending.Size(); ++index) {
            if (pending[index].id == id) {
                const Pending entry = pending[index];
                (void)pending.TryRemoveAt(index);
                ++cancels;
                Finish(entry, ErrorCode::Cancelled);
                return;
            }
        }
    }

    void Raise(uint32 id, SoundReadPriority priority) noexcept {
        (void)raised.TryPushBack(priority);
        priorities[id] = priority;
        for (Pending& entry : pending) {
            if (entry.id == id) {
                entry.priority = priority;
            }
        }
    }

    Array<uint8> bytes;
    Array<Pending> pending;
    Array<SoundReadState> states;
    // 읽기마다 처음 우선순위(Raise가 바꾼다)와 SetPriority로 받은 값 순서다.
    Array<SoundReadPriority> priorities;
    Array<SoundReadPriority> raised;
    ErrorCode failRead = ErrorCode::None;
    bool completeInline = false;
    uint32 reads = 0;
    uint32 cancels = 0;
    uint32 liveRequests = 0;
    // Pending인 손잡이를 놓은 수다(계약 위반 — 0이어야 한다).
    uint32 pendingDestroyed = 0;

private:
    void Finish(const Pending& entry, ErrorCode error) noexcept {
        if (error == ErrorCode::None) {
            memcpy(entry.destination.Data(), bytes.Data() + entry.offset, entry.destination.Size());
        }

        states[entry.id] = error == ErrorCode::None        ? SoundReadState::Done
                           : error == ErrorCode::Cancelled ? SoundReadState::Cancelled
                                                           : SoundReadState::Failed;
        entry.callback(entry.context, error);
    }
};

inline GateRequest::~GateRequest() {
    if (owner_.states[id_] == SoundReadState::Pending) {
        ++owner_.pendingDestroyed;
    }

    --owner_.liveRequests;
}

inline SoundReadState GateRequest::State() const noexcept {
    return owner_.states[id_];
}

inline void GateRequest::Cancel() noexcept {
    owner_.CancelRequest(id_);
}

inline void GateRequest::SetPriority(SoundReadPriority priority) noexcept {
    owner_.Raise(id_, priority);
}

// 플랫폼 데이터 byte(청크 둘 이상)로 sidecar 형태 데이터를 만든다: 앞부분 = 메타 + 청크 0, payload
// = 그 payload 영역을 가진 가짜(Payload — bytes 배열과 (allocator) 생성자). 실패하면 null이다.
template <class Payload>
SharedPtr<const SoundStreamData> MakeSidecarData(Allocator& allocator, Span<const uint8> platform,
                                                 SharedPtr<Payload>& payload) noexcept {
    auto view = audio::AudioPlatformDataView::Parse(platform);
    if (!view || view.Value().Header().chunkCount < 2) {
        return SharedPtr<const SoundStreamData>{};
    }

    const audio::AudioChunkEntry chunk0 = view.Value().Chunk(0);
    const usize metaBytes = view.Value().MetaBytes();
    const usize prefixBytes =
        metaBytes + static_cast<usize>(chunk0.payloadOffset) + chunk0.payloadBytes;
    auto made = SharedPtr<Payload>::TryMake(allocator, allocator);
    if (!made ||
        !made.Value()->bytes.TryAppend(platform.Slice(metaBytes, platform.Size() - metaBytes))) {
        return SharedPtr<const SoundStreamData>{};
    }

    payload = made.Value();
    auto data =
        SoundStreamData::TryCreateStreamed(allocator, platform.Slice(0, prefixBytes), made.Value());
    return data ? SharedPtr<const SoundStreamData>(Move(data.Value()))
                : SharedPtr<const SoundStreamData>{};
}

} // namespace rocks::engine_audio_test
