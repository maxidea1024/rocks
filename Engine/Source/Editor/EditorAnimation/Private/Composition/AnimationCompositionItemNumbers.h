#pragma once

#include <Animation/Composition/AnimationCompositionSection.h>
#include <AnimationTools/AnimationCompositionDraft.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 편집기를 연 동안 바뀌지 않는 줄, 세그먼트, 섹션, 이벤트, 이벤트 트랙, 커브의
// 번호다(Docs/Design/AnimationComposition 13.14.3·13.16.4절). 초안의 안쪽 번호는 에셋을 다시 읽을
// 때마다 0부터다. 다시 읽은 것이 앞의 어느 것인지 이 클래스가 잇는다.
//
// - 이 편집기가 고쳤으면 고친 초안의 안쪽 번호로 정확히 잇는다(Remember).
// - 실행 취소면 기억한 상태에서 그때의 번호를 되살린다.
// - 둘 다 아니면 앞의 것과 값을 견준다.
//
// 사용 예:
//   (void)numbers.Read(read, hashes);                           // 에셋을 읽었다
//   const uint32 number = numbers.SegmentNumber(read.SegmentId(track, segment));
//   ... 초안을 고치고 Finish 한다 ...
//   numbers.Remember(edited, editedHashes);                     // 에셋에 쓰기 바로 앞이다
//   ... 에셋을 다시 읽으면 number가 같은 세그먼트를 가리킨다 ...
class AnimationCompositionItemNumbers final {
public:
    // 기억하는 상태의 수다. 넘으면 가장 오래 쓰지 않은 것을 버린다.
    static constexpr usize MaxStates = 64;

    explicit AnimationCompositionItemNumbers(Allocator& allocator) noexcept;

    // 막 읽은(AnimationCompositionDraft::Read) 초안의 항목에 번호를 준다. 오류: 할당 실패. 이때
    // 앞의 번호가 그대로 남는다.
    //
    // events는 초안의 이벤트마다 모든 값의 해시다(HashClipEvent). 비었거나 모자라면 모르는 것이다.
    // 하나라도 모르면 되돌린 상태를 알아보지 않고 값을 견준다.
    //
    // keepsPlaces면 세그먼트의 수가 같은 줄에서 값으로 잇지 못한 것을 자리로 잇는다. 클립만 바뀌는
    // 파생 컴포지션에 쓴다.
    Result<void> Read(const AnimationCompositionDraft& draft,
                      Span<const Optional<ContentHash>> events, bool keepsPlaces = false) noexcept;
    // 마지막에 읽은 초안을 고쳐 마무리한 것의 번호를 기억한다. 다음 Read가 같은 구성을 읽으면 이
    // 번호를 쓴다. 할당하지 못했거나 모르는 이벤트가 있으면 기억하지 않는다. 그때는 값을 견주어
    // 잇는다. events는 Read의 것과 같다.
    void Remember(const AnimationCompositionDraft& edited,
                  Span<const Optional<ContentHash>> events) noexcept;

    // 초안의 안쪽 번호(TrackId, SegmentId, SectionId, 이벤트와 커브 초안의 것)에 준 번호다. 읽은
    // 초안을 고치는 동안 새로 생긴 것의 번호도 미리 알려 준다. 그 초안을 에셋에 쓰면 그 번호가
    // 된다. NoId면 NoId다.
    uint32 TrackNumber(uint32 id) const noexcept;
    uint32 SegmentNumber(uint32 id) const noexcept;
    uint32 SectionNumber(uint32 id) const noexcept;
    uint32 EventNumber(uint32 id) const noexcept;
    uint32 EventTrackNumber(uint32 id) const noexcept;
    uint32 CurveNumber(uint32 id) const noexcept;

private:
    static constexpr uint32 NoId = AnimationCompositionDraft::NoId;

    struct Track {
        Name slot{};
        // segments에서 이 줄의 것이 시작하는 자리와 수다.
        uint32 first = 0;
        uint32 count = 0;
        uint32 number = NoId;
        // 앞의 것을 견줄 때만 쓴다. 이미 이어진 것이다.
        bool isLinked = false;
    };

    struct Segment {
        AssetId clip{};
        // clip은 늘 0이다. 번호는 다시 읽으면 달라진다.
        AnimationCompositionSegment value{};
        double start = 0.0;
        uint32 number = NoId;
        bool isLinked = false;
    };

    struct Section {
        Name name{};
        float start = 0.0f;
        Name next{};
        uint32 number = NoId;
        bool isLinked = false;
    };

    struct Event {
        // 모든 값의 해시다. 모르면 비어 있다.
        Optional<ContentHash> hash{};
        Name name{};
        float time = 0.0f;
        // eventTracks의 자리다. 없는 트랙일 수 있다.
        int32 track = 0;
        uint32 number = NoId;
        bool isLinked = false;
    };

    // 이벤트 트랙과 커브다. 이름과 자리로 잇는다.
    struct NamedRow {
        Name name{};
        uint32 index = 0;
        uint32 number = NoId;
        bool isLinked = false;
    };

    struct Content {
        explicit Content(Allocator& allocator) noexcept
            : tracks(allocator), segments(allocator), sections(allocator), events(allocator),
              eventTracks(allocator), curves(allocator) {
        }

        // 배열마다 fn(배열)을 부른다. 차례가 State::numbers의 차례다.
        template <class Fn>
        void Visit(Fn&& fn) noexcept {
            fn(tracks);
            fn(segments);
            fn(sections);
            fn(events);
            fn(eventTracks);
            fn(curves);
        }

        bool KnowsEvents() const noexcept;

        // 마지막에 읽은 것이면 배열의 자리가 초안의 안쪽 번호와 같다.
        Array<Track> tracks;
        Array<Segment> segments;
        Array<Section> sections;
        Array<Event> events;
        Array<NamedRow> eventTracks;
        Array<NamedRow> curves;
    };

    // 종류마다 다음에 줄 번호다.
    struct NextNumbers {
        uint32 track = 0;
        uint32 segment = 0;
        uint32 section = 0;
        uint32 event = 0;
        uint32 eventTrack = 0;
        uint32 curve = 0;
    };

    struct State {
        ContentHash content{};
        // Content::Visit의 차례로 이어 붙인 번호다.
        Array<uint32> numbers;
    };

    // number는 초안의 안쪽 번호다.
    static Result<void> Take(const AnimationCompositionDraft& draft,
                             Span<const Optional<ContentHash>> events, Content& out) noexcept;
    static Result<void> TakeEvents(const AnimationCompositionDraft& draft,
                                   Span<const Optional<ContentHash>> events, Content& out) noexcept;
    static ContentHash HashOf(const Content& content) noexcept;
    // 기억한 상태면 그 번호를 out에 쓴다.
    bool Recall(const ContentHash& hash, Content& out) noexcept;
    void AddState(const ContentHash& hash, Content& content) noexcept;
    // content_와 견주어 next의 번호를 정하고 남은 것에 새 번호를 준다.
    void Link(Content& next, bool keepsPlaces) noexcept;
    void LinkSegments(const Track& before, const Track& after, Content& next,
                      bool keepsPlaces) noexcept;
    void LinkSections(Content& next) noexcept;
    // 이벤트 트랙이 먼저 이어져 있어야 한다.
    void LinkEvents(Content& next) noexcept;

    Allocator& allocator_;
    Content content_;
    // 뒤의 것이 최근에 쓴 것이다.
    Array<State> states_;
    NextNumbers next_;
};

} // namespace rocks::editor
