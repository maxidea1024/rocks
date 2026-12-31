#include "../Private/Composition/Preview/AnimationCompositionChains.h"
#include "../Private/Composition/Preview/AnimationCompositionPreviewPath.h"
#include "AnimationCompositionPlayTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 섹션의 사슬과 미리 보는 길이다(Docs/Design/AnimationComposition 13.15.4절). 컴포넌트 없이 규칙만
// 본다.
namespace animation_composition_preview_path_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::composition_play_test;

namespace {

constexpr double FrameRate = 10.0;

// 1초씩인 섹션들의 연결로 사슬을 찾는다.
struct ChainBench {
    SystemAllocator allocator;
    AnimationCompositionChains chains{allocator};

    template <usize Count>
    bool Build(const uint32 (&next)[Count]) noexcept {
        const TestSections<Count> sections(next);
        return chains.Build(sections.View()).IsOk();
    }

    template <usize Count>
    bool Is(uint32 chain, const uint32 (&expected)[Count], uint32 loopsTo) const noexcept {
        return IsSamePlay(chains.Sections(chain), expected) && chains.LoopsTo(chain) == loopsTo;
    }
};

struct PathBench {
    SystemAllocator allocator;
    AnimationCompositionPreviewPath path{allocator};

    template <usize Total, usize Count>
    Result<void> Build(const float (&bounds)[Total], const uint32 (&order)[Count],
                       uint32 loopsTo) noexcept {
        const TestSections<Total - 1> sections(bounds);
        return path.Build(sections.View(), Span<const uint32>(order, Count), loopsTo);
    }

    bool Steps(const AnimationCompositionPlace& from, int32 frames,
               const AnimationCompositionPlace& expected) const noexcept {
        return IsAt(path.Step(from, frames, FrameRate), expected.section, expected.time);
    }
};

} // namespace

TEST(EditorAnimation_CompositionChainsFollowLinks) {
    ChainBench bench;
    REQUIRE(bench.Build({1, 2, None}));
    CHECK(bench.chains.Count() == 1 && bench.Is(0, {0, 1, 2}, None));

    // 놓인 순서와 다른 연결이다. 처음은 놓인 순서로 고른다.
    REQUIRE(bench.Build({2, None, 1}));
    CHECK(bench.chains.Count() == 1 && bench.Is(0, {0, 2, 1}, None));

    // 뒤에서 앞으로다. 앞의 것이 이미 든 섹션은 새 사슬을 만들지 않지만, 가리키는 쪽은 만든다.
    REQUIRE(bench.Build({None, 0}));
    CHECK(bench.chains.Count() == 2 && bench.Is(0, {0}, None) && bench.Is(1, {1, 0}, None));

    // 연결이 없으면 섹션마다 하나다.
    REQUIRE(bench.Build({None, None, None}));
    CHECK(bench.chains.Count() == 3 && bench.Is(2, {2}, None));
}

TEST(EditorAnimation_CompositionChainsShareSections) {
    ChainBench bench;
    // A와 B가 모두 C를 가리킨다.
    REQUIRE(bench.Build({2, 2, None}));
    REQUIRE(bench.chains.Count() == 2);
    CHECK(bench.Is(0, {0, 2}, None) && bench.Is(1, {1, 2}, None));
    CHECK(bench.chains.FindFirst(2) == 0 && bench.chains.FindFirst(1) == 1);
    CHECK(bench.chains.FindHead(1) == 1 && bench.chains.FindHead(2) == bench.chains.NoChain);
    CHECK(bench.chains.Contains(1, 2) && !bench.chains.Contains(1, 0));
    CHECK(bench.chains.FindFirst(3) == bench.chains.NoChain);
}

TEST(EditorAnimation_CompositionChainsLoop) {
    ChainBench bench;
    // 자기 순환이다.
    REQUIRE(bench.Build({0, None}));
    CHECK(bench.chains.Count() == 2 && bench.Is(0, {0}, 0) && bench.chains.IsLooped(0, 0));
    CHECK(!bench.chains.IsLooped(1, 1));

    // A→B→C→B
    REQUIRE(bench.Build({1, 2, 1}));
    CHECK(bench.chains.Count() == 1 && bench.Is(0, {0, 1, 2}, 1));
    CHECK(!bench.chains.IsLooped(0, 0) && bench.chains.IsLooped(0, 1) &&
          bench.chains.IsLooped(0, 2));

    // 두 사슬이 같은 순환으로 들어간다.
    REQUIRE(bench.Build({1, 1, 1}));
    CHECK(bench.chains.Count() == 2 && bench.Is(0, {0, 1}, 1) && bench.Is(1, {2, 1}, 1));
}

TEST(EditorAnimation_CompositionChainsAcceptNothingAndBadLinks) {
    ChainBench bench;
    REQUIRE(bench.Build({5}));
    CHECK(bench.chains.Count() == 1 && bench.Is(0, {0}, None));
    REQUIRE(bench.chains.Build({}).IsOk());
    CHECK(bench.chains.Count() == 0 && bench.chains.FindFirst(0) == bench.chains.NoChain);
}

TEST(EditorAnimation_CompositionPathLinksOnlyItsSections) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f, 3.0f}, {0, 2}, None).IsOk());
    CHECK(bench.path.StepOf(0) == 0 && bench.path.StepOf(2) == 1 && !bench.path.Contains(1));
    CHECK(bench.path.Next(0) == 2 && bench.path.Next(2) == None && bench.path.Next(1) == None);
    CHECK(bench.path.Previous(2) == 0 && bench.path.Previous(0) == None);
    CHECK(bench.path.Previous(1) == None && bench.path.Next(9) == None);
    CHECK(IsAt(bench.path.Start(), 0, 0.0f) && IsAt(bench.path.End(), 2, 3.0f));

    // 반복이면 마지막이 처음으로 이어진다.
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f, 3.0f}, {0, 2}, 0).IsOk());
    CHECK(bench.path.Next(2) == 0 && bench.path.Previous(0) == 2);
}

// 앞이 둘이면 런타임처럼 뒤에 놓인 것이다.
TEST(EditorAnimation_CompositionPathPicksTheLaterPrevious) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f, 3.0f}, {0, 1, 2}, 1).IsOk());
    CHECK(bench.path.Previous(1) == 2);
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f, 3.0f}, {2, 1, 0}, 1).IsOk());
    CHECK(bench.path.Previous(1) == 2 && bench.path.Next(0) == 1);
}

TEST(EditorAnimation_CompositionPathRejectsBadOrders) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f}, {0, 1}, None).IsOk());
    CHECK(bench.Build({0.0f, 1.0f, 2.0f}, {0, 0}, None).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Build({0.0f, 1.0f, 2.0f}, {2}, None).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Build({0.0f, 1.0f, 2.0f}, {0}, 1).Error() == ErrorCode::InvalidArgument);
    const TestSections<2> sections({0.0f, 1.0f, 2.0f});
    CHECK(bench.path.Build(sections.View(), {}, None).Error() == ErrorCode::InvalidArgument);
    // 앞의 길이 남는다.
    CHECK(bench.path.Steps().Size() == 2);
    bench.path.Clear();
    CHECK(bench.path.IsEmpty() && !bench.path.Contains(0));
}

TEST(EditorAnimation_CompositionPathEndsByDirection) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f}, {0, 1}, None).IsOk());
    CHECK(bench.path.IsAtEnd({1, 2.0f}, true) && !bench.path.IsAtEnd({1, 1.9f}, true));
    CHECK(!bench.path.IsAtEnd({0, 1.0f}, true));
    CHECK(bench.path.IsAtEnd({0, 0.0f}, false) && !bench.path.IsAtEnd({1, 1.0f}, false));

    // 처음으로 돌아가면 어느 쪽에도 끝이 없다.
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f}, {0, 1}, 0).IsOk());
    CHECK(!bench.path.IsAtEnd({1, 2.0f}, true) && !bench.path.IsAtEnd({0, 0.0f}, false));

    // 중간으로 돌아가면 뒤로 가는 끝만 있다.
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f}, {0, 1}, 1).IsOk());
    CHECK(!bench.path.IsAtEnd({1, 2.0f}, true) && bench.path.IsAtEnd({0, 0.0f}, false));
}

TEST(EditorAnimation_CompositionPathStepsOnFrames) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f}, {0, 1}, None).IsOk());
    CHECK(bench.Steps({0, 0.0f}, 1, {0, 0.1f}));
    CHECK(bench.Steps({0, 0.1f}, 1, {0, 0.2f}) && bench.Steps({0, 0.2f}, -1, {0, 0.1f}));
    // 눈금 사이면 가까운 눈금으로 간다.
    CHECK(bench.Steps({0, 0.25f}, 1, {0, 0.3f}) && bench.Steps({0, 0.25f}, -1, {0, 0.2f}));
    // 눈금에 거의 닿은 자리는 그 눈금이다.
    CHECK(bench.Steps({0, 0.29995f}, 1, {0, 0.4f}) && bench.Steps({0, 0.30005f}, -1, {0, 0.2f}));
    CHECK(bench.Steps({0, 0.0f}, 5, {0, 0.5f}) && bench.Steps({0, 0.5f}, -3, {0, 0.2f}));
    CHECK(bench.Steps({0, 0.3f}, 0, {0, 0.3f}));
}

// float의 간격이 눈금의 허용 오차보다 큰 긴 섹션에서도 누를 때마다 한 눈금씩 간다.
TEST(EditorAnimation_CompositionPathStepsThroughLongSections) {
    PathBench bench;
    constexpr float Length = 1200.0f;
    REQUIRE(bench.Build({0.0f, Length}, {0}, None).IsOk());
    constexpr double Rate = 120.0;
    constexpr int32 FirstFrame = 1000 * 120;
    constexpr int32 Count = 256;
    AnimationCompositionPlace place{.section = 0, .time = static_cast<float>(FirstFrame / Rate)};
    bool isEven = true;
    for (int32 frame = FirstFrame + 1; frame <= FirstFrame + Count; ++frame) {
        place = bench.path.Step(place, 1, Rate);
        isEven = isEven && place.time == static_cast<float>(frame / Rate);
    }

    CHECK(isEven);
    for (int32 frame = FirstFrame + Count - 1; frame >= FirstFrame; --frame) {
        place = bench.path.Step(place, -1, Rate);
        isEven = isEven && place.time == static_cast<float>(frame / Rate);
    }

    CHECK(isEven);
}

// 이어지는 섹션의 끝은 다음 섹션의 시작이라 보이지 않는다.
TEST(EditorAnimation_CompositionPathStepsAcrossSections) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f}, {1, 0}, None).IsOk());
    CHECK(bench.Steps({1, 1.9f}, 1, {0, 0.0f}) && bench.Steps({0, 0.0f}, -1, {1, 1.9f}));
    CHECK(bench.Steps({1, 1.8f}, 3, {0, 0.1f}) && bench.Steps({0, 0.1f}, -3, {1, 1.8f}));

    // 양 끝에서는 머문다.
    CHECK(bench.Steps({0, 0.9f}, 1, {0, 1.0f}) && bench.Steps({0, 1.0f}, 1, {0, 1.0f}));
    CHECK(bench.Steps({1, 1.0f}, -1, {1, 1.0f}) && bench.Steps({0, 1.0f}, -1, {0, 0.9f}));
}

// 반복이어도 길의 마지막 끝은 볼 수 있다.
TEST(EditorAnimation_CompositionPathStepsAroundALoop) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f}, {0, 1}, 0).IsOk());
    CHECK(bench.Steps({1, 1.9f}, 1, {1, 2.0f}) && bench.Steps({1, 2.0f}, 1, {0, 0.0f}));
    CHECK(bench.Steps({0, 0.0f}, -1, {1, 1.9f}));

    // 중간 순환의 경계에서는 앞이 둘이라 제자리로 돌아오지 않는다.
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f, 3.0f}, {0, 1, 2}, 1).IsOk());
    CHECK(bench.Steps({0, 0.9f}, 1, {1, 1.0f}) && bench.Steps({1, 1.0f}, -1, {2, 2.9f}));
}

// 시작이 눈금에 없는 섹션과, 한 프레임보다 짧은 섹션이다.
TEST(EditorAnimation_CompositionPathStepsThroughUnevenSections) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 0.25f, 0.28f, 0.5f}, {0, 1, 2}, None).IsOk());
    CHECK(bench.Steps({0, 0.2f}, 1, {1, 0.25f}) && bench.Steps({1, 0.25f}, 1, {2, 0.28f}));
    CHECK(bench.Steps({2, 0.28f}, 1, {2, 0.3f}));
    CHECK(bench.Steps({2, 0.3f}, -1, {2, 0.28f}) && bench.Steps({2, 0.28f}, -1, {1, 0.25f}));
    CHECK(bench.Steps({1, 0.25f}, -1, {0, 0.2f}));
}

TEST(EditorAnimation_CompositionPathIgnoresBadSteps) {
    PathBench bench;
    REQUIRE(bench.Build({0.0f, 1.0f, 2.0f}, {0}, None).IsOk());
    CHECK(IsAt(bench.path.Step({0, 0.3f}, 1, 0.0), 0, 0.3f));
    CHECK(IsAt(bench.path.Step({0, 0.3f}, 1, -1.0), 0, 0.3f));
    // 길에 없는 섹션이다.
    CHECK(IsAt(bench.path.Step({1, 1.3f}, 1, FrameRate), 1, 1.3f));
}

} // namespace animation_composition_preview_path_tests_file
