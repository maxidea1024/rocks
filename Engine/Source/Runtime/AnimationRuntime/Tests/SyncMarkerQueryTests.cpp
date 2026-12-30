#include <Animation/AnimationClip.h>
#include <AnimationRuntime/SyncMarkerQuery.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AR5d 시험이다(Docs/Design/AnimationRuntime 8.4절): 동기 marker 질의. marker L 0.2, R 0.6, L 0.9,
// 길이 1.2로 손 계산한다.
namespace rocks::test {
namespace sync_marker_query_tests_file {

constexpr float Length = 1.2f;
constexpr float Tolerance = 1.0e-5f;
constexpr int32 FirstL = 0;
constexpr int32 MiddleR = 1;
constexpr int32 LastL = 2;

bool NearTime(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

bool SamePair(const ClipMarkerPair& pair, int32 index, float timeToMarker) noexcept {
    return pair.markerIndex == index && NearTime(pair.timeToMarker, timeToMarker);
}

struct MarkerFixture {
    MarkerFixture() noexcept : names(allocator), markers(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        left = Intern("L");
        right = Intern("R");
        ready = ready && !left.IsNone() && !right.IsNone() && Add(left, 0.2f) && Add(right, 0.6f) &&
                Add(left, 0.9f);
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool Add(Name name, float time) noexcept {
        ClipSyncMarker marker;
        marker.name = name;
        marker.time = time;
        return markers.TryPushBack(marker).IsOk();
    }

    MarkerSyncPosition Position(Name previous, Name next, float ratio) const noexcept {
        MarkerSyncPosition position;
        position.previousMarker = previous;
        position.nextMarker = next;
        position.positionBetweenMarkers = ratio;
        return position;
    }

    SystemAllocator allocator;
    NamePool names;
    Array<ClipSyncMarker> markers;
    Name left;
    Name right;
    bool ready = false;
};

// 같은 이름 모으기와 할당 실패.
TEST(SyncMarkerQuery_UniqueNames) {
    MarkerFixture fixture;
    REQUIRE(fixture.ready);
    Array<Name> unique(fixture.allocator);
    REQUIRE(unique.TryPushBack(fixture.Intern("Stale")));
    REQUIRE(CollectUniqueMarkerNames(fixture.markers.View(), unique));
    CHECK(unique.Size() == 2 && unique[0] == fixture.left && unique[1] == fixture.right);

    NFailAllocator failing(fixture.allocator);
    Array<Name> failingNames(failing);
    failing.FailOnAttempt(1);
    CHECK(!CollectUniqueMarkerNames(fixture.markers.View(), failingNames));
}

// 시간 → 앞·뒤 marker: 반복·비반복, validNames 거르기, marker와 같은 시간은 뒤.
TEST(SyncMarkerQuery_ForTime) {
    MarkerFixture fixture;
    REQUIRE(fixture.ready);
    const Name both[] = {fixture.left, fixture.right};
    const Span<const Name> valid(both, 2);
    ClipMarkerPair previous;
    ClipMarkerPair next;
    FindMarkersForTime(fixture.markers.View(), Length, 0.4f, true, valid, previous, next);
    CHECK(SamePair(previous, FirstL, -0.2f) && SamePair(next, MiddleR, 0.2f));
    // 반복: 앞 바퀴의 마지막 L(0.9 − 1.2 = −0.3)이 앞이다.
    FindMarkersForTime(fixture.markers.View(), Length, 0.1f, true, valid, previous, next);
    CHECK(SamePair(previous, LastL, -0.4f) && SamePair(next, FirstL, 0.1f));
    FindMarkersForTime(fixture.markers.View(), Length, 0.1f, false, valid, previous, next);
    CHECK(SamePair(previous, ClipMarkerBoundary, -0.1f) && SamePair(next, FirstL, 0.1f));
    FindMarkersForTime(fixture.markers.View(), Length, 1.0f, false, valid, previous, next);
    CHECK(SamePair(previous, LastL, -0.1f) && SamePair(next, ClipMarkerBoundary, 0.2f));
    FindMarkersForTime(fixture.markers.View(), Length, 1.0f, true, valid, previous, next);
    CHECK(SamePair(previous, LastL, -0.1f) && SamePair(next, FirstL, 0.4f));
    FindMarkersForTime(fixture.markers.View(), Length, 0.6f, true, valid, previous, next);
    CHECK(SamePair(previous, FirstL, -0.4f) && SamePair(next, MiddleR, 0.0f));
    // 반복 경계: 0이면 앞 바퀴 마지막 L(−0.3), 길이면 다음 바퀴 첫 L(1.4).
    FindMarkersForTime(fixture.markers.View(), Length, 0.0f, true, valid, previous, next);
    CHECK(SamePair(previous, LastL, -0.3f) && SamePair(next, FirstL, 0.2f));
    FindMarkersForTime(fixture.markers.View(), Length, Length, true, valid, previous, next);
    CHECK(SamePair(previous, LastL, -0.3f) && SamePair(next, FirstL, 0.2f));
    // R만: 앞 바퀴 R(−0.6)과 이번 바퀴 R.
    const Span<const Name> onlyRight(both + 1, 1);
    FindMarkersForTime(fixture.markers.View(), Length, 0.4f, true, onlyRight, previous, next);
    CHECK(SamePair(previous, MiddleR, -1.0f) && SamePair(next, MiddleR, 0.2f));
}

// 시간 0에 놓인 marker는 시간 0에서 뒤(>=)로 잡힌다.
TEST(SyncMarkerQuery_MarkerAtZero) {
    MarkerFixture fixture;
    REQUIRE(fixture.ready);
    fixture.markers.Clear();
    REQUIRE(fixture.Add(fixture.right, 0.0f) && fixture.Add(fixture.left, 0.5f));
    const Name both[] = {fixture.left, fixture.right};
    ClipMarkerPair previous;
    ClipMarkerPair next;
    FindMarkersForTime(fixture.markers.View(), Length, 0.0f, true, Span<const Name>(both, 2),
                       previous, next);
    CHECK(SamePair(previous, 1, -0.7f) && SamePair(next, 0, 0.0f));
    FindMarkersForTime(fixture.markers.View(), Length, 0.0f, false, Span<const Name>(both, 2),
                       previous, next);
    CHECK(SamePair(previous, ClipMarkerBoundary, 0.0f) && SamePair(next, 0, 0.0f));
}

// 번호 → marker 공간 위치(반복 넘김·경계)와 그 역(TimeFromMarkers — 역재생 넘김 포함).
TEST(SyncMarkerQuery_Position) {
    MarkerFixture fixture;
    REQUIRE(fixture.ready);
    const auto view = fixture.markers.View();
    MarkerSyncPosition position = MakeMarkerSyncPosition(view, Length, FirstL, MiddleR, 0.4f);
    CHECK(position.previousMarker == fixture.left && position.nextMarker == fixture.right &&
          NearTime(position.positionBetweenMarkers, 0.5f));
    position = MakeMarkerSyncPosition(view, Length, LastL, FirstL, 0.1f);
    CHECK(position.previousMarker == fixture.left && position.nextMarker == fixture.left &&
          NearTime(position.positionBetweenMarkers, 0.8f));
    position = MakeMarkerSyncPosition(view, Length, LastL, FirstL, 1.0f);
    CHECK(NearTime(position.positionBetweenMarkers, 0.2f));
    position = MakeMarkerSyncPosition(view, Length, ClipMarkerBoundary, FirstL, 0.1f);
    CHECK(position.previousMarker.IsNone() && NearTime(position.positionBetweenMarkers, 0.5f));
    position = MakeMarkerSyncPosition(view, Length, LastL, ClipMarkerBoundary, 1.0f);
    CHECK(position.nextMarker.IsNone() && NearTime(position.positionBetweenMarkers, 1.0f / 3.0f));

    ClipMarkerPair previous{LastL, 0.0f};
    ClipMarkerPair next{FirstL, 0.0f};
    CHECK(NearTime(TimeFromMarkers(view, Length, previous, next, 0.8f), 0.1f));
    CHECK(NearTime(previous.timeToMarker, -0.4f) && NearTime(next.timeToMarker, 0.1f));
    // −0.2 → 1.0(역재생 넘김).
    CHECK(NearTime(TimeFromMarkers(view, Length, previous, next, 0.2f), 1.0f));
    CHECK(NearTime(previous.timeToMarker, -0.1f) && NearTime(next.timeToMarker, 0.4f));
}

// 위치 → 이 클립의 짝·시간: 비반복(그 자리), 앞 None, 뒤 None, 두 이름 None, 반복 최근접.
TEST(SyncMarkerQuery_ForPosition) {
    MarkerFixture fixture;
    REQUIRE(fixture.ready);
    const auto view = fixture.markers.View();
    ClipMarkerPair previous;
    ClipMarkerPair next;
    float time = 0.4f;
    FindMarkersForPosition(view, Length, fixture.Position(fixture.left, fixture.right, 0.5f), false,
                           previous, next, time);
    CHECK(SamePair(previous, FirstL, -0.2f) && SamePair(next, MiddleR, 0.2f) &&
          NearTime(time, 0.4f));

    time = 0.7f;
    FindMarkersForPosition(view, Length, fixture.Position(Name{}, fixture.left, 0.5f), true,
                           previous, next, time);
    CHECK(previous.markerIndex == ClipMarkerBoundary && next.markerIndex == FirstL &&
          NearTime(time, 0.1f));
    FindMarkersForPosition(view, Length, fixture.Position(fixture.left, Name{}, 0.5f), true,
                           previous, next, time);
    CHECK(previous.markerIndex == LastL && next.markerIndex == ClipMarkerBoundary &&
          NearTime(time, 1.05f));
    time = 0.3f;
    FindMarkersForPosition(view, Length, fixture.Position(Name{}, Name{}, 0.5f), true, previous,
                           next, time);
    CHECK(previous.markerIndex == ClipMarkerBoundary && next.markerIndex == ClipMarkerBoundary &&
          NearTime(time, 0.3f));

    // 반복 (L, R, 0.5): 0.5 근처는 L0→R(0.4), 1.1 근처는 넘김 짝 L2→R(1.35)가 더 가깝다 —
    // 시간은 TimeFromMarkers로 0.15다(UE와 같다).
    time = 0.5f;
    FindMarkersForPosition(view, Length, fixture.Position(fixture.left, fixture.right, 0.5f), true,
                           previous, next, time);
    CHECK(previous.markerIndex == FirstL && next.markerIndex == MiddleR && NearTime(time, 0.4f));
    time = 1.1f;
    FindMarkersForPosition(view, Length, fixture.Position(fixture.left, fixture.right, 0.5f), true,
                           previous, next, time);
    CHECK(SamePair(previous, LastL, -0.45f) && SamePair(next, MiddleR, 0.45f) &&
          NearTime(time, 0.15f));
    // 넘김 짝의 시작 쪽 자리(1.35 − 1.2 = 0.15)가 더 가까운 경우: 입력 0.1이면 L0→R(0.4)과의 거리
    // 0.3, 넘김 짝 끝 쪽(1.35) 1.25, 시작 쪽 0.05 — 넘김 짝을 고른다.
    time = 0.1f;
    FindMarkersForPosition(view, Length, fixture.Position(fixture.left, fixture.right, 0.5f), true,
                           previous, next, time);
    CHECK(previous.markerIndex == LastL && next.markerIndex == MiddleR && NearTime(time, 0.15f));

    // 반복인데 뒤 이름이 클립에 없으면 UE 대체(:4391–4405): 첫 앞 이름 marker부터 time 이상인 첫
    // marker까지 가서 그것을 앞으로, 뒤는 Boundary다. 0.7 → L2(0.9), 시간 0.9 + 0.5 × 0.3 = 1.05.
    time = 0.7f;
    FindMarkersForPosition(view, Length,
                           fixture.Position(fixture.left, fixture.Intern("Missing"), 0.5f), true,
                           previous, next, time);
    CHECK(previous.markerIndex == LastL && next.markerIndex == ClipMarkerBoundary &&
          NearTime(time, 1.05f));
    // 0.3 → R1(0.6), 시간 0.6 + 0.5 × 0.6 = 0.9.
    time = 0.3f;
    FindMarkersForPosition(view, Length,
                           fixture.Position(fixture.left, fixture.Intern("Missing"), 0.5f), true,
                           previous, next, time);
    CHECK(previous.markerIndex == MiddleR && next.markerIndex == ClipMarkerBoundary &&
          NearTime(time, 0.9f));
}

// 이웃 짝 matching: 첫 짝, start 이후·이전, 없음·None·marker 둘 미만.
TEST(SyncMarkerQuery_Matching) {
    MarkerFixture fixture;
    REQUIRE(fixture.ready);
    const auto view = fixture.markers.View();
    const MarkerSyncPosition leftRight = fixture.Position(fixture.left, fixture.right, 0.5f);
    const MarkerSyncPosition rightLeft = fixture.Position(fixture.right, fixture.left, 0.5f);
    const MarkerSyncPosition leftLeft = fixture.Position(fixture.left, fixture.left, 0.5f);
    CHECK(NearTime(FirstMatchingTime(view, leftRight), 0.4f));
    CHECK(NearTime(FirstMatchingTime(view, rightLeft), 0.75f));
    CHECK(FirstMatchingTime(view, leftLeft) == 0.0f);
    CHECK(FirstMatchingTime(view, fixture.Position(Name{}, fixture.right, 0.5f)) == 0.0f);

    CHECK(NextMatchingTime(view, leftRight, 0.5f) == 0.5f);
    CHECK(NearTime(NextMatchingTime(view, rightLeft, 0.5f), 0.75f));
    CHECK(NearTime(NextMatchingTime(view, leftRight, 0.4f), 0.4f));
    CHECK(NextMatchingTime(view, fixture.Position(fixture.left, Name{}, 0.5f), 0.3f) == 0.3f);

    CHECK(PreviousMatchingTime(view, rightLeft, 0.7f) == 0.7f);
    CHECK(NearTime(PreviousMatchingTime(view, leftRight, 0.7f), 0.4f));
    CHECK(NearTime(PreviousMatchingTime(view, rightLeft, 0.75f), 0.75f));
    CHECK(PreviousMatchingTime(view.Slice(0, 1), leftRight, 0.7f) == 0.7f);
}

} // namespace sync_marker_query_tests_file
} // namespace rocks::test
