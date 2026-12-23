#include <Animation/Composition/AnimationCompositionSection.h>
#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimeline.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// ACM2a 시험이다(Docs/Design/AnimationComposition 5.1–5.3, 11.2절): 타임라인, 위치, 시간 범위, 끝에
// 닿는 시간.
namespace rocks::test {
namespace composition_timeline_tests_file {

// 섹션 번호다: Intro [0, 0.5) → Loop, Loop [0.5, 1.25) → Loop, End [1.25, 1.5]. 모두 이진 소수라
// 결과를 정확히 비교한다.
constexpr uint32 Intro = 0;
constexpr uint32 Loop = 1;
constexpr uint32 End = 2;
constexpr float Length = 1.5f;
constexpr uint32 ManyRanges = 1000000;

struct SectionText {
    StringView name;
    float start = 0.0f;
    StringView next;
};

struct TimelineFixture {
    TimelineFixture() noexcept : names(allocator), timeline(allocator), ranges(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
    }

    Name N(StringView text) noexcept {
        if (text.IsEmpty()) {
            return Name{};
        }

        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    Result<void> Build(std::initializer_list<SectionText> texts, float length,
                       Span<const AnimationCompositionLink> links = {}) noexcept {
        Array<AnimationCompositionSection> sections(allocator);
        for (const SectionText& text : texts) {
            AnimationCompositionSection section;
            section.name = N(text.name);
            section.startTime = text.start;
            section.nextSection = N(text.next);
            if (auto pushed = sections.TryPushBack(section); !pushed) {
                return pushed;
            }
        }

        return BuildAnimationCompositionTimeline(sections.View(), length, links, timeline);
    }

    bool BuildCombo() noexcept {
        return ready &&
               Build({{"Intro", 0.0f, "Loop"}, {"Loop", 0.5f, "Loop"}, {"End", 1.25f, ""}}, Length)
                   .IsOk();
    }

    // Loop 다음을 End로 바꿔 끝이 있는 재생으로 만든다.
    bool LeaveLoop() noexcept {
        return timeline.SetLink({N("Loop"), N("End")}).IsOk();
    }

    // elapsed의 섹션과 위치가 정확히 같고 끝에 닿지 않았는지다.
    bool IsAt(const AnimationCompositionStart& start, double elapsed, uint32 section,
              float position) const noexcept {
        const auto found = LocateAnimationComposition(timeline, start, elapsed);
        return !found.reachedEnd && found.section == section && found.position == position &&
               found.endedAt == 0.0;
    }

    bool IsEndedAt(const AnimationCompositionStart& start, double elapsed, uint32 section,
                   float position, double endedAt) const noexcept {
        const auto found = LocateAnimationComposition(timeline, start, elapsed);
        return found.reachedEnd && found.section == section && found.position == position &&
               found.endedAt == endedAt;
    }

    SystemAllocator allocator;
    NamePool names;
    AnimationCompositionTimeline timeline;
    Array<AnimationCompositionRange> ranges;
    bool ready = false;
};

AnimationCompositionStart StartAt(uint32 section, float position, float rate) noexcept {
    AnimationCompositionStart start;
    start.section = section;
    start.position = position;
    start.rate = rate;
    return start;
}

bool SameRange(const AnimationCompositionRange& range, uint32 section, float begin, float end,
               double elapsed) noexcept {
    return range.section == section && range.begin == begin && range.end == end &&
           range.elapsedAtBegin == elapsed;
}

// total초를 parts번으로 나눠 모은 범위를 out에 이어 붙인다. 나눈 자리에서 이어지는 두 범위는 하나로
// 합친다. 나눈 자리마다 위치가 앞 범위의 끝과 같은지도 본다.
bool CollectInParts(const AnimationCompositionTimeline& timeline,
                    const AnimationCompositionStart& start, double total, uint32 parts,
                    Array<AnimationCompositionRange>& out) noexcept {
    Array<AnimationCompositionRange> part(out.GetAllocator());
    out.Clear();
    double from = 0.0;
    for (uint32 index = 1; index <= parts; ++index) {
        const double to = index == parts ? total : total * index / parts;
        part.Clear();
        auto collected =
            CollectAnimationCompositionRanges(timeline, start, from, to, ManyRanges, part);
        if (!collected || !collected.Value()) {
            return false;
        }

        for (usize entry = 0; entry < part.Size(); ++entry) {
            const AnimationCompositionRange& range = part[entry];
            const bool continues = entry == 0 && !out.IsEmpty() &&
                                   out.Last().section == range.section &&
                                   out.Last().end == range.begin;
            if (continues) {
                out.Last().end = range.end;
            } else if (!out.TryPushBack(range)) {
                return false;
            }
        }

        const auto now = LocateAnimationComposition(timeline, start, to);
        // to가 섹션의 끝이면 위치는 이미 다음 섹션이다.
        if (!out.IsEmpty() && now.section == out.Last().section && !now.reachedEnd &&
            now.position != out.Last().end && now.position != timeline.Section(now.section).start &&
            now.position != timeline.Section(now.section).end) {
            return false;
        }

        from = to;
    }

    return true;
}

bool SameRanges(const Array<AnimationCompositionRange>& left,
                const Array<AnimationCompositionRange>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!SameRange(left[index], right[index].section, right[index].begin, right[index].end,
                       right[index].elapsedAtBegin)) {
            return false;
        }
    }

    return true;
}

} // namespace composition_timeline_tests_file

using namespace composition_timeline_tests_file;

TEST(CompositionTimeline_Build) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo());
    const AnimationCompositionTimeline& timeline = fixture.timeline;
    REQUIRE(timeline.SectionCount() == 3);
    CHECK(timeline.Length() == Length);
    CHECK(timeline.Section(Intro).start == 0.0f && timeline.Section(Intro).end == 0.5f);
    CHECK(timeline.Section(Loop).start == 0.5f && timeline.Section(Loop).end == 1.25f);
    CHECK(timeline.Section(End).start == 1.25f && timeline.Section(End).end == Length);
    CHECK(timeline.Section(Intro).next == Loop && timeline.Section(Loop).next == Loop);
    CHECK(timeline.Section(End).next == AnimationCompositionNoSection);
    // Loop를 가리키는 Intro와 Loop 가운데 뒤에 놓인 Loop다.
    CHECK(timeline.Section(Loop).previous == Loop);
    CHECK(timeline.Section(Intro).previous == AnimationCompositionNoSection);
    CHECK(timeline.Section(End).previous == AnimationCompositionNoSection);

    CHECK(timeline.FindSection(fixture.N("End")) == End);
    CHECK(timeline.FindSection(fixture.N("Finish")) == AnimationCompositionNoSection);
    CHECK(timeline.FindSection(Name{}) == AnimationCompositionNoSection);

    CHECK(timeline.SectionAt(0.0f) == Intro);
    CHECK(timeline.SectionAt(0.5f) == Loop);
    CHECK(timeline.SectionAt(1.0f) == Loop);
    CHECK(timeline.SectionAt(Length) == End);
    CHECK(timeline.SectionAt(1.625f) == AnimationCompositionNoSection);
    CHECK(timeline.SectionAt(-0.125f) == AnimationCompositionNoSection);
    CHECK(timeline.SectionAt(platform::PlatformMath::QuietNaN<float>()) ==
          AnimationCompositionNoSection);

    const AnimationCompositionTimeline empty(fixture.allocator);
    CHECK(empty.Length() == 0.0f && empty.SectionAt(0.0f) == AnimationCompositionNoSection);
}

TEST(CompositionTimeline_BuildRejects) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo());
    const auto fails = [&](std::initializer_list<SectionText> texts, float length,
                           ErrorCode error) noexcept {
        const auto built = fixture.Build(texts, length);
        // 실패하면 앞에 만든 타임라인이 그대로다.
        return !built && built.Error() == error && fixture.timeline.SectionCount() == 3;
    };
    CHECK(fails({}, 1.0f, ErrorCode::InvalidArgument));
    CHECK(fails({{"A", 0.25f, ""}}, 1.0f, ErrorCode::InvalidArgument));
    CHECK(fails({{"A", 0.0f, ""}}, 0.0f, ErrorCode::InvalidArgument));
    CHECK(fails({{"A", 0.0f, ""}}, platform::PlatformMath::QuietNaN<float>(),
                ErrorCode::InvalidArgument));
    CHECK(fails({{"A", 0.0f, ""}}, platform::PlatformMath::Infinity<float>(),
                ErrorCode::InvalidArgument));
    CHECK(fails({{"A", 0.0f, ""}, {"B", 0.0f, ""}}, 1.0f, ErrorCode::InvalidArgument));
    CHECK(fails({{"A", 0.0f, ""}, {"B", 0.5f, ""}, {"C", 0.25f, ""}}, 1.0f,
                ErrorCode::InvalidArgument));
    CHECK(fails({{"A", 0.0f, ""}, {"B", 1.0f, ""}}, 1.0f, ErrorCode::InvalidArgument));
    CHECK(fails({{"A", 0.0f, "Missing"}}, 1.0f, ErrorCode::NotFound));
}

TEST(CompositionTimeline_Links) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo());
    AnimationCompositionTimeline& timeline = fixture.timeline;
    CHECK(timeline.SetLink({fixture.N("Loop"), fixture.N("End")}));
    CHECK(timeline.Section(Loop).next == End && timeline.Section(End).previous == Loop);
    CHECK(timeline.Section(Loop).previous == Intro);

    // 연결한 순서가 아니라 놓인 순서로 이전 섹션을 고른다.
    CHECK(timeline.SetLink({fixture.N("End"), fixture.N("Loop")}));
    CHECK(timeline.SetLink({fixture.N("Intro"), fixture.N("Loop")}));
    CHECK(timeline.Section(Loop).previous == End);

    CHECK(timeline.SetLink({fixture.N("End"), Name{}}));
    CHECK(timeline.Section(End).next == AnimationCompositionNoSection);
    CHECK(timeline.Section(Loop).previous == Intro);

    const auto unknownSection = timeline.SetLink({fixture.N("Missing"), fixture.N("End")});
    const auto unknownNext = timeline.SetLink({fixture.N("Loop"), fixture.N("Missing")});
    CHECK(!unknownSection && unknownSection.Error() == ErrorCode::NotFound);
    CHECK(!unknownNext && unknownNext.Error() == ErrorCode::NotFound);
    CHECK(timeline.Section(Loop).next == End);

    // 만들 때 덮어쓴 연결은 앞에서부터 적용한다.
    const AnimationCompositionLink links[] = {{fixture.N("A"), Name{}},
                                              {fixture.N("A"), fixture.N("B")}};
    REQUIRE(fixture.Build({{"A", 0.0f, "A"}, {"B", 0.5f, ""}}, 1.0f, links));
    CHECK(timeline.Section(0).next == 1 && timeline.Section(1).previous == 0);
    const AnimationCompositionLink missing[] = {{fixture.N("Missing"), Name{}}};
    const auto rejected = fixture.Build({{"A", 0.0f, "A"}}, 1.0f, missing);
    CHECK(!rejected && rejected.Error() == ErrorCode::NotFound);
    CHECK(timeline.SectionCount() == 2);
}

TEST(CompositionTimeline_LocateForward) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo());
    const AnimationCompositionStart start = StartAt(Intro, 0.0f, 1.0f);
    CHECK(fixture.IsAt(start, 0.0, Intro, 0.0f));
    CHECK(fixture.IsAt(start, 0.25, Intro, 0.25f));
    // 끝나는 순간에는 이미 다음 섹션이다.
    CHECK(fixture.IsAt(start, 0.5, Loop, 0.5f));
    CHECK(fixture.IsAt(start, 1.0, Loop, 1.0f));
    CHECK(fixture.IsAt(start, 1.25, Loop, 0.5f));
    // 0.5초 뒤 0.75초짜리 반복을 천만 바퀴 돌아도 위치가 정확하다.
    constexpr double ManyLaps = 1.0e7;
    CHECK(fixture.IsAt(start, 0.5 + 0.75 * ManyLaps, Loop, 0.5f));
    CHECK(fixture.IsAt(start, 0.5 + 0.75 * ManyLaps + 0.25, Loop, 0.75f));
    // 배율 2면 두 배 빠르다.
    CHECK(fixture.IsAt(StartAt(Intro, 0.0f, 2.0f), 0.5, Loop, 1.0f));

    REQUIRE(fixture.LeaveLoop());
    CHECK(fixture.IsAt(start, 1.25, End, 1.25f));
    CHECK(fixture.IsAt(start, 1.375, End, 1.375f));
    CHECK(fixture.IsEndedAt(start, 1.5, End, Length, 1.5));
    CHECK(fixture.IsEndedAt(start, 100.0, End, Length, 1.5));
    CHECK(fixture.IsEndedAt(StartAt(Loop, 0.75f, 2.0f), 1.0, End, Length, 0.375));
}

TEST(CompositionTimeline_LocateReverse) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo());
    // Loop의 이전 섹션은 Loop다. 끝없이 되돈다.
    CHECK(fixture.IsAt(StartAt(Loop, 1.0f, -1.0f), 0.25, Loop, 0.75f));
    CHECK(fixture.IsAt(StartAt(Loop, 1.0f, -1.0f), 0.5, Loop, 1.25f));
    CHECK(fixture.IsAt(StartAt(Loop, 1.0f, -1.0f), 0.5 + 0.75 * 1000.0, Loop, 1.25f));

    REQUIRE(fixture.LeaveLoop());
    const AnimationCompositionStart start = StartAt(End, Length, -1.0f);
    CHECK(fixture.IsAt(start, 0.0, End, Length));
    CHECK(fixture.IsAt(start, 0.25, Loop, 1.25f));
    CHECK(fixture.IsAt(start, 0.5, Loop, 1.0f));
    CHECK(fixture.IsAt(start, 1.0, Intro, 0.5f));
    CHECK(fixture.IsEndedAt(start, 1.5, Intro, 0.0f, 1.5));
}

TEST(CompositionTimeline_LocateStill) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo() && fixture.LeaveLoop());
    // 배율 0이면 끝에 있어도 움직이지 않고 끝에 닿지 않는다.
    CHECK(fixture.IsAt(StartAt(Loop, 0.75f, 0.0f), 100.0, Loop, 0.75f));
    CHECK(fixture.IsAt(StartAt(End, Length, 0.0f), 100.0, End, Length));
    // 섹션 끝에서 시작하면 바로 다음 섹션이다. 이어질 섹션이 없으면 바로 끝이다.
    CHECK(fixture.IsAt(StartAt(Intro, 0.5f, 1.0f), 0.0, Loop, 0.5f));
    CHECK(fixture.IsAt(StartAt(Loop, 0.5f, -1.0f), 0.0, Intro, 0.5f));
    CHECK(fixture.IsEndedAt(StartAt(End, Length, 1.0f), 0.0, End, Length, 0.0));

    // 중간에 배율의 부호를 바꾸면 그 자리에서 되돌아간다.
    const auto turned =
        LocateAnimationComposition(fixture.timeline, StartAt(Intro, 0.0f, 1.0f), 0.75);
    CHECK(turned.section == Loop && turned.position == 0.75f);
    CHECK(fixture.IsAt(StartAt(turned.section, turned.position, -1.0f), 0.5, Intro, 0.25f));
}

TEST(CompositionTimeline_Ranges) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo());
    Array<AnimationCompositionRange>& ranges = fixture.ranges;
    const AnimationCompositionStart start = StartAt(Intro, 0.0f, 1.0f);
    auto collected =
        CollectAnimationCompositionRanges(fixture.timeline, start, 0.25, 2.25, ManyRanges, ranges);
    REQUIRE(collected && collected.Value());
    REQUIRE(ranges.Size() == 4);
    CHECK(SameRange(ranges[0], Intro, 0.25f, 0.5f, 0.25));
    CHECK(SameRange(ranges[1], Loop, 0.5f, 1.25f, 0.5));
    CHECK(SameRange(ranges[2], Loop, 0.5f, 1.25f, 1.25));
    CHECK(SameRange(ranges[3], Loop, 0.5f, 0.75f, 2.0));

    // to에 섹션이 끝나면 다음 섹션은 다음 호출에서 나온다. 결과는 뒤에 덧붙는다.
    ranges.Clear();
    REQUIRE(
        CollectAnimationCompositionRanges(fixture.timeline, start, 0.0, 0.5, ManyRanges, ranges));
    REQUIRE(ranges.Size() == 1);
    REQUIRE(
        CollectAnimationCompositionRanges(fixture.timeline, start, 0.5, 0.75, ManyRanges, ranges));
    REQUIRE(ranges.Size() == 2);
    CHECK(SameRange(ranges[0], Intro, 0.0f, 0.5f, 0.0));
    CHECK(SameRange(ranges[1], Loop, 0.5f, 0.75f, 0.5));

    // 잘리면 앞에서부터 담고 거짓이다. 수가 딱 맞으면 참이다.
    ranges.Clear();
    collected = CollectAnimationCompositionRanges(fixture.timeline, start, 0.25, 2.25, 3, ranges);
    CHECK(collected && !collected.Value());
    REQUIRE(ranges.Size() == 3);
    CHECK(SameRange(ranges[2], Loop, 0.5f, 1.25f, 1.25));
    ranges.Clear();
    collected = CollectAnimationCompositionRanges(fixture.timeline, start, 0.25, 2.25, 4, ranges);
    CHECK(collected && collected.Value() && ranges.Size() == 4);

    // 지나간 시간이나 움직임이 없으면 범위가 없다.
    ranges.Clear();
    CHECK(CollectAnimationCompositionRanges(fixture.timeline, start, 1.0, 1.0, ManyRanges, ranges));
    CHECK(CollectAnimationCompositionRanges(fixture.timeline, StartAt(Loop, 0.75f, 0.0f), 0.0, 10.0,
                                            ManyRanges, ranges));
    REQUIRE(fixture.LeaveLoop());
    CHECK(
        CollectAnimationCompositionRanges(fixture.timeline, start, 1.5, 10.0, ManyRanges, ranges));
    CHECK(ranges.IsEmpty());

    // 끝에 닿으면 거기까지만 나온다. 역재생이면 begin이 더 크다.
    CHECK(CollectAnimationCompositionRanges(fixture.timeline, StartAt(End, Length, -1.0f), 0.0,
                                            10.0, ManyRanges, ranges));
    REQUIRE(ranges.Size() == 3);
    CHECK(SameRange(ranges[0], End, Length, 1.25f, 0.0));
    CHECK(SameRange(ranges[1], Loop, 1.25f, 0.5f, 0.25));
    CHECK(SameRange(ranges[2], Intro, 0.5f, 0.0f, 1.0));
}

TEST(CompositionTimeline_SplitsAgree) {
    constexpr double Total = 97.3;
    constexpr uint32 SplitCounts[] = {7, 1000};
    // 이진 소수가 아닌 시간과 배율이라 반올림이 생긴다.
    constexpr float Rates[] = {1.0f, 0.7f, 3.3f, -1.0f, -0.7f, -3.3f};
    TimelineFixture fixture;
    REQUIRE(fixture.ready);
    Array<AnimationCompositionRange>& whole = fixture.ranges;
    Array<AnimationCompositionRange> split(fixture.allocator);
    const auto agrees = [&]() noexcept {
        for (const float rate : Rates) {
            for (uint32 section = 0; section < fixture.timeline.SectionCount(); ++section) {
                const AnimationCompositionTimelineSection& value =
                    fixture.timeline.Section(section);
                const AnimationCompositionStart start =
                    StartAt(section, value.start + (value.end - value.start) * 0.5f, rate);
                if (!CollectInParts(fixture.timeline, start, Total, 1, whole) || whole.IsEmpty()) {
                    return false;
                }

                for (const uint32 parts : SplitCounts) {
                    if (!CollectInParts(fixture.timeline, start, Total, parts, split) ||
                        !SameRanges(whole, split)) {
                        return false;
                    }
                }
            }
        }

        return true;
    };

    // 자기 반복.
    REQUIRE(fixture.Build({{"A", 0.0f, "B"}, {"B", 0.3f, "B"}, {"C", 0.71f, ""}}, 1.13f));
    CHECK(agrees());
    // 여러 섹션 반복으로 들어가는 길이 있고, 순서대로 놓이지 않은 연결이다.
    REQUIRE(fixture.Build({{"A", 0.0f, "D"}, {"B", 0.3f, "D"}, {"C", 0.71f, "B"}, {"D", 0.9f, "C"}},
                          1.13f));
    CHECK(agrees());
    // 끝이 있는 재생이다.
    REQUIRE(fixture.Build({{"A", 0.0f, "C"}, {"B", 0.3f, ""}, {"C", 0.71f, "B"}}, 1.13f));
    CHECK(agrees());
}

TEST(CompositionTimeline_End) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo());
    const AnimationCompositionStart start = StartAt(Intro, 0.0f, 1.0f);
    CHECK(!FindAnimationCompositionEnd(fixture.timeline, start));

    REQUIRE(fixture.LeaveLoop());
    auto end = FindAnimationCompositionEnd(fixture.timeline, start);
    REQUIRE(end);
    CHECK(end->endedAt == 1.5 && end->lastSectionAt == 1.25);
    // 이미 마지막 섹션이면 들어간 시간은 0이다.
    end = FindAnimationCompositionEnd(fixture.timeline, StartAt(End, 1.375f, 0.5f));
    REQUIRE(end);
    CHECK(end->endedAt == 0.25 && end->lastSectionAt == 0.0);
    end = FindAnimationCompositionEnd(fixture.timeline, StartAt(End, Length, -1.0f));
    REQUIRE(end);
    CHECK(end->endedAt == 1.5 && end->lastSectionAt == 1.0);
    CHECK(!FindAnimationCompositionEnd(fixture.timeline, StartAt(End, 1.375f, 0.0f)));

    // 반올림이 있어도 구한 시간에 위치를 구하면 끝에 닿아 있다.
    REQUIRE(fixture.Build({{"A", 0.0f, "C"}, {"B", 0.3f, ""}, {"C", 0.71f, "B"}}, 1.13f));
    constexpr float Rates[] = {0.1f, 0.7f, 1.0f, 3.3f};
    for (const float rate : Rates) {
        const AnimationCompositionStart from = StartAt(0, 0.1f, rate);
        const auto found = FindAnimationCompositionEnd(fixture.timeline, from);
        REQUIRE(found);
        CHECK(fixture.IsEndedAt(from, found->endedAt, 1, 0.71f, found->endedAt));
        const auto entered =
            LocateAnimationComposition(fixture.timeline, from, found->lastSectionAt);
        CHECK(entered.section == 1 && entered.position == 0.3f && !entered.reachedEnd);
    }
}

TEST(CompositionTimeline_BlendOutTime) {
    AnimationCompositionEnd end;
    end.endedAt = 3.0;
    end.lastSectionAt = 2.0;
    const auto matches = [&](float blendTime, float triggerTime, double startTime,
                             double duration) noexcept {
        const auto found = FindAnimationCompositionBlendOut(end, blendTime, triggerTime);
        return found.startTime == startTime && found.duration == duration;
    };
    // 음수면 끝과 함께 끝난다. 마지막 섹션보다 길면 그 섹션에 들어갈 때 시작한다.
    CHECK(matches(0.25f, -1.0f, 2.75, 0.25));
    CHECK(matches(1.0f, -1.0f, 2.0, 1.0));
    CHECK(matches(1.5f, -1.0f, 2.0, 1.0));
    CHECK(matches(0.0f, -1.0f, 3.0, 0.0));
    // 0 이상이면 끝에서 그만큼 앞에서 시작하고 블렌드 시간을 다 쓴다.
    CHECK(matches(0.25f, 0.0f, 3.0, 0.25));
    CHECK(matches(0.25f, 0.5f, 2.5, 0.25));
    CHECK(matches(1.5f, 2.0f, 2.0, 1.5));
}

TEST(CompositionTimeline_AllocationFailures) {
    TimelineFixture fixture;
    REQUIRE(fixture.BuildCombo());
    NFailAllocator failing(fixture.allocator);
    AnimationCompositionSection section;
    section.name = fixture.N("Only");
    AnimationCompositionTimeline built(failing);
    failing.FailOnAttempt(1);
    auto failed = BuildAnimationCompositionTimeline(
        Span<const AnimationCompositionSection>(&section, 1), 1.0f, {}, built);
    failing.DisableFailure();
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory && built.SectionCount() == 0);
    CHECK(BuildAnimationCompositionTimeline(Span<const AnimationCompositionSection>(&section, 1),
                                            1.0f, {}, built));

    Array<AnimationCompositionRange> ranges(failing);
    failing.FailOnAttempt(1);
    auto collected = CollectAnimationCompositionRanges(fixture.timeline, StartAt(Intro, 0.0f, 1.0f),
                                                       0.0, 1.0, ManyRanges, ranges);
    failing.DisableFailure();
    CHECK(!collected && collected.Error() == ErrorCode::OutOfMemory);
}

} // namespace rocks::test
