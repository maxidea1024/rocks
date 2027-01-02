#include "AnimationCompositionItemNumbers.h"

#include "../HashedValues.h"

#include <Animation/Composition/AnimationCompositionSegment.generated.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ValueSame.h>

namespace rocks::editor {

namespace animation_composition_item_numbers {

constexpr uint32 NoId = AnimationCompositionDraft::NoId;

// after에서 아직 번호가 없는 것을 before에서 same인 것에 잇는다. 후보가 여럿이면 앞의 것이다.
template <class Item, class Same>
void LinkBy(Span<Item> before, Span<Item> after, Same&& same) noexcept {
    for (Item& now : after) {
        for (usize index = 0; now.number == NoId && index < before.Size(); ++index) {
            Item& old = before[index];
            if (!old.isLinked && same(old, now)) {
                now.number = old.number;
                old.isLinked = true;
            }
        }
    }
}

// 번호가 없는 것에 새 번호를 준다.
template <class Item>
void NumberRest(Array<Item>& items, uint32& next) noexcept {
    for (Item& item : items) {
        if (item.number == NoId) {
            item.number = next++;
        }
    }
}

// 초안의 안쪽 번호 id의 번호다. 읽은 뒤에 생긴 것은 다음 번호부터 차례로 받는다.
template <class Item>
uint32 NumberOf(const Array<Item>& items, uint32 next, uint32 id) noexcept {
    if (id == NoId) {
        return NoId;
    }

    return id < items.Size() ? items[id].number : next + (id - static_cast<uint32>(items.Size()));
}

// 이름, 그다음에 자리로 잇는다.
template <class Row>
void LinkRows(Array<Row>& before, Array<Row>& after, uint32& next) noexcept {
    LinkBy(before.View(), after.View(),
           [](const Row& a, const Row& b) noexcept { return a.name == b.name; });
    LinkBy(before.View(), after.View(),
           [](const Row& a, const Row& b) noexcept { return a.index == b.index; });
    NumberRest(after, next);
}

// id는 줄의 안쪽 번호를 주는 함수다.
template <class Row, class Id>
Result<void> TakeRow(Name name, uint32 index, Id&& id, Array<Row>& out) noexcept {
    Row row;
    row.name = name;
    row.index = index;
    row.number = id(index);
    return out.TryPushBack(row);
}

template <class Row>
void HashRows(ContentHasher& hasher, const Array<Row>& rows) noexcept {
    AddHashedValue(hasher, static_cast<uint32>(rows.Size()));
    for (const Row& row : rows) {
        AddHashedValue(hasher, row.name);
    }
}

} // namespace animation_composition_item_numbers

AnimationCompositionItemNumbers::AnimationCompositionItemNumbers(Allocator& allocator) noexcept
    : allocator_(allocator), content_(allocator), states_(allocator) {
}

uint32 AnimationCompositionItemNumbers::TrackNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.tracks, next_.track, id);
}

uint32 AnimationCompositionItemNumbers::SegmentNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.segments, next_.segment, id);
}

uint32 AnimationCompositionItemNumbers::SectionNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.sections, next_.section, id);
}

uint32 AnimationCompositionItemNumbers::EventNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.events, next_.event, id);
}

uint32 AnimationCompositionItemNumbers::EventTrackNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.eventTracks, next_.eventTrack, id);
}

uint32 AnimationCompositionItemNumbers::CurveNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.curves, next_.curve, id);
}

bool AnimationCompositionItemNumbers::Content::KnowsEvents() const noexcept {
    for (const Event& event : events) {
        if (!event.hash) {
            return false;
        }
    }

    return true;
}

Result<void> AnimationCompositionItemNumbers::Take(const AnimationCompositionDraft& draft,
                                                   Span<const Optional<ContentHash>> events,
                                                   Content& out) noexcept {
    using namespace animation_composition_item_numbers;
    for (uint32 index = 0; index < draft.TrackCount(); ++index) {
        Track track;
        track.slot = draft.TrackSlot(index);
        track.first = static_cast<uint32>(out.segments.Size());
        track.count = draft.SegmentCount(index);
        track.number = draft.TrackId(index);
        if (auto added = out.tracks.TryPushBack(track); !added) {
            return added;
        }

        for (uint32 at = 0; at < track.count; ++at) {
            Segment segment;
            segment.value = *draft.FindSegmentValue(index, at);
            if (segment.value.clip < draft.Clips().Size()) {
                segment.clip = draft.Clips()[segment.value.clip].asset;
            }

            segment.value.clip = 0;
            segment.start = draft.SegmentStart(index, at);
            segment.number = draft.SegmentId(index, at);
            if (auto added = out.segments.TryPushBack(segment); !added) {
                return added;
            }
        }
    }

    for (uint32 index = 0; index < draft.Sections().Size(); ++index) {
        const AnimationCompositionSection& value = draft.Sections()[index];
        Section section;
        section.name = value.name;
        section.start = value.startTime;
        section.next = value.nextSection;
        section.number = draft.SectionId(index);
        if (auto added = out.sections.TryPushBack(section); !added) {
            return added;
        }
    }

    const AnimationCurveDraft& curves = draft.Curves();
    auto done = TakeEvents(draft, events, out);
    for (uint32 index = 0; done && index < curves.CurveCount(); ++index) {
        done = TakeRow(
            curves.Curve(index)->name, index,
            [&](uint32 at) noexcept { return curves.CurveId(at); }, out.curves);
    }

    return done;
}

Result<void> AnimationCompositionItemNumbers::TakeEvents(const AnimationCompositionDraft& draft,
                                                         Span<const Optional<ContentHash>> events,
                                                         Content& out) noexcept {
    using namespace animation_composition_item_numbers;
    const AnimationEventDraft& from = draft.Events();
    for (uint32 index = 0; index < from.Events().Size(); ++index) {
        const ClipEvent& value = from.Events()[index];
        Event event;
        event.hash = index < events.Size() ? events[index] : Optional<ContentHash>();
        event.name = value.name;
        event.time = value.time;
        event.track = value.track;
        event.number = from.EventId(index);
        if (auto added = out.events.TryPushBack(event); !added) {
            return added;
        }
    }

    auto done = Result<void>::Success();
    for (uint32 index = 0; done && index < from.Tracks().Size(); ++index) {
        done = TakeRow(
            from.Tracks()[index], index, [&](uint32 at) noexcept { return from.TrackId(at); },
            out.eventTracks);
    }

    return done;
}

ContentHash AnimationCompositionItemNumbers::HashOf(const Content& content) noexcept {
    using namespace animation_composition_item_numbers;
    ContentHasher hasher;
    AddHashedValue(hasher, static_cast<uint32>(content.tracks.Size()));
    for (const Track& track : content.tracks) {
        AddHashedValue(hasher, track.slot);
        AddHashedValue(hasher, track.count);
    }

    // 시작은 넣지 않는다. 클립을 다시 임포트해 길이만 바뀌어도 같은 구성이다.
    for (const Segment& segment : content.segments) {
        AddHashedValue(hasher, segment.clip.value.high);
        AddHashedValue(hasher, segment.clip.value.low);
        AddHashedValue(hasher, segment.value.clipStartTime);
        AddHashedValue(hasher, segment.value.clipEndTime);
        AddHashedValue(hasher, segment.value.playRate);
        AddHashedValue(hasher, segment.value.loopCount);
    }

    AddHashedValue(hasher, static_cast<uint32>(content.sections.Size()));
    for (const Section& section : content.sections) {
        AddHashedValue(hasher, section.name);
        AddHashedValue(hasher, section.start);
        AddHashedValue(hasher, section.next);
    }

    // 이벤트의 트랙은 해시에 들어 있다. 모르는 것이 있으면 이 해시를 쓰지 않는다(KnowsEvents).
    AddHashedValue(hasher, static_cast<uint32>(content.events.Size()));
    for (const Event& event : content.events) {
        const ContentHash hash = event.hash ? *event.hash : ContentHash{};
        hasher.Update(Span<const uint8>(hash.bytes, ContentHash::Bytes));
    }

    // 커브의 키는 넣지 않는다. 키가 많고, 이름이 같으면 같은 커브다.
    HashRows(hasher, content.eventTracks);
    HashRows(hasher, content.curves);
    return hasher.Finish();
}

bool AnimationCompositionItemNumbers::Recall(const ContentHash& hash, Content& out) noexcept {
    usize found = states_.Size();
    for (usize index = 0; index < states_.Size(); ++index) {
        found = states_[index].content == hash ? index : found;
    }

    if (found == states_.Size()) {
        return false;
    }

    // 해시가 같으면 항목의 수도 같다.
    const Span<const uint32> numbers = states_[found].numbers.View();
    usize count = 0;
    out.Visit([&](const auto& items) noexcept { count += items.Size(); });
    if (numbers.Size() != count) {
        return false;
    }

    usize at = 0;
    out.Visit([&](auto& items) noexcept {
        for (auto& item : items) {
            item.number = numbers[at++];
        }
    });
    return true;
}

void AnimationCompositionItemNumbers::AddState(const ContentHash& hash, Content& content) noexcept {
    State state{hash, Array<uint32>(allocator_)};
    usize count = 0;
    content.Visit([&](const auto& items) noexcept { count += items.Size(); });
    const bool isReserved = state.numbers.TryReserve(count).IsOk();
    // 같은 구성의 앞 기억은 옛 번호일 수 있으므로 새것을 더하지 못해도 지운다.
    for (usize index = states_.Size(); index-- > 0;) {
        if (states_[index].content == hash) {
            (void)states_.TryRemoveAt(index);
        }
    }

    if (!isReserved) {
        return;
    }

    // 자리를 이미 잡아 실패하지 않는다.
    content.Visit([&](const auto& items) noexcept {
        for (const auto& item : items) {
            (void)state.numbers.TryPushBack(item.number);
        }
    });

    if (states_.Size() >= MaxStates) {
        (void)states_.TryRemoveAt(0);
    }

    // 더하지 못하면 다음에 값을 견주어 잇는다.
    (void)states_.TryPushBack(Move(state));
}

void AnimationCompositionItemNumbers::LinkSegments(const Track& before, const Track& after,
                                                   Content& next, bool keepsPlaces) noexcept {
    using namespace animation_composition_item_numbers;
    const Span<Segment> old = content_.segments.View().Slice(before.first, before.count);
    const Span<Segment> now = next.segments.View().Slice(after.first, after.count);
    const auto sameValue = [](const Segment& a, const Segment& b) noexcept {
        return a.clip == b.clip && rocks::detail::SameValue(a.value, b.value);
    };
    LinkBy(old, now, [&](const Segment& a, const Segment& b) noexcept {
        return sameValue(a, b) && math::Abs(a.start - b.start) <= AnimationCompositionTimeTolerance;
    });
    LinkBy(old, now, sameValue);
    // 없어진 클립끼리는 같은 클립인지 알 수 없다.
    LinkBy(old, now, [](const Segment& a, const Segment& b) noexcept {
        return !a.clip.IsNull() && a.clip == b.clip;
    });
    for (usize index = 0; keepsPlaces && old.Size() == now.Size() && index < now.Size(); ++index) {
        if (now[index].number == NoId && !old[index].isLinked) {
            now[index].number = old[index].number;
            old[index].isLinked = true;
        }
    }
}

void AnimationCompositionItemNumbers::Link(Content& next, bool keepsPlaces) noexcept {
    using namespace animation_composition_item_numbers;
    content_.Visit([](auto& items) noexcept {
        for (auto& item : items) {
            item.isLinked = false;
        }
    });
    next.Visit([](auto& items) noexcept {
        for (auto& item : items) {
            item.number = NoId;
        }
    });

    LinkBy(content_.tracks.View(), next.tracks.View(),
           [](const Track& a, const Track& b) noexcept { return a.slot == b.slot; });
    LinkBy(content_.tracks.View(), next.tracks.View(),
           [&](const Track& a, const Track& b) noexcept {
               bool isSame = a.count == b.count && a.count > 0;
               for (uint32 index = 0; isSame && index < a.count; ++index) {
                   const Segment& old = content_.segments[a.first + index];
                   const Segment& now = next.segments[b.first + index];
                   isSame = old.clip == now.clip && rocks::detail::SameValue(old.value, now.value);
               }

               return isSame;
           });
    // 이어진 줄 안에서만 세그먼트를 잇는다.
    for (const Track& after : next.tracks) {
        for (const Track& before : content_.tracks) {
            if (after.number != NoId && after.number == before.number) {
                LinkSegments(before, after, next, keepsPlaces);
            }
        }
    }

    NumberRest(next.tracks, next_.track);
    NumberRest(next.segments, next_.segment);
    LinkSections(next);
    LinkRows(content_.eventTracks, next.eventTracks, next_.eventTrack);
    LinkRows(content_.curves, next.curves, next_.curve);
    LinkEvents(next);
}

void AnimationCompositionItemNumbers::LinkSections(Content& next) noexcept {
    using namespace animation_composition_item_numbers;
    LinkBy(content_.sections.View(), next.sections.View(),
           [](const Section& a, const Section& b) noexcept {
               return a.name == b.name && rocks::detail::SameValue(a.start, b.start);
           });
    LinkBy(content_.sections.View(), next.sections.View(),
           [](const Section& a, const Section& b) noexcept { return a.name == b.name; });
    LinkBy(content_.sections.View(), next.sections.View(),
           [](const Section& a, const Section& b) noexcept {
               return rocks::detail::SameValue(a.start, b.start);
           });

    NumberRest(next.sections, next_.section);
}

void AnimationCompositionItemNumbers::LinkEvents(Content& next) noexcept {
    using namespace animation_composition_item_numbers;
    // 자리가 아니라 이어진 트랙으로 견준다. 앞에 트랙이 들어와도 같은 트랙이다.
    const auto trackOf = [](const Content& content, const Event& event) noexcept {
        return event.track >= 0 && static_cast<usize>(event.track) < content.eventTracks.Size()
                   ? content.eventTracks[static_cast<usize>(event.track)].number
                   : NoId;
    };
    const auto sameTrack = [&](const Event& a, const Event& b) noexcept {
        const uint32 before = trackOf(content_, a);
        const uint32 after = trackOf(next, b);
        return before == after && (before != NoId || a.track == b.track);
    };
    LinkBy(content_.events.View(), next.events.View(),
           [](const Event& a, const Event& b) noexcept { return a.hash && a.hash == b.hash; });
    LinkBy(
        content_.events.View(), next.events.View(), [&](const Event& a, const Event& b) noexcept {
            return a.name == b.name && rocks::detail::SameValue(a.time, b.time) && sameTrack(a, b);
        });
    LinkBy(content_.events.View(), next.events.View(),
           [&](const Event& a, const Event& b) noexcept {
               return a.name == b.name && sameTrack(a, b);
           });
    NumberRest(next.events, next_.event);
}

Result<void> AnimationCompositionItemNumbers::Read(const AnimationCompositionDraft& draft,
                                                   Span<const Optional<ContentHash>> events,
                                                   bool keepsPlaces) noexcept {
    Content next(allocator_);
    if (auto taken = Take(draft, events, next); !taken) {
        return taken;
    }

    const bool isKnown = next.KnowsEvents();
    const ContentHash hash = HashOf(next);
    if (!isKnown || !Recall(hash, next)) {
        Link(next, keepsPlaces);
    }

    // 다시 넣어 최근에 쓴 것으로 만든다.
    if (isKnown) {
        AddState(hash, next);
    }

    content_ = Move(next);
    return Result<void>::Success();
}

void AnimationCompositionItemNumbers::Remember(const AnimationCompositionDraft& edited,
                                               Span<const Optional<ContentHash>> events) noexcept {
    using namespace animation_composition_item_numbers;
    Content next(allocator_);
    if (!Take(edited, events, next) || !next.KnowsEvents()) {
        return;
    }

    // 새로 생긴 것의 번호는 다시 주지 않는다. 다음 번호는 모두 바꾼 뒤에 올린다.
    NextNumbers after = next_;
    const auto number = [](auto& items, const auto& known, uint32 from, uint32& to) noexcept {
        for (auto& item : items) {
            item.number = NumberOf(known, from, item.number);
            to = math::Max(to, item.number + 1);
        }
    };
    number(next.tracks, content_.tracks, next_.track, after.track);
    number(next.segments, content_.segments, next_.segment, after.segment);
    number(next.sections, content_.sections, next_.section, after.section);
    number(next.events, content_.events, next_.event, after.event);
    number(next.eventTracks, content_.eventTracks, next_.eventTrack, after.eventTrack);
    number(next.curves, content_.curves, next_.curve, after.curve);
    AddState(HashOf(next), next);
    next_ = after;
}

} // namespace rocks::editor
