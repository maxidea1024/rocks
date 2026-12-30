#include <Animation/Composition/AnimationCompositionSection.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimeline.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

uint32 AnimationCompositionTimeline::FindSection(Name name) const noexcept {
    for (uint32 index = 0; index < SectionCount(); ++index) {
        if (sections_[index].name == name) {
            return index;
        }
    }

    return AnimationCompositionNoSection;
}

uint32 AnimationCompositionTimeline::SectionAt(float position) const noexcept {
    // 비교 방향 덕분에 NaN도 걸린다.
    if (!(position >= 0.0f && position <= Length()) || sections_.IsEmpty()) {
        return AnimationCompositionNoSection;
    }

    uint32 found = 0;
    for (uint32 index = 1; index < SectionCount() && sections_[index].start <= position; ++index) {
        found = index;
    }

    return found;
}

Result<void> AnimationCompositionTimeline::SetLink(const AnimationCompositionLink& link) noexcept {
    if (auto changed = SetNext(link); !changed) {
        return changed;
    }

    UpdatePreviousSections();
    return Result<void>::Success();
}

Result<void> AnimationCompositionTimeline::SetNext(const AnimationCompositionLink& link) noexcept {
    const uint32 section = FindSection(link.section);
    if (section == AnimationCompositionNoSection) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    uint32 next = AnimationCompositionNoSection;
    if (!link.nextSection.IsNone()) {
        next = FindSection(link.nextSection);
        if (next == AnimationCompositionNoSection) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    sections_[section].next = next;
    return Result<void>::Success();
}

void AnimationCompositionTimeline::UpdatePreviousSections() noexcept {
    for (AnimationCompositionTimelineSection& section : sections_) {
        section.previous = AnimationCompositionNoSection;
    }

    // 앞에서부터 덮어쓰므로 뒤에 놓인 섹션이 남는다.
    for (uint32 index = 0; index < SectionCount(); ++index) {
        const uint32 next = sections_[index].next;
        if (next != AnimationCompositionNoSection) {
            sections_[next].previous = index;
        }
    }
}

Result<void> BuildAnimationCompositionTimeline(Span<const AnimationCompositionSection> sections,
                                               float length,
                                               Span<const AnimationCompositionLink> links,
                                               AnimationCompositionTimeline& out) noexcept {
    if (sections.IsEmpty() || sections[0].startTime != 0.0f || !math::IsFinite(length)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AnimationCompositionTimeline built(out.sections_.GetAllocator());
    if (auto reserved = built.sections_.TryReserve(sections.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < sections.Size(); ++index) {
        AnimationCompositionTimelineSection section;
        section.name = sections[index].name;
        // 연결을 이름으로 찾으므로 이름이 겹치면 엉뚱한 섹션에 이어진다.
        if (built.FindSection(section.name) != AnimationCompositionNoSection) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        section.start = sections[index].startTime;
        section.end = index + 1 < sections.Size() ? sections[index + 1].startTime : length;
        // 길이가 0인 섹션을 허용하면 반복 한 바퀴의 길이가 0이 될 수 있다. NaN도 걸린다.
        if (!(section.start < section.end)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 자리를 이미 잡아 실패하지 않는다.
        (void)built.sections_.TryPushBack(section);
    }

    for (const AnimationCompositionSection& section : sections) {
        if (auto linked = built.SetNext({section.name, section.nextSection}); !linked) {
            return linked;
        }
    }

    for (const AnimationCompositionLink& link : links) {
        if (auto linked = built.SetNext(link); !linked) {
            return linked;
        }
    }

    built.UpdatePreviousSections();
    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
