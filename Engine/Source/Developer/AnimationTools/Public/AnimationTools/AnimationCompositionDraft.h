#pragma once

#include <AnimationTools/AnimationCompositionDraftInput.h>
#include <AnimationTools/AnimationCompositionSegmentEdge.h>
#include <AnimationTools/AnimationCompositionSegmentIndex.h>
#include <AnimationTools/AnimationCurveDraft.h>
#include <AnimationTools/AnimationEventDraft.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// 컴포지션의 구성을 고치는 초안이다(Docs/Design/AnimationComposition 13.4절). 에셋에서 값을 떠
// 와서 고친다. 세그먼트를 바꾸는 함수는 연결된 섹션과 이벤트의 시간도 함께 옮긴다. 에셋은 건드리지
// 않는다. 쓰는 쪽이 결과를 한 트랜잭션으로 에셋에 쓴다.
//
// 사용 예:
//   AnimationCompositionDraft draft(allocator);
//   if (auto read = draft.Read(input); !read) { return read; }
//   if (auto moved = draft.MoveSegments(track, segments, 1.5); !moved) { return moved; }
//   if (auto done = draft.Finish(); !done) { return done; }
//   ... draft.SlotTracks(), draft.Sections(), draft.Events().Events(), draft.Curves(),
//       draft.Clips()를 에셋에 쓴다
//
// 번호는 부르기 직전의 자리다. 세그먼트의 번호는 그 트랙의 번호와 함께 쓴다. 섹션과 이벤트의 번호는
// Finish가 정렬할 때까지 바뀌지 않는다(지우기는 뒤를 당긴다). 어느 함수든 실패하면 초안은 그대로다.
//
// 공통 오류: 없는 번호 InvalidArgument, 할당 실패. 함수의 설명에는 그 밖의 오류만 적는다.
// 스레드: 한 스레드에서만 쓴다. 어느 스레드든 된다.
class ROCKS_ANIMATIONTOOLS_API AnimationCompositionDraft final {
public:
    // 없는 항목의 안쪽 번호다(TrackId, SegmentId, SectionId).
    static constexpr uint32 NoId = NumericLimits<uint32>::Max();

    explicit AnimationCompositionDraft(Allocator& allocator) noexcept;

    // 고칠 값을 떠 온다. 앞의 내용은 버린다. 규칙을 어긴 에셋도 읽는다. 고치려고 여는 것이기
    // 때문이다. 오류: frame이 유한한 양수가 아니거나 defaultSection을 쓸 수 없음 InvalidArgument.
    Result<void> Read(const AnimationCompositionDraftInput& input) noexcept;
    // other의 지금 값을 안쪽 번호까지 그대로 떠 온다. 앞의 내용은 버린다. SlotTracks는 Finish를
    // 부를 때까지 비어 있다.
    Result<void> CopyFrom(const AnimationCompositionDraft& other) noexcept;

    // ---- 세그먼트(13.4.4절) ----

    // 클립 전체를 쓰는 세그먼트를 넣고 그 번호를 돌려준다. time(초)을 시작으로 보고 정렬한다.
    // 그래서 그 시간에 있는 세그먼트의 뒤에 들어가고, 시작이 같으면 앞에 들어간다. 오류: 길이나
    // 배율을 쓸 수 없는 클립 InvalidArgument.
    Result<uint32> InsertSegment(uint32 track, double time,
                                 const AnimationCompositionDraftClip& clip) noexcept;
    // 붙여넣기처럼 value의 구간, 배율, 반복을 그대로 넣는다. value.clip은 보지 않는다. 오류: 쓸 수
    // 없는 배율이나 반복, 뒤집힌 구간 InvalidArgument.
    Result<uint32> InsertSegment(uint32 track, double time,
                                 const AnimationCompositionDraftClip& clip,
                                 const AnimationCompositionSegment& value) noexcept;
    // segments를 모두 offset(초)만큼 옮긴 시작으로 다시 정렬한다. 서로의 순서는 지킨다. 오류:
    // 비유한 offset InvalidArgument.
    Result<void> MoveSegments(uint32 track, Span<const uint32> segments, double offset) noexcept;
    // 막대의 한쪽 끝을 offset(타임라인 초)만큼 끌어 클립에서 쓰는 구간을 바꾼다. 클립의 처음과 끝을
    // 넘지 않고 막대가 한 프레임보다 짧아지지 않는다. 오류: 비유한 offset InvalidArgument, 클립의
    // 길이를 모르거나 배율·반복·구간이 잘못됐거나 클립 밖에서 시작하는 세그먼트 NotReady.
    Result<void> TrimSegment(uint32 track, uint32 segment, AnimationCompositionSegmentEdge edge,
                             double offset) noexcept;
    // 클립을 처음부터 끝까지 쓰게 한다. 오류: 클립의 길이를 모름 NotReady.
    Result<void> ResetSegmentLength(uint32 track, uint32 segment) noexcept;
    // 구간, 배율, 반복을 바꾼다. value.clip은 보지 않는다. 문제가 있는 에셋을 한 칸씩 고칠 수 있게,
    // 그대로 둔 칸은 보지 않는다. 구간의 두 끝은 함께 바꿨거나 앞의 구간이 맞았을 때만 순서를 본다.
    // 오류: 바꾼 값이 쓸 수 없는 배율이나 반복, 클립 밖의 끝, 뒤집힌 구간 InvalidArgument.
    Result<void> SetSegment(uint32 track, uint32 segment,
                            const AnimationCompositionSegment& value) noexcept;
    // 클립만 바꾼다. 전체를 쓰고 있었으면 새 클립도 전체를 쓰고, 아니면 새 클립의 길이로 자른다.
    // 남는 구간이 없으면 전체를 쓴다. 오류: 길이나 배율을 쓸 수 없는 클립 InvalidArgument.
    Result<void> ReplaceSegmentClip(uint32 track, uint32 segment,
                                    const AnimationCompositionDraftClip& clip) noexcept;
    // 여러 트랙의 세그먼트를 한 번에 지운다. 뒤의 세그먼트가 당겨진다.
    Result<void> RemoveSegments(Span<const AnimationCompositionSegmentIndex> segments) noexcept;

    // ---- 슬롯 트랙(13.8.2절) ----

    // 빈 트랙을 끝에 더하고 번호를 돌려준다. 오류: 쓸 수 없는 이름 InvalidArgument, 있는 슬롯
    // AlreadyExists.
    Result<uint32> AddTrack(Name slot) noexcept;
    // 세그먼트를 복사한 트랙을 끝에 더한다. 오류: AddTrack과 같다.
    Result<uint32> DuplicateTrack(uint32 track, Name slot) noexcept;
    // 트랙을 지운다. 이 트랙에 연결된 것은 시간을 그대로 두고 연결을 푼다. 오류: 마지막 하나
    // InvalidArgument.
    Result<void> RemoveTrack(uint32 track) noexcept;
    // 트랙의 슬롯을 바꾸고 그 슬롯을 가리키던 연결과 syncSlot도 함께 바꾼다. 다른 트랙이 쓰는
    // 슬롯도 받는다. 그동안 그 이름은 앞의 트랙을 가리킨다. 오류: 쓸 수 없는 이름 InvalidArgument.
    Result<void> SetTrackSlot(uint32 track, Name slot) noexcept;
    // 트랙을 맨 앞으로 옮긴다. 첫 트랙이 root motion을 낸다.
    Result<void> MoveTrackToFront(uint32 track) noexcept;

    // ---- 섹션(13.8.1절) ----

    // 섹션을 더하고 번호를 돌려준다. 오류: 쓸 수 없는 이름, 0보다 작거나 길이 이상인 시간
    // InvalidArgument, 있는 이름이나 다른 섹션의 시작과 같은 시간 AlreadyExists.
    Result<uint32> AddSection(Name name, double time) noexcept;
    // 섹션을 지우고 그것을 가리키던 연결을 비운다. 첫 섹션을 지우면 다음 것이 0초로 온다. 오류:
    // 하나도 남지 않음 InvalidArgument.
    Result<void> RemoveSections(Span<const uint32> sections) noexcept;
    // 값을 모두 바꾼다. 이름을 바꾸면 가리키던 연결도 바꾼다. 문제가 있는 에셋을 한 칸씩 고칠 수
    // 있게, 그대로 둔 칸은 보지 않는다. 오류: 쓸 수 없는 이름이나 시간, 없는 섹션을 가리키는
    // nextSection, 0초가 아닌 첫 섹션 InvalidArgument, 다른 섹션의 이름 AlreadyExists.
    Result<void> SetSection(uint32 section, const AnimationCompositionSection& value) noexcept;
    // sections를 모두 offset(초)만큼 옮긴다. 첫 섹션은 옮기지 않는다. 간격을 지킨 채 한 프레임과
    // 끝의 한 프레임 앞 사이에 멈춘다. 오류: 비유한 offset InvalidArgument.
    Result<void> MoveSections(Span<const uint32> sections, double offset) noexcept;
    // 시작 시간의 순서로 잇는다. 마지막 섹션의 연결은 비운다.
    Result<void> LinkSectionsInOrder() noexcept;
    // 모든 섹션의 연결을 비운다.
    void ClearSectionLinks() noexcept;

    // ---- 이벤트와 연결 방법(13.4.3절) ----

    // 이벤트의 초안이다. 이벤트를 넣고 옮기고 지울 때 쓴다. 길이 맞추기와 정렬은 Finish가 한다.
    AnimationEventDraft& Events() noexcept {
        return state_.events;
    }

    const AnimationEventDraft& Events() const noexcept {
        return state_.events;
    }

    // 커브의 초안이다. 세그먼트를 옮겨도 키는 그대로다. 길이가 줄어 끝을 넘은 키도 그대로 둔다.
    AnimationCurveDraft& Curves() noexcept {
        return state_.curves;
    }

    const AnimationCurveDraft& Curves() const noexcept {
        return state_.curves;
    }

    // 모든 섹션과 이벤트의 연결 방법을 바꾼다. 시간은 그대로다.
    void SetLinkMethods(AnimationLinkMethod method) noexcept;
    // 모든 섹션과 이벤트를 slot의 트랙에 연결한다. 오류: 그 슬롯의 트랙이 없음 NotFound.
    Result<void> SetLinkSlots(Name slot) noexcept;

    // ---- 마무리와 결과 ----

    // 에셋에 쓸 값으로 만든다(13.4.2절): 섹션과 이벤트를 정렬하고, 끝을 넘은 것을 맞추고, 없는
    // 섹션을 가리키는 연결을 비우고, 쓰지 않는 클립을 빼고 번호를 맞추고, TimeStretchCurve가 읽을
    // 때 가리키던 커브의 새 이름을 따라간다. 두 번 불러도 결과가 같다.
    Result<void> Finish() noexcept;

    // 마지막 Finish가 만든 트랙이다. 그 뒤에 고쳤으면 다시 Finish를 부른다.
    Span<const AnimationCompositionSlotTrack> SlotTracks() const noexcept {
        return state_.slotTracks.View();
    }

    Span<const AnimationCompositionDraftClip> Clips() const noexcept {
        return state_.clips.View();
    }

    Span<const AnimationCompositionSection> Sections() const noexcept {
        return state_.sections.View();
    }

    Name SyncSlot() const noexcept {
        return state_.syncSlot;
    }

    // 마지막 Finish가 맞춘 이름이다. 그 커브를 지웠으면 None이다. 읽을 때부터 없는 커브를
    // 가리켰으면 그대로다.
    Name TimeStretchCurve() const noexcept {
        return state_.timeStretchCurve;
    }

    // ---- 안쪽 번호 ----

    // 자리가 바뀌어도 같은 항목이면 같은 번호다. 고치기 전과 뒤의 항목을 잇는 데 쓴다. Read는 읽은
    // 순서로 0부터 준다(세그먼트는 트랙, 세그먼트 순서). 지운 번호를 다시 쓰지 않는다. 종류가
    // 다르면 번호가 겹친다. 없는 자리면 NoId다.
    //
    // 사용 예(고친 뒤에도 같은 세그먼트를 고른다):
    //   const uint32 id = draft.SegmentId(track, segment);
    //   (void)draft.MoveSegments(track, segments, offset);
    //   ... SegmentId가 id인 세그먼트를 찾는다
    uint32 TrackId(uint32 track) const noexcept;
    uint32 SegmentId(uint32 track, uint32 segment) const noexcept;
    uint32 SectionId(uint32 section) const noexcept;

    // ---- 지금 값 ----

    // Finish를 기다리지 않는다.
    uint32 TrackCount() const noexcept {
        return static_cast<uint32>(state_.slots.Size());
    }

    // 없는 트랙이면 None이다.
    Name TrackSlot(uint32 track) const noexcept;
    // 세그먼트의 값이다. clip은 Clips의 번호이고, 없는 클립이면 Clips보다 크다. 없는 자리면
    // null이다. 다음에 고칠 때까지 산다.
    const AnimationCompositionSegment* FindSegmentValue(uint32 track,
                                                        uint32 segment) const noexcept;
    // TrimSegment가 자를 수 있는지다(NotReady가 아닌지다).
    bool CanTrimSegment(uint32 track, uint32 segment) const noexcept;
    // 시작이 가장 이른 섹션이다. 옮길 수 없다. 섹션이 없으면 0이다.
    uint32 FirstSection() const noexcept {
        return FirstSection(state_);
    }

    // 없는 트랙이면 0이다.
    uint32 SegmentCount(uint32 track) const noexcept;
    // 세그먼트가 타임라인에 놓인 시작과 길이(초)다. 없는 번호면 0이다.
    double SegmentStart(uint32 track, uint32 segment) const noexcept;
    double SegmentLength(uint32 track, uint32 segment) const noexcept;

    // 가장 긴 트랙의 길이(초)다.
    double Length() const noexcept;

private:
    // 트랙을 이어 붙인 배열의 원소다. 같은 트랙끼리 모여 있고 트랙 순서다.
    struct Segment {
        AnimationCompositionSegment value{};
        uint32 track = 0;
        // 자리를 옮겨도 바뀌지 않는 번호다. 고치기 전과 뒤의 같은 세그먼트를 찾는다.
        uint32 id = 0;
        double start = 0.0;
        double length = 0.0;
        // 클립의 길이와 이 세그먼트의 값을 모두 믿을 수 있는지다.
        bool known = false;
    };

    struct State {
        explicit State(Allocator& allocator) noexcept;

        Result<void> CopyFrom(const State& other) noexcept;
        // 끝에 더하고 새 번호를 준다. 실패하면 그대로다.
        Result<void> AddTrack(Name slot) noexcept;
        Result<void> AddSection(const AnimationCompositionSection& section) noexcept;

        Array<AnimationCompositionDraftClip> clips;
        Array<Name> slots;
        // slots와 짝이 맞는 안쪽 번호다.
        Array<uint32> trackIds;
        Array<Segment> segments;
        Array<AnimationCompositionSection> sections;
        // sections와 짝이 맞는 안쪽 번호다.
        Array<uint32> sectionIds;
        AnimationEventDraft events;
        AnimationCurveDraft curves;
        Array<AnimationCompositionSlotTrack> slotTracks;
        Name syncSlot{};
        Name timeStretchCurve{};
        // 읽을 때 timeStretchCurve가 가리킨 커브의 안쪽 번호다. 없었으면 NoId다.
        uint32 timeStretchCurveId = AnimationCurveDraft::NoId;
        uint32 nextTrackId = 0;
        uint32 nextSegmentId = 0;
        uint32 nextSectionId = 0;
    };

    // 자를 수 있는 세그먼트인지다. at은 있는 자리다.
    bool CanTrim(usize at) const noexcept;
    // 없으면 segments의 크기다.
    usize FindSegment(uint32 track, uint32 segment) const noexcept;
    const AnimationCompositionDraftClip* ClipOf(const State& state,
                                                const Segment& segment) const noexcept;
    // 트랙마다 세그먼트의 시작과 길이를 다시 구한다.
    void Layout(State& state) const noexcept;
    // segments에서 moved인 것을 새 시작으로 정렬한다. moved의 start는 이미 옮긴 값이다.
    Result<void> MergeMoved(State& state, uint32 track, Span<const uint32> movedIds) const noexcept;
    Result<uint32> AddClip(State& state, const AnimationCompositionDraftClip& clip) const noexcept;
    // 고친 next를 배치하고 연결된 시간을 옮긴 뒤 받아들인다.
    void Accept(State&& next) noexcept;

    // slot이 가리키는 트랙이다. 비었거나 없으면 첫 트랙이다.
    uint32 LinkedTrack(const State& state, Name slot) const noexcept;
    // 첫 트랙을 뜻하던 빈 이름에 첫 슬롯을 적는다.
    void NameFirstTrack(State& state) const noexcept;
    uint32 FirstSection(const State& state) const noexcept;
    void RelinkSections(State& next) const noexcept;
    void RelinkEvents(State& next) const noexcept;
    void FitSections(State& state, double length) const noexcept;
    static void FollowTimeStretchCurve(State& state) noexcept;
    Result<void> CompactClips(State& state) const noexcept;
    Result<void> BuildSlotTracks(State& state) const noexcept;
    static double LengthOf(const State& state) noexcept;

    State state_;
    double frame_ = 0.0;
    Name defaultSection_{};
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
