#pragma once

#include <Animation/AnimationClip.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

class NamePool;

#if ROCKS_WITH_EDITOR_DATA

// 이벤트와 이벤트 트랙을 고치는 초안이다(Docs/Design/AnimationComposition 13.4.1·13.9.1절). 클립과
// 컴포지션이 함께 쓴다. 에셋은 건드리지 않는다. 쓰는 쪽이 결과를 한 트랜잭션으로 에셋에 쓴다.
//
// 사용 예:
//   AnimationEventDraft draft(allocator);
//   auto read = draft.Read(clip.events.View(), clip.eventTracks.View());
//   if (!read) { return read; }
//   if (auto tracks = draft.EnsureTracks(names); !tracks) { return tracks; }
//   if (auto moved = draft.MoveEvents(selected, 0.25, 0); !moved) { return moved; }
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

    explicit AnimationEventDraft(Allocator& allocator) noexcept;

    // 고칠 값을 떠 온다. 이벤트의 설정도 깊게 복사한다. 앞의 내용은 버린다. 오류: CopyClipEvents의
    // 오류, 할당 실패.
    Result<void> Read(Span<const ClipEvent> events, Span<const Name> tracks) noexcept;

    // 트랙이 하나도 없으면 이벤트의 가장 큰 track에 1을 더한 수만큼 "1", "2", …를 만든다. 트랙이
    // 있으면 아무 일도 하지 않는다. 트랙이 없는 에셋은 어떤 번호도 받으므로 처음 고치기 전에
    // 부른다.
    //
    // 오류: 필요한 트랙이 MaxTracks를 넘음 CapacityExceeded, 이름·할당 실패.
    Result<void> EnsureTracks(NamePool& names) noexcept;

    // event를 끝에 더하고 번호를 돌려준다. 오류: 유한하지 않거나 음수인 시간·길이, 없는 트랙
    // InvalidArgument, CloneClipEvent의 오류, 할당 실패.
    Result<uint32> AddEvent(const ClipEvent& event) noexcept;
    // 이벤트를 설정까지 value로 바꾼다. value는 이 초안의 것이어도 된다. 오류: 없는 번호,
    // AddEvent와 같은 값 InvalidArgument, CloneClipEvent의 오류.
    Result<void> SetEvent(uint32 index, const ClipEvent& value) noexcept;
    // events를 모두 offset(초)과 trackOffset(줄)만큼 옮긴다. 서로의 간격을 지킨 채 0초와 있는
    // 트랙 안에 멈춘다. 끝을 넘은 것은 FitToLength가 맞춘다. 오류: 없는 번호, 비유한 offset
    // InvalidArgument.
    Result<void> MoveEvents(Span<const uint32> events, double offset, int32 trackOffset) noexcept;
    // 오류: 없는 번호 InvalidArgument.
    Result<void> RemoveEvents(Span<const uint32> events) noexcept;

    // at 자리에 트랙을 넣는다. 그 자리부터의 이벤트는 한 줄 내려간다. 오류: at이 트랙 수보다 크거나
    // 쓸 수 없는 이름 InvalidArgument, 트랙은 없고 이벤트가 있음 NotReady(EnsureTracks를 먼저
    // 부른다), MaxTracks를 넘음 CapacityExceeded, 할당 실패.
    Result<void> InsertTrack(uint32 at, Name name) noexcept;
    // 트랙을 지운다. 그 이벤트는 바로 위 트랙(첫 트랙이면 아래 트랙)으로 간다(UE와 같다). 오류:
    // 없는 트랙이거나 마지막 하나 InvalidArgument.
    Result<void> RemoveTrack(uint32 track) noexcept;
    // 오류: 없는 트랙, 쓸 수 없는 이름 InvalidArgument.
    Result<void> RenameTrack(uint32 track, Name name) noexcept;

    // 끝(length초)을 넘은 이벤트를 맞춘다. 시점 이벤트는 끝으로 옮기고 구간은 끝을 자른다. 구간은
    // frame초(원래 더 짧았으면 그 길이)보다 짧아지지 않게 시작을 당긴다. 길이가 0이 되면 시점
    // 이벤트로 바뀌기 때문이다. length가 0 이하면 아무 일도 하지 않는다.
    void FitToLength(double length, double frame) noexcept;

    // (시간, 트랙) 순으로 정렬한다. 같으면 순서를 지킨다.
    void Sort() noexcept;

    Span<const ClipEvent> Events() const noexcept {
        return events_.View();
    }

    Span<const Name> Tracks() const noexcept {
        return tracks_.View();
    }

private:
    // 세그먼트를 따라 시간을 고치고 연결 슬롯의 이름을 바꾼다.
    friend class AnimationCompositionDraft;

    bool IsUsableEvent(const ClipEvent& event) const noexcept;

    Array<ClipEvent> events_;
    Array<Name> tracks_;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
