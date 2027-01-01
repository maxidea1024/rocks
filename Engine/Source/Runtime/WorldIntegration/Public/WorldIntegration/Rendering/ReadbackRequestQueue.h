#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <WorldIntegration/Rendering/ReadbackRequestState.h>

namespace rocks {

// 장면 하나가 렌더러에 그려 달라고 한 요청이 어디까지 갔는지 갖는다(지형 grass map — Docs/Design/
// Renderer 55.7절 TNR10, 표면의 물리 재질 — Docs/Design/MaterialSystem 21.7절). 무엇을 언제
// 그릴지는 RenderSceneSubsystem이 정한다. 취소하지 않은 요청에는 결과가 꼭 하나 나온다.
//
// EntryType의 조건:
//   ReadbackRequestState state;      // 처음은 Waiting
//   <결과 형> result;                // uint32 request와 ErrorCode error를 갖고 옮길 수 있다
//   Result<void> Decode(Span<const uint8> pixels) noexcept;   // 그림을 result에 푼다
//   void ClearResult() noexcept;     // request와 error만 남기고 result를 비운다
//
// 사용 예(RenderSceneSubsystem):
//   auto added = queue.Add(Move(entry));
//   // BuildFrame: 기다리는 요청을 packet에 싣거나 끝낸다.
//   for (Queue::Entry& entry : queue.Entries()) {
//       if (entry.state == ReadbackRequestState::Waiting) { Queue::Load(entry); }
//   }
//   queue.Commit(accepted);
//   // 렌더 lane의 결과 통지:
//   queue.Deliver(number, ErrorCode::None, pixels);
//   while (queue.Take(result)) { ... }
//
// 스레드: 게임 lane 전용이다.
template <class EntryType>
class ReadbackRequestQueue {
public:
    using Entry = EntryType;
    using State = ReadbackRequestState;
    using ResultType = decltype(Entry::result);

    explicit ReadbackRequestQueue(Allocator& allocator) noexcept : entries_(allocator) {
    }

    ReadbackRequestQueue(const ReadbackRequestQueue&) = delete;
    ReadbackRequestQueue& operator=(const ReadbackRequestQueue&) = delete;

    // 기다리는 요청을 하나 더한다. 오류: 할당 실패.
    Result<void> Add(Entry&& entry) noexcept {
        return entries_.TryPushBack(Move(entry));
    }

    // 요청을 버린다(결과가 나오지 않는다). 모르는 번호면 무동작이다.
    void Cancel(uint32 request) noexcept {
        for (usize index = 0; index < entries_.Size(); ++index) {
            if (entries_[index].result.request == request) {
                (void)entries_.TryRemoveAt(index);
                return;
            }
        }
    }

    Span<Entry> Entries() noexcept {
        return entries_.View();
    }

    // 이번 packet에 실었다.
    static void Load(Entry& entry) noexcept {
        entry.state = State::Loaded;
    }

    // 그림 없이 끝낸다. error는 None이 아니다.
    static void Finish(Entry& entry, ErrorCode error) noexcept {
        entry.state = State::Finished;
        entry.ClearResult();
        entry.result.error = error;
    }

    // 실은 packet이 받아들여졌는지다. 아니면 다음 packet에 다시 싣는다.
    void Commit(bool accepted) noexcept {
        for (Entry& entry : entries_) {
            if (entry.state == State::Loaded) {
                entry.state = accepted ? State::Sent : State::Waiting;
            }
        }
    }

    // 렌더러의 결과 하나를 받는다. pixels는 error가 None일 때의 그림이다(Entry::Decode).
    // 이 장면의 보낸 요청이 아니면 거짓이다(취소했거나 다른 장면의 것).
    bool Deliver(uint32 request, ErrorCode error, Span<const uint8> pixels) noexcept {
        for (Entry& entry : entries_) {
            if (entry.state != State::Sent || entry.result.request != request) {
                continue;
            }

            if (error == ErrorCode::None) {
                auto decoded = entry.Decode(pixels);
                error = decoded ? ErrorCode::None : decoded.Error();
            }

            if (error != ErrorCode::None) {
                Finish(entry, error);
            } else {
                entry.state = State::Finished;
            }

            return true;
        }

        return false;
    }

    // 렌더러에 보낸 요청을 모두 끝낸다(통지를 잃었다).
    void FinishSent(ErrorCode error) noexcept {
        for (Entry& entry : entries_) {
            if (entry.state == State::Sent) {
                Finish(entry, error);
            }
        }
    }

    // 끝나지 않은 요청을 모두 끝낸다(연결이 떨어졌다).
    void FinishAll(ErrorCode error) noexcept {
        for (Entry& entry : entries_) {
            if (entry.state != State::Finished) {
                Finish(entry, error);
            }
        }
    }

    // 먼저 요청한 것부터 끝난 결과 하나를 옮기고 참을 준다. 없으면 거짓이다.
    bool Take(ResultType& out) noexcept {
        for (usize index = 0; index < entries_.Size(); ++index) {
            if (entries_[index].state == State::Finished) {
                out = Move(entries_[index].result);
                (void)entries_.TryRemoveAt(index);
                return true;
            }
        }

        return false;
    }

    // 아직 packet에 싣지 못한 요청 수다(프레임을 만들어야 한다).
    uint32 WaitingCount() const noexcept {
        uint32 count = 0;
        for (const Entry& entry : entries_) {
            count += entry.state == State::Waiting ? 1u : 0u;
        }

        return count;
    }

private:
    Array<Entry> entries_;
};

} // namespace rocks
