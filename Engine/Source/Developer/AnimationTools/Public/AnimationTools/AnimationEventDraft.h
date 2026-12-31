#pragma once

#include <Animation/AnimationClip.h>
#include <AnimationTools/AnimationEventEdge.h>
#include <AnimationTools/AnimationEventLimits.h>
#include <AnimationTools/AnimationEventMove.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;

#if ROCKS_WITH_EDITOR_DATA

// 이벤트와 이벤트 트랙을 고치는 초안이다(Docs/Design/AnimationComposition 13.4.1·13.9.1·13.16.3절).
// 클립과 컴포지션이 함께 쓴다. 에셋은 건드리지 않는다. 쓰는 쪽이 결과를 한 트랜잭션으로 에셋에
// 쓴다.
//
// 사용 예:
//   AnimationEventDraft draft(allocator);
//   auto read = draft.Read(clip.events.View(), clip.eventTracks.View());
//   if (!read) { return read; }
//   if (auto tracks = draft.EnsureTracks(names); !tracks) { return tracks; }
//   const AnimationEventMove moves[] = {{.event = 3, .track = 1}};
//   auto moved = draft.MoveEvents(Span<const AnimationEventMove>(moves, 1), 0.25, length);
//   if (!moved) { return moved; }
//   draft.FitToLength(length, frame);
//   draft.Sort();
//   ... draft.Events(), draft.Tracks()를 에셋에 쓴다
//
// 번호는 Events()의 자리다. Sort가 바꾼다. 어느 함수든 실패하면 초안은 그대로다.
// 스레드: 한 스레드에서만 쓴다. 어느 스레드든 된다.
class ROCKS_ANIMATIONTOOLS_API AnimationEventDraft final {
public:
    // 이벤트 트랙 수의 상한이다. EnsureTracks가 잘못된 track 값으로 이름을 끝없이 만들지 않게 한다.
    static constexpr uint32 MaxTracks = 1024;
    // 없는 자리의 안쪽 번호다(EventId, TrackId).
    static constexpr uint32 NoId = NumericLimits<uint32>::Max();

    explicit AnimationEventDraft(Allocator& allocator) noexcept;

    // 고칠 값을 떠 온다. 이벤트의 설정도 깊게 복사한다. 앞의 내용은 버린다. 오류: CopyClipEvents의
    // 오류, 할당 실패.
    Result<void> Read(Span<const ClipEvent> events, Span<const Name> tracks) noexcept;
    // other의 지금 값을 안쪽 번호까지 그대로 떠 온다. 앞의 내용은 버린다. 오류는 Read와 같다.
    Result<void> CopyFrom(const AnimationEventDraft& other) noexcept;

    // 트랙이 하나도 없으면 이벤트의 가장 큰 track에 1을 더한 수만큼 "1", "2", …를 만든다. 이벤트가
    // 없어도 하나를 만든다. MaxTracks 이상인 track은 세지 않는다. 그 이벤트는 없는 트랙에 남고,
    // 옮기면 고쳐진다. 트랙이 있으면 아무 일도 하지 않는다. 트랙이 없는 에셋은 어떤 번호도 받으므로
    // 처음 고치기 전에 부른다.
    //
    // 오류: 이름·할당 실패.
    Result<void> EnsureTracks(NamePool& names) noexcept;

    // event를 끝에 더하고 번호를 돌려준다. 오류: 유한하지 않거나 음수인 시간·길이, 없는 트랙
    // InvalidArgument, CloneClipEvent의 오류, 할당 실패.
    Result<uint32> AddEvent(const ClipEvent& event) noexcept;
    // 이벤트를 설정까지 value로 바꾼다. value는 이 초안의 것이어도 된다. 문제가 있는 에셋을 한
    // 칸씩 고칠 수 있게, 그대로 둔 시간과 길이와 트랙은 보지 않는다. 오류: 없는 번호, 바꾼 칸이
    // AddEvent가 받지 않는 값 InvalidArgument, CloneClipEvent의 오류.
    Result<void> SetEvent(uint32 index, const ClipEvent& value) noexcept;
    // moves의 이벤트를 모두 offset(초)만큼 옮기고 저마다의 트랙에 둔다. 서로의 간격과 구간의 길이를
    // 지킨 채 0초와 length(초)에서 함께 멈춘다. 이미 밖에 있던 것은 더 나가지만 않게 한다. length가
    // 0 이하면 끝을 막지 않는다. 같은 이벤트가 둘이면 앞의 것만 쓴다. 오류: 없는 번호, 없는 트랙,
    // 비유한 offset이나 length InvalidArgument.
    Result<void> MoveEvents(Span<const AnimationEventMove> moves, double offset,
                            double length) noexcept;
    // 구간의 한쪽 끝을 offset(초)만큼 옮긴다. 다른 끝은 그대로다. 0초와 길이를 넘지 않고 한
    // 프레임(원래 더 짧았으면 그 길이)보다 짧아지지 않는다. 이미 밖에 있던 끝은 더 나가지만 않게
    // 한다. 오류: 없는 번호, 시점 이벤트, 비유한 값, 쓸 수 없는 limits InvalidArgument.
    Result<void> TrimEvent(uint32 index, AnimationEventEdge edge, double offset,
                           const AnimationEventLimits& limits) noexcept;
    // 구간의 길이를 seconds(초)로 한다. TrimEvent로 끝을 옮긴 것과 같은 한도로 자른다. 0이어도 시점
    // 이벤트가 되지 않는다. 오류: 음수, TrimEvent의 오류.
    Result<void> SetDuration(uint32 index, double seconds,
                             const AnimationEventLimits& limits) noexcept;
    // 오류: 없는 번호 InvalidArgument.
    Result<void> RemoveEvents(Span<const uint32> events) noexcept;

    // at 자리에 트랙을 넣는다. 그 자리부터의 이벤트는 한 줄 내려간다. 오류: at이 트랙 수보다 크거나
    // 쓸 수 없는 이름 InvalidArgument, 트랙은 없고 이벤트가 있음 NotReady(EnsureTracks를 먼저
    // 부른다), MaxTracks를 넘음 CapacityExceeded, 할당 실패.
    Result<void> InsertTrack(uint32 at, Name name) noexcept;
    // 트랙을 끝에 더하고 번호를 돌려준다. 오류는 InsertTrack과 같다.
    Result<uint32> AddTrack(Name name) noexcept;
    // 새 트랙에 붙일 이름이다. 1부터 세어 트랙이 쓰지 않는 가장 작은 수다. 오류: 이름 실패.
    Result<Name> NewTrackName(NamePool& names) const noexcept;
    // 트랙을 지운다. 그 이벤트는 바로 위 트랙(첫 트랙이면 아래 트랙)으로 간다. 오류: 없는
    // 트랙이거나 마지막 하나 InvalidArgument.
    Result<void> RemoveTrack(uint32 track) noexcept;
    // 오류: 없는 트랙, 쓸 수 없는 이름 InvalidArgument.
    Result<void> RenameTrack(uint32 track, Name name) noexcept;

    // 끝(length초)을 넘은 이벤트를 맞춘다. 시점 이벤트는 끝으로 옮기고 구간은 끝을 자른다. 구간은
    // frame초(원래 더 짧았으면 그 길이)보다 짧아지지 않게 시작을 당긴다. 길이가 0이 되면 시점
    // 이벤트로 바뀌기 때문이다. 시간이나 길이가 유한하지 않은 이벤트는 그대로 둔다. length가 0
    // 이하면 아무 일도 하지 않는다.
    void FitToLength(double length, double frame) noexcept;

    // (시간, 트랙) 순으로 정렬한다. 같으면 순서를 지킨다.
    void Sort() noexcept;

    // 자리가 바뀌어도 같은 이벤트와 트랙이면 같은 번호다. 고치기 전과 뒤의 것을 잇는 데 쓴다.
    // Read는 읽은 순서로 0부터 준다. 지운 번호를 다시 쓰지 않는다. 이벤트와 트랙은 번호가 겹친다.
    // 없는 자리면 NoId다.
    uint32 EventId(uint32 index) const noexcept {
        return index < eventIds_.Size() ? eventIds_[index] : NoId;
    }

    uint32 TrackId(uint32 track) const noexcept {
        return track < trackIds_.Size() ? trackIds_[track] : NoId;
    }

    Span<const ClipEvent> Events() const noexcept {
        return events_.View();
    }

    Span<const Name> Tracks() const noexcept {
        return tracks_.View();
    }

private:
    // 세그먼트를 따라 시간을 고치고 연결 슬롯의 이름을 바꾼다.
    friend class AnimationCompositionDraft;

    bool IsUsableTrack(int32 track) const noexcept;

    Array<ClipEvent> events_;
    // events_와 짝이 맞는 안쪽 번호다.
    Array<uint32> eventIds_;
    Array<Name> tracks_;
    // tracks_와 짝이 맞는 안쪽 번호다.
    Array<uint32> trackIds_;
    uint32 nextEventId_ = 0;
    uint32 nextTrackId_ = 0;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
