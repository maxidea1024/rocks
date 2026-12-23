#include <Animation/ClipSource.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// ACM5 시험이다(Docs/Design/AnimationComposition 6.3–6.8, 8.2, 11.2절): 재생기의 진행, 그룹 규칙,
// 정지, 이동, 즉시 이벤트, 통지. 시간은 모두 이진 소수라 대부분 정확히 비교한다.
namespace rocks::test {
namespace composition_player_tests_file {

using Phase = AnimationCompositionEventPhase;
using Kind = AnimationCompositionNoticeKind;
using BlendPhase = AnimationCompositionBlendPhase;
using MutableData = SharedPtr<AnimationCompositionData>;

constexpr float Tolerance = 1.0e-4f;
constexpr float BlendTime = 0.25f;
constexpr uint64 Seed = 7;

struct SeenEvent {
    uint64 handle = 0;
    Phase phase = Phase::Triggered;
    float time = 0.0f;
    bool immediate = false;
};

struct SeenNotice {
    uint64 handle = 0;
    Kind kind = Kind::Ended;
    Name section{};
    bool interrupted = false;
};

// 클립 없는 컴포지션을 재생한다. 섹션은 A [0, 1) → B [1, 2], 블렌드는 앞뒤 모두 0.25초 Linear다.
struct PlayerFixture {
    PlayerFixture() noexcept
        : names(allocator), player(allocator), random(Seed), events(allocator), notices(allocator) {
        auto made = SharedPtr<AnimationCompositionBinding>::TryMake(allocator, allocator);
        if (made) {
            binding = made.Value();
        }

        ready = binding && names.Initialize(NamePoolConfig{}).IsOk();
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddSection(AnimationCompositionData& data, StringView name, float start,
                    StringView next) noexcept {
        AnimationCompositionSection section;
        section.name = N(name);
        section.startTime = start;
        section.nextSection = next.IsEmpty() ? Name{} : N(next);
        return data.sections.TryPushBack(section).IsOk();
    }

    static bool AddEvent(AnimationCompositionData& data, float time, float duration,
                         bool immediate) noexcept {
        ClipEvent event;
        event.time = time;
        event.duration = duration;
        event.immediate = immediate;
        return data.events.TryPushBack(event).IsOk();
    }

    // 섹션이 없는 자료다. 실패하면 비어 있다.
    MutableData MakeEmpty(StringView group, float length) noexcept {
        auto made = MutableData::TryMake(allocator, allocator);
        if (!made) {
            return {};
        }

        AnimationCompositionData& data = *made.Value();
        data.slotGroup = N(group);
        data.length = length;
        data.blendIn.time = BlendTime;
        data.blendIn.easing = BlendEasing::Linear;
        data.blendOut.time = BlendTime;
        data.blendOut.easing = BlendEasing::Linear;
        return Move(made).Value();
    }

    MutableData Make(StringView group) noexcept {
        MutableData data = MakeEmpty(group, 2.0f);
        const bool filled =
            data && AddSection(*data, "A", 0.0f, "B") && AddSection(*data, "B", 1.0f, "");
        return filled ? data : MutableData{};
    }

    AnimationCompositionHandle Play(const MutableData& data,
                                    const AnimationCompositionPlaybackSettings& settings = {},
                                    AnimationCompositionPlayer* target = nullptr) noexcept {
        if (!data || !binding) {
            return {};
        }

        AnimationCompositionPlaybackSource source;
        source.data = data;
        source.binding = binding;
        auto played = (target != nullptr ? *target : player).Play(source, settings);
        return played ? played.Value() : AnimationCompositionHandle{};
    }

    void See(const AnimationCompositionEvent& event) noexcept {
        SeenEvent seen;
        seen.handle = event.handle.id;
        seen.phase = event.phase;
        seen.time = event.event->time;
        seen.immediate = event.immediate;
        ready = events.TryPushBack(seen).IsOk() && ready;
    }

    void DrainNotices() noexcept {
        AnimationCompositionNotice notice;
        while (player.NextNotice(notice)) {
            SeenNotice seen;
            seen.handle = notice.handle.id;
            seen.kind = notice.kind;
            seen.section = notice.section;
            seen.interrupted = notice.interrupted;
            ready = notices.TryPushBack(seen).IsOk() && ready;
        }
    }

    // 한 프레임을 돌린다. 즉시 이벤트마다 handler를 부른다.
    template <typename Handler>
    bool Frame(double delta, Handler&& handler,
               AnimationCompositionRootMotionScope scope =
                   AnimationCompositionRootMotionScope::ActiveOnly) noexcept {
        if (!player.BeginFrame(delta, scope)) {
            return false;
        }

        AnimationCompositionEvent event;
        while (player.NextImmediateEvent(event)) {
            See(event);
            handler(event);
        }

        const auto ended = player.EndFrame(ClipEventFilterContext{}, random);
        while (player.NextEvent(event)) {
            See(event);
        }

        DrainNotices();
        return ended.IsOk() && ready;
    }

    bool Frame(double delta) noexcept {
        return Frame(delta, [](const AnimationCompositionEvent&) noexcept {});
    }

    void Forget() noexcept {
        events.Clear();
        notices.Clear();
    }

    bool NoticesAre(std::initializer_list<SeenNotice> expected) const noexcept {
        if (notices.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const SeenNotice& entry : expected) {
            const SeenNotice& seen = notices[index];
            if (seen.handle != entry.handle || seen.kind != entry.kind ||
                seen.section != entry.section || seen.interrupted != entry.interrupted) {
                return false;
            }

            ++index;
        }

        return true;
    }

    bool EventsAre(std::initializer_list<SeenEvent> expected) const noexcept {
        if (events.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const SeenEvent& entry : expected) {
            const SeenEvent& seen = events[index];
            if (seen.handle != entry.handle || seen.phase != entry.phase ||
                seen.time != entry.time || seen.immediate != entry.immediate) {
                return false;
            }

            ++index;
        }

        return true;
    }

    bool IsAt(AnimationCompositionHandle handle, StringView section, float position) noexcept {
        const auto status = player.Find(handle);
        return status && status->section == N(section) &&
               Near(status->position, position, Tolerance);
    }

    bool HasWeight(AnimationCompositionHandle handle, float weight) const noexcept {
        const auto status = player.Find(handle);
        return status && Near(status->weight, weight, Tolerance);
    }

    bool IsIn(AnimationCompositionHandle handle, BlendPhase phase) const noexcept {
        const auto status = player.Find(handle);
        return status && status->phase == phase;
    }

    SystemAllocator allocator;
    NamePool names;
    // 클립이 없는 자료의 연결이라 비어 있다.
    SharedPtr<AnimationCompositionBinding> binding;
    AnimationCompositionPlayer player;
    RandomStream random;
    Array<SeenEvent> events;
    Array<SeenNotice> notices;
    bool ready = false;
};

Optional<AnimationCompositionBlend> LinearBlend(float time) noexcept {
    AnimationCompositionBlend blend;
    blend.time = time;
    blend.easing = BlendEasing::Linear;
    return blend;
}

// 처음부터 끝까지: 위치, 가중, 통지가 정해진 시각에 나온다.
TEST(CompositionPlayer_WholePlay) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(!handle.IsNull());
    CHECK(fixture.player.Active(fixture.N("Body")) == handle);
    CHECK(fixture.IsAt(handle, "A", 0.0f) && fixture.HasWeight(handle, 0.0f));

    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.HasWeight(handle, 0.5f) && fixture.notices.IsEmpty());
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.HasWeight(handle, 1.0f));
    CHECK(fixture.NoticesAre({{handle.id, Kind::BlendedIn}}));
    fixture.Forget();

    REQUIRE(fixture.Frame(1.0));
    CHECK(fixture.IsAt(handle, "B", 1.25f));
    CHECK(fixture.NoticesAre({{handle.id, Kind::SectionChanged, fixture.N("B")}}));
    fixture.Forget();

    REQUIRE(fixture.Frame(0.625));
    CHECK(fixture.IsIn(handle, BlendPhase::AutoOut) && fixture.HasWeight(handle, 0.5f));
    CHECK(fixture.player.Active(fixture.N("Body")).IsNull() && !fixture.player.IsIdle());
    CHECK(fixture.NoticesAre({{handle.id, Kind::BlendingOut}}));
    fixture.Forget();

    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.NoticesAre({{handle.id, Kind::Ended}}));
    CHECK(!fixture.player.Find(handle) && fixture.player.IsIdle());
    CHECK(fixture.player.Stop(handle).Error() == ErrorCode::StaleHandle);
}

// 시간을 어떻게 나눠도 같은 이벤트와 같은 통지가 나온다. 한 프레임에 끝까지 가도 같다.
TEST(CompositionPlayer_SplitsAgree) {
    // 끝(2초)을 넘겨 나눗셈의 반올림과 무관하게 끝나게 한다.
    constexpr double Total = 2.5;
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(
        data && fixture.AddEvent(*data, 0.0f, 0.0f, false) &&
        fixture.AddEvent(*data, 0.3f, 0.0f, false) && fixture.AddEvent(*data, 0.7f, 0.0f, true) &&
        fixture.AddEvent(*data, 1.0f, 0.0f, false) && fixture.AddEvent(*data, 1.4f, 0.0f, false) &&
        fixture.AddEvent(*data, 2.0f, 0.0f, false));
    for (const uint32 pieces : {1u, 7u, 1000u}) {
        fixture.Forget();
        const uint64 id = fixture.Play(data).id;
        for (uint32 piece = 0; piece < pieces; ++piece) {
            REQUIRE(fixture.Frame(Total / static_cast<double>(pieces)));
        }

        uint32 immediateCount = 0;
        Array<float> times(fixture.allocator);
        for (const SeenEvent& event : fixture.events) {
            immediateCount += event.immediate ? 1 : 0;
            REQUIRE(event.immediate || times.TryPushBack(event.time));
        }

        CHECK(immediateCount == 1);
        REQUIRE(times.Size() == 5);
        CHECK(times[0] == 0.0f && times[1] == 0.3f && times[2] == 1.0f && times[3] == 1.4f &&
              times[4] == 2.0f);
        uint32 counts[4] = {};
        for (const SeenNotice& notice : fixture.notices) {
            CHECK(notice.handle == id && !notice.interrupted);
            ++counts[static_cast<usize>(notice.kind)];
        }

        CHECK(counts[0] == 1 && counts[1] == 1 && counts[2] == 1 && counts[3] == 1);
        CHECK(fixture.player.IsIdle());
    }
}

// 같은 그룹은 새 재생의 블렌드로 끊고, 다른 그룹은 끊지 않는다.
TEST(CompositionPlayer_GroupRules) {
    PlayerFixture fixture;
    const MutableData body = fixture.Make("Body");
    const MutableData face = fixture.Make("Face");
    const AnimationCompositionHandle first = fixture.Play(body);
    const AnimationCompositionHandle other = fixture.Play(face);
    REQUIRE(!first.IsNull() && !other.IsNull() && fixture.Frame(0.5));
    fixture.Forget();

    AnimationCompositionPlaybackSettings slow;
    slow.blendIn = LinearBlend(0.5f);
    const AnimationCompositionHandle second = fixture.Play(body, slow);
    REQUIRE(!second.IsNull());
    fixture.DrainNotices();
    CHECK(fixture.NoticesAre({{first.id, Kind::BlendingOut, {}, true}}));
    CHECK(fixture.IsIn(first, BlendPhase::Stopped) && fixture.IsIn(other, BlendPhase::In));
    CHECK(fixture.player.Active(fixture.N("Body")) == second);
    REQUIRE(fixture.Frame(0.25));
    CHECK(fixture.HasWeight(first, 0.5f) && fixture.HasWeight(second, 0.5f));

    AnimationCompositionPlaybackSettings together;
    together.stopOthersInGroup = false;
    const AnimationCompositionHandle third = fixture.Play(body, together);
    REQUIRE(!third.IsNull());
    CHECK(fixture.IsIn(second, BlendPhase::In));
    CHECK(fixture.player.Active(fixture.N("Body")) == third);
}

// root motion이 있는 재생은 그룹이 달라도 하나만 활성이다. 스스로 블렌드 아웃 중인 것도 끊는다.
TEST(CompositionPlayer_SingleRootMotion) {
    PlayerFixture fixture;
    const MutableData body = fixture.Make("Body");
    const MutableData face = fixture.Make("Face");
    REQUIRE(body && face);
    for (const MutableData& data : {body, face}) {
        REQUIRE(data->tracks.TryPushBack(AnimationCompositionTrack(fixture.allocator)));
        data->hasRootMotion = true;
    }

    AnimationCompositionPlaybackSettings together;
    together.stopOthersInGroup = false;
    const AnimationCompositionHandle first = fixture.Play(body);
    REQUIRE(fixture.Frame(1.875));
    CHECK(fixture.IsIn(first, BlendPhase::AutoOut));
    const AnimationCompositionHandle second = fixture.Play(face, together);
    CHECK(fixture.IsIn(first, BlendPhase::Stopped) && fixture.IsIn(second, BlendPhase::In));
    CHECK(fixture.player.JumpToSection(first, fixture.N("A")).Error() == ErrorCode::Unsupported);
    const AnimationCompositionHandle third = fixture.Play(body, together);
    CHECK(fixture.IsIn(second, BlendPhase::Stopped) && fixture.IsIn(third, BlendPhase::In));
}

// 처리기가 섹션을 옮기면 남은 시간이 새 섹션에서 흐르고, 건너뛴 이벤트는 나지 않는다.
TEST(CompositionPlayer_ImmediateJump) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 0.25f, 0.0f, false) &&
            fixture.AddEvent(*data, 0.5f, 0.0f, true) &&
            fixture.AddEvent(*data, 0.5f, 0.0f, true) &&
            fixture.AddEvent(*data, 0.75f, 0.0f, false));
    const AnimationCompositionHandle handle = fixture.Play(data);
    float seenPosition = 0.0f;
    REQUIRE(fixture.Frame(0.875, [&](const AnimationCompositionEvent& event) noexcept {
        const auto status = fixture.player.Find(event.handle);
        seenPosition = status ? status->position : -1.0f;
        CHECK(fixture.player.JumpToSection(event.handle, fixture.N("B")));
    }));
    CHECK(seenPosition == 0.5f);
    CHECK(fixture.IsAt(handle, "B", 1.375f));
    // 같은 자리의 둘째 즉시 이벤트는 위치를 옮긴 뒤라 부르지 않는다.
    CHECK(fixture.EventsAre(
        {{handle.id, Phase::Triggered, 0.5f, true}, {handle.id, Phase::Triggered, 0.25f, false}}));
    CHECK(fixture.NoticesAre(
        {{handle.id, Kind::BlendedIn}, {handle.id, Kind::SectionChanged, fixture.N("B")}}));
}

// 섹션 끝의 즉시 이벤트에서 바꾼 연결이 바로 그 끝에 적용된다. 처리기에게는 끝나는 섹션이 보인다.
TEST(CompositionPlayer_ImmediateLinkAtSectionEnd) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 1.0f, 0.0f, true));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(1.25, [&](const AnimationCompositionEvent& event) noexcept {
        CHECK(fixture.IsAt(event.handle, "A", 1.0f));
        CHECK(fixture.player.SetNextSection(event.handle, fixture.N("A"), fixture.N("A")));
    }));
    CHECK(fixture.events.Size() == 1 && fixture.IsAt(handle, "A", 0.25f));
    CHECK(fixture.NoticesAre(
        {{handle.id, Kind::BlendedIn}, {handle.id, Kind::SectionChanged, fixture.N("A")}}));

    Array<AnimationCompositionLink> links(fixture.allocator);
    REQUIRE(fixture.player.CopyLinkOverrides(handle, links));
    REQUIRE(links.Size() == 1);
    CHECK(links[0].section == fixture.N("A") && links[0].nextSection == fixture.N("A"));
}

// 즉시 구간 이벤트: 시작, 프레임마다 진행, 끝. 위치를 옮기거나 끊으면 끝을 낸다.
TEST(CompositionPlayer_ImmediateStates) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 0.25f, 0.5f, true));
    AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5));
    CHECK(fixture.EventsAre(
        {{handle.id, Phase::Began, 0.25f, true}, {handle.id, Phase::Ticked, 0.25f, true}}));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.5));
    CHECK(fixture.EventsAre({{handle.id, Phase::Ended, 0.25f, true}}));

    // 한 프레임에 지나가면 시작과 끝이 바로 이어진다.
    handle = fixture.Play(data);
    fixture.Forget();
    REQUIRE(fixture.Frame(0.875));
    CHECK(fixture.EventsAre(
        {{handle.id, Phase::Began, 0.25f, true}, {handle.id, Phase::Ended, 0.25f, true}}));

    // 진행 중에 옮기면 다음 프레임의 처음에 끝난다.
    handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5));
    REQUIRE(fixture.player.JumpToSection(handle, fixture.N("B")));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.EventsAre({{handle.id, Phase::Ended, 0.25f, true}}));

    // 프레임 밖에서 끊으면 바로 꺼내 갈 수 있다.
    handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5));
    REQUIRE(fixture.player.Stop(handle));
    AnimationCompositionEvent event;
    REQUIRE(fixture.player.NextImmediateEvent(event));
    CHECK(event.handle == handle && event.phase == Phase::Ended && event.immediate);
    CHECK(!fixture.player.NextImmediateEvent(event));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.events.IsEmpty());
}

// 진행 중인 즉시 구간 이벤트를 벗어나 처음으로 가면 끝을 먼저, 새 자리의 이벤트를 이어서 부른다.
TEST(CompositionPlayer_ImmediateStateRestart) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 0.0f, 0.0f, true) &&
            fixture.AddEvent(*data, 0.25f, 0.5f, true));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5) && fixture.player.JumpToSection(handle, fixture.N("A")));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.EventsAre(
        {{handle.id, Phase::Ended, 0.25f, true}, {handle.id, Phase::Triggered, 0.0f, true}}));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.EventsAre(
        {{handle.id, Phase::Began, 0.25f, true}, {handle.id, Phase::Ticked, 0.25f, true}}));
}

// 처리기가 자기 재생을 끊으면 같은 시각의 나머지 즉시 이벤트를 부르지 않는다. 처리기가 시작한
// 재생은 그 시각부터 흐른다.
TEST(CompositionPlayer_ImmediateReplacesSelf) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    const MutableData next = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 0.5f, 0.0f, true) &&
            fixture.AddEvent(*data, 0.5f, 0.0f, true));
    const AnimationCompositionHandle first = fixture.Play(data);
    AnimationCompositionHandle second;
    REQUIRE(fixture.Frame(
        0.625, [&](const AnimationCompositionEvent&) noexcept { second = fixture.Play(next); }));
    CHECK(fixture.EventsAre({{first.id, Phase::Triggered, 0.5f, true}}));
    CHECK(
        fixture.NoticesAre({{first.id, Kind::BlendingOut, {}, true}, {first.id, Kind::BlendedIn}}));
    CHECK(fixture.IsAt(second, "A", 0.125f) && fixture.HasWeight(second, 0.5f));
    CHECK(fixture.IsAt(first, "A", 0.625f) && fixture.HasWeight(first, 0.5f));
}

// 처리기가 다른 재생을 끊으면 정확히 그 시각에 끊긴다. 끊기 전의 이벤트는 나고 뒤의 것은 나지
// 않는다.
TEST(CompositionPlayer_ImmediateStopsOther) {
    PlayerFixture fixture;
    const MutableData body = fixture.Make("Body");
    const MutableData face = fixture.Make("Face");
    REQUIRE(body && face && fixture.AddEvent(*body, 0.5f, 0.0f, true) &&
            fixture.AddEvent(*face, 0.375f, 0.0f, false) &&
            fixture.AddEvent(*face, 0.625f, 0.0f, false));
    // 끊기는 쪽을 먼저 시작해도 나중에 시작해도 같다.
    for (const bool otherFirst : {true, false}) {
        AnimationCompositionHandle other =
            otherFirst ? fixture.Play(face) : AnimationCompositionHandle{};
        const AnimationCompositionHandle handle = fixture.Play(body);
        if (!otherFirst) {
            other = fixture.Play(face);
        }

        fixture.Forget();
        REQUIRE(fixture.Frame(0.75, [&](const AnimationCompositionEvent&) noexcept {
            CHECK(fixture.player.Stop(other, LinearBlend(0.5f)));
        }));
        const auto status = fixture.player.Find(other);
        REQUIRE(status);
        CHECK(status->phase == BlendPhase::Stopped && status->blendElapsed == 0.25);
        CHECK(Near(status->weight, 0.5f, Tolerance) && Near(status->position, 0.75f, Tolerance));
        CHECK(fixture.EventsAre({{handle.id, Phase::Triggered, 0.5f, true},
                                 {other.id, Phase::Triggered, 0.375f, false}}));
        fixture.player.EndAll();
        fixture.DrainNotices();
    }
}

// 일시정지하면 위치와 진행 중인 구간 이벤트는 그대로이고 가중만 변한다.
TEST(CompositionPlayer_Pause) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 0.0625f, 0.5f, false));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.125) && fixture.player.SetPaused(handle, true));
    CHECK(fixture.EventsAre(
        {{handle.id, Phase::Began, 0.0625f, false}, {handle.id, Phase::Ticked, 0.0625f, false}}));
    fixture.Forget();
    REQUIRE(fixture.Frame(5.0));
    CHECK(fixture.IsAt(handle, "A", 0.125f) && fixture.HasWeight(handle, 1.0f));
    CHECK(fixture.EventsAre({{handle.id, Phase::Ticked, 0.0625f, false}}));
    REQUIRE(fixture.player.SetPaused(handle, false) && fixture.player.SetPlayRate(handle, 2.0f));
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.IsAt(handle, "A", 0.375f));

    // 배율의 부호를 바꿔도 위치가 이어진다. 시작에 닿으면 끝난다.
    REQUIRE(fixture.player.SetPlayRate(handle, -1.0f) && fixture.Frame(0.125));
    CHECK(fixture.IsAt(handle, "A", 0.25f));
    REQUIRE(fixture.Frame(0.25));
    CHECK(!fixture.player.Find(handle));

    const AnimationCompositionHandle next = fixture.Play(data);
    CHECK(fixture.player.SetPlayRate(next, NumericLimits<float>::Max()));
    data->rateScale = 2.0f;
    CHECK(fixture.player.SetPlayRate(next, NumericLimits<float>::Max()).Error() ==
          ErrorCode::InvalidArgument);
}

// 이미 내려가는 재생은 더 빨리 끝나는 블렌드로만 바꾼다. 끊긴 재생은 되돌릴 수 없다.
TEST(CompositionPlayer_Stop) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5) && fixture.player.Stop(handle, LinearBlend(1.0f)) &&
            fixture.Frame(0.5));
    CHECK(fixture.HasWeight(handle, 0.5f));
    REQUIRE(fixture.player.Stop(handle, LinearBlend(0.75f)) && fixture.Frame(0.0));
    CHECK(fixture.HasWeight(handle, 0.5f) && fixture.player.Find(handle)->blendTime == 1.0f);
    REQUIRE(fixture.player.Stop(handle, LinearBlend(0.25f)) && fixture.Frame(0.125));
    CHECK(fixture.HasWeight(handle, 0.25f));

    CHECK(fixture.player.JumpToSection(handle, fixture.N("A")).Error() == ErrorCode::Unsupported);
    CHECK(fixture.player.SetPosition(handle, 0.0f, false).Error() == ErrorCode::Unsupported);
    CHECK(fixture.player.SetNextSection(handle, fixture.N("A"), {}).Error() ==
          ErrorCode::Unsupported);
    CHECK(fixture.player.Stop(handle, LinearBlend(-1.0f)).Error() == ErrorCode::InvalidArgument);

    // 블렌드 시간이 0이면 가중은 바로 0이고 Ended는 다음 진행에서 나온다.
    REQUIRE(fixture.player.Stop(handle, LinearBlend(0.0f)));
    CHECK(fixture.HasWeight(handle, 0.0f));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.0));
    CHECK(fixture.NoticesAre({{handle.id, Kind::Ended, {}, true}}));
}

// 스스로 블렌드 아웃 중에 섹션을 옮기면 그 순간의 가중에서 다시 올라간다.
TEST(CompositionPlayer_JumpWhileBlendingOut) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(1.875) && fixture.HasWeight(handle, 0.5f));
    fixture.Forget();
    REQUIRE(fixture.player.JumpToSection(handle, fixture.N("A")));
    CHECK(fixture.IsIn(handle, BlendPhase::In) && fixture.HasWeight(handle, 0.5f));
    CHECK(fixture.player.Active(fixture.N("Body")) == handle);
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.HasWeight(handle, 0.75f) && fixture.IsAt(handle, "A", 0.125f));
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.NoticesAre(
        {{handle.id, Kind::SectionChanged, fixture.N("A")}, {handle.id, Kind::BlendedIn}}));
}

// 끝에서 가중을 유지하는 재생은 정지해야 끝난다.
TEST(CompositionPlayer_HoldAtEnd) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data);
    data->autoBlendOut = false;
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(9.0));
    const auto status = fixture.player.Find(handle);
    REQUIRE(status);
    CHECK(status->reachedEnd && status->position == 2.0f && status->weight == 1.0f);
    REQUIRE(fixture.player.Stop(handle) && fixture.Frame(0.25));
    CHECK(!fixture.player.Find(handle));
}

// 처리기가 끝없이 옮기면 한도에서 멈추고 그 프레임의 남은 시간을 버린다. 다음 프레임은 다시 흐른다.
TEST(CompositionPlayer_MoveLimit) {
    // 한도(8번)를 넘은 아홉째 이동에서 멈춘다.
    constexpr usize ExpectedCalls = 9;
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 0.0f, 0.0f, true));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5, [&](const AnimationCompositionEvent& event) noexcept {
        CHECK(fixture.player.JumpToSection(event.handle, fixture.N("A")));
    }));
    CHECK(fixture.events.Size() == ExpectedCalls);
    CHECK(fixture.IsAt(handle, "A", 0.0f) && fixture.HasWeight(handle, 1.0f));
    REQUIRE(fixture.Frame(0.5));
    CHECK(fixture.IsAt(handle, "A", 0.5f));
}

// 아주 짧은 반복을 많이 지나도 위치는 정확하다.
TEST(CompositionPlayer_RangeLimit) {
    constexpr float LoopLength = 1.0f / 1024.0f;
    PlayerFixture fixture;
    const MutableData data = fixture.MakeEmpty("Body", LoopLength);
    REQUIRE(data && fixture.AddSection(*data, "A", 0.0f, "A"));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(4.0 + static_cast<double>(LoopLength) / 2.0));
    const auto status = fixture.player.Find(handle);
    REQUIRE(status);
    CHECK(status->position == LoopLength / 2.0f);
}

// 프레임이 섹션 끝에서 정확히 끝난 뒤 배율을 바꿔도 섹션 통지는 한 번 나온다.
TEST(CompositionPlayer_ChangeAtSectionEnd) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(1.0));
    CHECK(fixture.IsAt(handle, "B", 1.0f));
    fixture.Forget();
    REQUIRE(fixture.player.SetPlayRate(handle, 0.5f) && fixture.Frame(0.25));
    CHECK(fixture.IsAt(handle, "B", 1.125f));
    CHECK(fixture.NoticesAre({{handle.id, Kind::SectionChanged, fixture.N("B")}}));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.25));
    CHECK(fixture.notices.IsEmpty());
}

// 위치 지정은 섹션 통지를 내지 않는다. fireEvents면 두 위치 사이의 일반 이벤트가 다음 프레임에
// 난다.
TEST(CompositionPlayer_SetPosition) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 0.5f, 0.0f, false) &&
            fixture.AddEvent(*data, 0.75f, 0.0f, true) &&
            fixture.AddEvent(*data, 0.625f, 0.25f, false) &&
            fixture.AddEvent(*data, 1.25f, 0.0f, false));
    const AnimationCompositionHandle handle = fixture.Play(data);
    REQUIRE(fixture.Frame(0.25) && fixture.player.SetPosition(handle, 1.5f, true));
    CHECK(fixture.IsAt(handle, "B", 1.5f));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.0));
    CHECK(fixture.EventsAre(
        {{handle.id, Phase::Triggered, 0.5f, false}, {handle.id, Phase::Triggered, 1.25f, false}}));
    CHECK(fixture.notices.IsEmpty());
    REQUIRE(fixture.player.SetPosition(handle, 0.0f, false));
    fixture.Forget();
    REQUIRE(fixture.Frame(0.0));
    CHECK(fixture.events.IsEmpty());
    CHECK(fixture.player.SetPosition(handle, 2.5f, false).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.player.JumpToSection(handle, fixture.N("C")).Error() == ErrorCode::NotFound);
}

// 상태를 옮겨 이어받은 재생은 처음부터 재생한 것과 위치와 가중이 같다.
TEST(CompositionPlayer_Resume) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    const AnimationCompositionHandle original = fixture.Play(data);
    AnimationCompositionPlayer copy(fixture.allocator);
    // 블렌드 인, 활성, 자동 블렌드 아웃, 끊김을 차례로 본다.
    constexpr double StoppedDelta = 0.0625;
    for (const double delta : {0.125, 0.875, 0.8125, StoppedDelta}) {
        REQUIRE(delta != StoppedDelta || fixture.player.Stop(original, LinearBlend(0.125f)));
        REQUIRE(fixture.Frame(delta));
        const auto status = fixture.player.Find(original);
        REQUIRE(status);
        AnimationCompositionPlaybackResume resume;
        resume.phase = status->phase;
        resume.blend.time = status->blendTime;
        resume.blend.easing = status->blendEasing;
        resume.blendFrom = status->blendFrom;
        resume.blendElapsed = status->blendElapsed;
        AnimationCompositionPlaybackSettings settings;
        settings.startSection = status->section;
        settings.startPosition = status->position;
        settings.resume = resume;
        copy.EndAll();
        const AnimationCompositionHandle resumed = fixture.Play(data, settings, &copy);
        const auto copied = copy.Find(resumed);
        REQUIRE(copied);
        CHECK(copied->section == status->section && copied->position == status->position);
        CHECK(copied->phase == status->phase && copied->weight == status->weight);
    }

    AnimationCompositionPlaybackSettings invalid;
    invalid.resume = AnimationCompositionPlaybackResume{};
    invalid.resume->blend.easing = BlendEasing::Custom;
    CHECK(fixture.Play(data, invalid).IsNull());
    invalid.resume->blend.easing = BlendEasing::Linear;
    invalid.resume->blendFrom = 1.5f;
    CHECK(fixture.Play(data, invalid).IsNull());
}

// 모두 끝내면 진행 중이던 구간 이벤트의 끝과 Ended가 재생마다 한 번씩 나온다.
TEST(CompositionPlayer_EndAll) {
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    const MutableData face = fixture.Make("Face");
    REQUIRE(data && fixture.AddEvent(*data, 0.25f, 0.5f, false) &&
            fixture.AddEvent(*data, 0.25f, 0.5f, true));
    const AnimationCompositionHandle handle = fixture.Play(data);
    const AnimationCompositionHandle other = fixture.Play(face);
    REQUIRE(fixture.Frame(0.5));
    fixture.Forget();
    fixture.player.EndAll();
    AnimationCompositionEvent event;
    REQUIRE(fixture.player.NextImmediateEvent(event));
    CHECK(event.phase == Phase::Ended && event.immediate);
    CHECK(!fixture.player.NextImmediateEvent(event));
    REQUIRE(fixture.player.NextEvent(event));
    CHECK(event.phase == Phase::Ended && !event.immediate && event.handle == handle);
    CHECK(!fixture.player.NextEvent(event));
    fixture.DrainNotices();
    CHECK(fixture.NoticesAre(
        {{handle.id, Kind::Ended, {}, true}, {other.id, Kind::Ended, {}, true}}));
    fixture.player.EndAll();
    AnimationCompositionNotice notice;
    CHECK(!fixture.player.NextNotice(notice));

    // 처리기 안에서 끝내도 프레임이 바로 끝난다.
    const AnimationCompositionHandle again = fixture.Play(data);
    fixture.Forget();
    REQUIRE(fixture.Frame(0.5, [&](const AnimationCompositionEvent& seen) noexcept {
        if (seen.phase == Phase::Began) {
            fixture.player.EndAll();
        }
    }));
    CHECK(fixture.EventsAre(
        {{again.id, Phase::Began, 0.25f, true}, {again.id, Phase::Ended, 0.25f, true}}));
    CHECK(fixture.NoticesAre({{again.id, Kind::BlendedIn}, {again.id, Kind::Ended, {}, true}}));
}

// 본 하나가 2초 동안 X로 20cm를 일정하게 움직이는 클립을 재생한다.
struct MovingFixture : PlayerFixture {
    static constexpr float ClipLength = 2.0f;
    static constexpr float Speed = 10.0f;

    MovingFixture() noexcept {
        ready = ready && Build();
    }

    bool Build() noexcept {
        SkeletalMesh mesh(allocator);
        Skeleton skeleton(allocator);
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = N("root");
            bone.parentIndex = NoParentBone;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(
                    Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()))) {
                return false;
            }
        }

        PoseSkeleton bones(allocator);
        PoseSkeletonReport report(allocator);
        moving = Make("Body");
        if (!moving || !skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation) ||
            !BuildPoseSkeleton(mesh, skeleton, bones, report)) {
            return false;
        }

        AnimationCompositionClip clip(allocator);
        ClipPlaybackTrack keys(allocator);
        AnimationClipData& value = clip.data;
        value.playLength = ClipLength;
        value.playback.sampleRate = FrameRate::TryCreate(1, 2).Value();
        value.playback.sampleCount = 2;
        value.rootMotion.enable = true;
        if (!keys.translation.TryPushBack(Vec3::Zero()) ||
            !keys.translation.TryPushBack(Vec3(Speed * ClipLength, 0.0f, 0.0f)) ||
            !keys.rotation.TryPushBack(Quat::Identity()) || !keys.scale.TryPushBack(Vec3::One()) ||
            !value.playback.trackToBone.TryPushBack(0) ||
            !value.playback.tracks.TryPushBack(Move(keys)) ||
            !value.skeletonReference.TryAppend(skeleton.bones.referencePose.View()) ||
            !moving->clips.TryPushBack(Move(clip))) {
            return false;
        }

        AnimationCompositionPlacedSegment segment;
        segment.loopCount = 1;
        segment.clipEndTime = ClipLength;
        segment.rate = 1.0;
        segment.length = static_cast<double>(ClipLength);
        AnimationCompositionTrack track(allocator);
        track.length = segment.length;
        moving->hasRootMotion = true;
        Array<AnimationCompositionBindingWarning> warnings(allocator);
        return track.segments.TryPushBack(segment) && moving->tracks.TryPushBack(Move(track)) &&
               BuildAnimationCompositionBinding(bones, *moving, *binding, warnings).IsOk();
    }

    // 처음부터 끝까지 pieces번으로 나눠 재생하며 움직인 거리다. stopAt이 0 이상이면 그 프레임
    // 앞에서 끊는다.
    float Distance(uint32 pieces, AnimationCompositionRootMotionScope scope,
                   int32 stopAt = -1) noexcept {
        const AnimationCompositionHandle handle = Play(moving);
        float distance = 0.0f;
        for (uint32 piece = 0; piece < pieces; ++piece) {
            if (stopAt == static_cast<int32>(piece)) {
                ready = player.Stop(handle).IsOk() && ready;
            }

            ready = Frame(
                        static_cast<double>(ClipLength) / static_cast<double>(pieces),
                        [](const AnimationCompositionEvent&) noexcept {}, scope) &&
                    ready;
            distance += player.RootMotion(handle).translation.x;
        }

        player.EndAll();
        return distance;
    }

    MutableData moving;
};

// root motion은 범위 설정대로 활성인 동안만, 또는 블렌드 아웃까지 나온다. 시간을 나눠도 같다.
TEST(CompositionPlayer_RootMotion) {
    // 자동 블렌드 아웃은 1.75초에 시작한다.
    constexpr float ActiveDistance = 17.5f;
    constexpr float WholeDistance = 20.0f;
    constexpr float DistanceTolerance = 1.0e-3f;
    MovingFixture fixture;
    REQUIRE(fixture.ready);
    for (const uint32 pieces : {1u, 3u, 16u, 100u}) {
        CHECK(Near(fixture.Distance(pieces, AnimationCompositionRootMotionScope::ActiveOnly),
                   ActiveDistance, DistanceTolerance));
        CHECK(Near(fixture.Distance(pieces, AnimationCompositionRootMotionScope::All),
                   WholeDistance, DistanceTolerance));
        CHECK(fixture.Distance(pieces, AnimationCompositionRootMotionScope::None) == 0.0f);
    }

    // 0.5초에 끊으면 활성 범위는 거기서 멈추고, 전체 범위는 블렌드 아웃 0.25초를 더 움직인다.
    CHECK(Near(fixture.Distance(16, AnimationCompositionRootMotionScope::ActiveOnly, 4), 5.0f,
               DistanceTolerance));
    CHECK(Near(fixture.Distance(16, AnimationCompositionRootMotionScope::All, 4), 7.5f,
               DistanceTolerance));
    CHECK(fixture.ready);
}

// 어느 할당이 실패해도 새 재생은 시작하지 않고 앞 재생은 끊기지 않는다.
TEST(CompositionPlayer_PlayAllocationFailure) {
    constexpr uint32 MaxAttempts = 100;
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        NFailAllocator failing(fixture.allocator);
        AnimationCompositionPlayer player(failing);
        const AnimationCompositionHandle first = fixture.Play(data, {}, &player);
        REQUIRE(!first.IsNull());
        failing.FailOnAttempt(attempt);
        const AnimationCompositionHandle second = fixture.Play(data, {}, &player);
        failing.DisableFailure();
        const auto status = player.Find(first);
        REQUIRE(status);
        if (!second.IsNull()) {
            CHECK(status->phase == BlendPhase::Stopped);
            break;
        }

        ++failures;
        AnimationCompositionNotice notice;
        CHECK(status->phase == BlendPhase::In && !player.NextNotice(notice));
        CHECK(player.Active(fixture.N("Body")) == first);
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

// 프레임 도중의 할당 실패는 EndFrame이 돌려주고, 시간과 블렌드와 마지막 통지는 정확하다.
TEST(CompositionPlayer_FrameAllocationFailure) {
    constexpr uint32 MaxAttempts = 200;
    PlayerFixture fixture;
    const MutableData data = fixture.Make("Body");
    REQUIRE(data && fixture.AddEvent(*data, 0.25f, 0.0f, true) &&
            fixture.AddEvent(*data, 0.375f, 0.0f, false) &&
            fixture.AddEvent(*data, 0.375f, 0.5f, true));
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        NFailAllocator failing(fixture.allocator);
        AnimationCompositionPlayer player(failing);
        const AnimationCompositionHandle handle = fixture.Play(data, {}, &player);
        REQUIRE(!handle.IsNull());
        failing.FailOnAttempt(attempt);
        const bool begun = player.BeginFrame(0.5, AnimationCompositionRootMotionScope::None).IsOk();
        AnimationCompositionEvent event;
        while (player.NextImmediateEvent(event)) {
        }

        const bool ended = player.EndFrame(ClipEventFilterContext{}, fixture.random).IsOk();
        failing.DisableFailure();
        const auto status = player.Find(handle);
        REQUIRE(status);
        CHECK(status->position == (begun ? 0.5f : 0.0f));
        CHECK(status->weight == (begun ? 1.0f : 0.0f));
        player.EndAll();
        uint32 endedCount = 0;
        AnimationCompositionNotice notice;
        while (player.NextNotice(notice)) {
            endedCount += notice.kind == Kind::Ended ? 1 : 0;
        }

        CHECK(endedCount == 1);
        if (begun && ended) {
            break;
        }

        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

// 슬롯을 쓰는 재생을 시작한 순서로 준다.
TEST(CompositionPlayer_CollectSlot) {
    PlayerFixture fixture;
    const MutableData body = fixture.Make("Body");
    const MutableData face = fixture.Make("Face");
    REQUIRE(body && face);
    const Name slot = fixture.N("Upper");
    AnimationCompositionTrack unused(fixture.allocator);
    unused.slot = fixture.N("Lower");
    REQUIRE(body->tracks.TryPushBack(Move(unused)));
    for (const MutableData& data : {body, face}) {
        AnimationCompositionTrack track(fixture.allocator);
        track.slot = slot;
        REQUIRE(data->tracks.TryPushBack(Move(track)));
    }

    REQUIRE(!fixture.Play(body).IsNull() && !fixture.Play(face).IsNull());
    REQUIRE(fixture.Frame(0.125));
    Array<AnimationSlotPlayback> playbacks(fixture.allocator);
    REQUIRE(fixture.player.CollectSlot(slot, playbacks));
    REQUIRE(playbacks.Size() == 2);
    CHECK(playbacks[0].composition == body.Get() && playbacks[0].track == 1);
    CHECK(playbacks[1].composition == face.Get() && playbacks[1].track == 0);
    CHECK(playbacks[0].position == 0.125f && playbacks[0].weight == 0.5f &&
          !playbacks[0].atSectionEnd);
}

} // namespace composition_player_tests_file
} // namespace rocks::test
