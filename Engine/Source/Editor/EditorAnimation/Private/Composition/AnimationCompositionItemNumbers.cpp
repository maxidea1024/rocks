#include "AnimationCompositionItemNumbers.h"

#include <Animation/Composition/AnimationCompositionSegment.generated.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ValueSame.h>

namespace rocks::editor {

namespace animation_composition_item_numbers {

constexpr uint32 NoId = AnimationCompositionDraft::NoId;

// 구조체를 통째로 넣지 않는다. 사이의 빈 byte는 값이 정해져 있지 않다.
template <class T>
void AddValue(ContentHasher& hasher, const T& value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
}

void AddName(ContentHasher& hasher, const Name& name) noexcept {
    AddValue(hasher, name.domain);
    AddValue(hasher, name.id);
    AddValue(hasher, name.displayId);
    AddValue(hasher, name.number);
    AddValue(hasher, name.kind);
}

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

} // namespace animation_composition_item_numbers

AnimationCompositionItemNumbers::AnimationCompositionItemNumbers(Allocator& allocator) noexcept
    : allocator_(allocator), content_(allocator), states_(allocator) {
}

uint32 AnimationCompositionItemNumbers::TrackNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.tracks, nextTrack_, id);
}

uint32 AnimationCompositionItemNumbers::SegmentNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.segments, nextSegment_, id);
}

uint32 AnimationCompositionItemNumbers::SectionNumber(uint32 id) const noexcept {
    return animation_composition_item_numbers::NumberOf(content_.sections, nextSection_, id);
}

Result<void> AnimationCompositionItemNumbers::Take(const AnimationCompositionDraft& draft,
                                                   Content& out) noexcept {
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

    return Result<void>::Success();
}

ContentHash AnimationCompositionItemNumbers::HashOf(const Content& content) noexcept {
    using namespace animation_composition_item_numbers;
    ContentHasher hasher;
    AddValue(hasher, static_cast<uint32>(content.tracks.Size()));
    for (const Track& track : content.tracks) {
        AddName(hasher, track.slot);
        AddValue(hasher, track.count);
    }

    // 시작은 넣지 않는다. 클립을 다시 임포트해 길이만 바뀌어도 같은 구성이다.
    for (const Segment& segment : content.segments) {
        AddValue(hasher, segment.clip.value.high);
        AddValue(hasher, segment.clip.value.low);
        AddValue(hasher, segment.value.clipStartTime);
        AddValue(hasher, segment.value.clipEndTime);
        AddValue(hasher, segment.value.playRate);
        AddValue(hasher, segment.value.loopCount);
    }

    for (const Section& section : content.sections) {
        AddName(hasher, section.name);
        AddValue(hasher, section.start);
        AddName(hasher, section.next);
    }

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
    if (numbers.Size() != out.tracks.Size() + out.segments.Size() + out.sections.Size()) {
        return false;
    }

    usize at = 0;
    for (Track& track : out.tracks) {
        track.number = numbers[at++];
    }

    for (Segment& segment : out.segments) {
        segment.number = numbers[at++];
    }

    for (Section& section : out.sections) {
        section.number = numbers[at++];
    }

    return true;
}

void AnimationCompositionItemNumbers::AddState(const ContentHash& hash,
                                               const Content& content) noexcept {
    State state{hash, Array<uint32>(allocator_)};
    const usize count = content.tracks.Size() + content.segments.Size() + content.sections.Size();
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
    for (const Track& track : content.tracks) {
        (void)state.numbers.TryPushBack(track.number);
    }

    for (const Segment& segment : content.segments) {
        (void)state.numbers.TryPushBack(segment.number);
    }

    for (const Section& section : content.sections) {
        (void)state.numbers.TryPushBack(section.number);
    }

    if (states_.Size() >= MaxStates) {
        (void)states_.TryRemoveAt(0);
    }

    // 더하지 못하면 다음에 값을 견주어 잇는다.
    (void)states_.TryPushBack(Move(state));
}

void AnimationCompositionItemNumbers::LinkSegments(const Track& before, const Track& after,
                                                   Content& next) noexcept {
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
}

void AnimationCompositionItemNumbers::Link(Content& next) noexcept {
    using namespace animation_composition_item_numbers;
    const auto reset = [](auto& items) noexcept {
        for (auto& item : items) {
            item.isLinked = false;
        }
    };
    reset(content_.tracks);
    reset(content_.segments);
    reset(content_.sections);
    const auto clear = [](auto& items) noexcept {
        for (auto& item : items) {
            item.number = NoId;
        }
    };
    clear(next.tracks);
    clear(next.segments);
    clear(next.sections);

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
                LinkSegments(before, after, next);
            }
        }
    }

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

    NumberRest(next.tracks, nextTrack_);
    NumberRest(next.segments, nextSegment_);
    NumberRest(next.sections, nextSection_);
}

Result<void>
AnimationCompositionItemNumbers::Read(const AnimationCompositionDraft& draft) noexcept {
    Content next(allocator_);
    if (auto taken = Take(draft, next); !taken) {
        return taken;
    }

    const ContentHash hash = HashOf(next);
    if (!Recall(hash, next)) {
        Link(next);
    }

    // 다시 넣어 최근에 쓴 것으로 만든다.
    AddState(hash, next);
    content_ = Move(next);
    return Result<void>::Success();
}

void AnimationCompositionItemNumbers::Remember(const AnimationCompositionDraft& edited) noexcept {
    Content next(allocator_);
    if (!Take(edited, next)) {
        return;
    }

    // 새로 생긴 것의 번호는 다시 주지 않는다. 다음 번호는 모두 바꾼 뒤에 올린다.
    uint32 nextTrack = nextTrack_;
    uint32 nextSegment = nextSegment_;
    uint32 nextSection = nextSection_;
    for (Track& track : next.tracks) {
        track.number = TrackNumber(track.number);
        nextTrack = math::Max(nextTrack, track.number + 1);
    }

    for (Segment& segment : next.segments) {
        segment.number = SegmentNumber(segment.number);
        nextSegment = math::Max(nextSegment, segment.number + 1);
    }

    for (Section& section : next.sections) {
        section.number = SectionNumber(section.number);
        nextSection = math::Max(nextSection, section.number + 1);
    }

    AddState(HashOf(next), next);
    nextTrack_ = nextTrack;
    nextSegment_ = nextSegment;
    nextSection_ = nextSection;
}

} // namespace rocks::editor
