// component 붓의 끌기가 덮는 칸 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드):
// 방향마다 촘촘히 찍은 결과와 견주기, 칸 모서리, 움직이지 않음, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/HashSet.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainComponentStroke.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_component_stroke_tests_file {

namespace {

constexpr int32 StrokeQuads = 7;
// 촘촘히 찍는 수다. 가장 긴 선분(40칸)에서 한 칸에 100번 넘게 찍는다.
constexpr int32 StrokeSamples = 5000;

struct StrokeLine {
    Vec2d from;
    Vec2d to;
};

Vec2d StrokeAt(const StrokeLine& line, double at) noexcept {
    return Vec2d(line.from.x + (line.to.x - line.from.x) * at,
                 line.from.y + (line.to.y - line.from.y) * at);
}

// 선분이 붓 칸을 옮긴 영역을 실제로 지나는지 본다. 칸 key를 붓이 덮으려면 포인터가 key 칸을 붓
// 크기만큼 넓힌 사각형 안에 있어야 한다. 그 사각형을 선분이 지나는지 자르기로 확인한다.
bool StrokePasses(const StrokeLine& line, IntVec2 key, int32 size) noexcept {
    const double half = static_cast<double>(size - 1) / 2.0;
    const double low[2] = {(key.x - half) * StrokeQuads, (key.y - half) * StrokeQuads};
    const double high[2] = {(key.x + half + 1.0) * StrokeQuads, (key.y + half + 1.0) * StrokeQuads};
    const double start[2] = {line.from.x, line.from.y};
    const double delta[2] = {line.to.x - line.from.x, line.to.y - line.from.y};
    double enter = 0.0;
    double leave = 1.0;
    for (usize axis = 0; axis < 2; ++axis) {
        if (delta[axis] == 0.0) {
            if (start[axis] < low[axis] || start[axis] > high[axis]) {
                return false;
            }

            continue;
        }

        double first = (low[axis] - start[axis]) / delta[axis];
        double second = (high[axis] - start[axis]) / delta[axis];
        if (first > second) {
            const double swapped = first;
            first = second;
            second = swapped;
        }

        enter = first > enter ? first : enter;
        leave = second < leave ? second : leave;
    }

    return enter <= leave;
}

void StrokeCheck(const StrokeLine& line, int32 size) {
    Array<IntVec2> keys(TerrainAllocator());
    REQUIRE(TerrainComponentStrokeKeys(line.from, line.to, StrokeQuads, size, keys));
    HashSet<uint64> found(TerrainAllocator());
    for (const IntVec2& key : keys) {
        CHECK(!found.Contains(TerrainComponentKeys::Pack(key)));
        REQUIRE(found.Add(TerrainComponentKeys::Pack(key)));
        CHECK(StrokePasses(line, key, size));
    }

    uint32 missing = 0;
    for (int32 step = 0; step <= StrokeSamples; ++step) {
        const Vec2d at = StrokeAt(line, static_cast<double>(step) / StrokeSamples);
        const IntRect rect = TerrainComponentBrushKeys(at, StrokeQuads, size);
        for (int32 y = rect.min.y; y < rect.max.y; ++y) {
            for (int32 x = rect.min.x; x < rect.max.x; ++x) {
                missing += found.Contains(TerrainComponentKeys::Pack(IntVec2{x, y})) ? 0u : 1u;
            }
        }
    }

    CHECK(missing == 0);
}

} // namespace

TEST(TerrainBrush_StrokeKeysCoverTheLine) {
    // 가로, 세로, 완만한 선, 가파른 선, 모서리 가까이 스치는 선, 음수 자리를 지나는 긴 선이다.
    const StrokeLine lines[] = {
        {Vec2d(3.0, 3.0), Vec2d(45.0, 3.0)},     {Vec2d(3.0, 3.0), Vec2d(3.0, -45.0)},
        {Vec2d(1.0, 2.0), Vec2d(60.0, 15.5)},    {Vec2d(5.0, 60.0), Vec2d(9.5, -13.0)},
        {Vec2d(0.0, 6.9), Vec2d(30.0, 37.2)},    {Vec2d(-140.3, -97.1), Vec2d(139.7, 52.3)},
        {Vec2d(6.99, 6.99), Vec2d(7.01, 7.005)}, {Vec2d(2.0, 2.0), Vec2d(2.5, 2.5)}};
    for (const StrokeLine& line : lines) {
        for (const int32 size : {1, 2, 3, 4}) {
            StrokeCheck(line, size);
            StrokeCheck(StrokeLine{line.to, line.from}, size);
        }
    }
}

// 지나간 순서대로 담고, 모서리의 한 점만 지나는 대각선은 옆 칸을 넣지 않는다.
TEST(TerrainBrush_StrokeKeysOrderAndCorner) {
    Array<IntVec2> keys(TerrainAllocator());
    REQUIRE(TerrainComponentStrokeKeys(Vec2d(17.0, 3.0), Vec2d(3.0, 3.0), StrokeQuads, 1, keys));
    const IntVec2 back[] = {{2, 0}, {1, 0}, {0, 0}};
    REQUIRE(keys.Size() == 3);
    for (usize index = 0; index < keys.Size(); ++index) {
        CHECK(keys[index] == back[index]);
    }

    const StrokeLine diagonals[] = {{Vec2d(1.0, 1.0), Vec2d(20.0, 20.0)},
                                    {Vec2d(1.0, 20.0), Vec2d(20.0, 1.0)}};
    for (const StrokeLine& line : diagonals) {
        REQUIRE(TerrainComponentStrokeKeys(line.from, line.to, StrokeQuads, 1, keys));
        CHECK(keys.Size() == 3);
    }

    // 움직이지 않으면 그 자리의 붓 칸이다(행 우선).
    REQUIRE(TerrainComponentStrokeKeys(Vec2d(10.0, 10.0), Vec2d(10.0, 10.0), StrokeQuads, 2, keys));
    const IntVec2 still[] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    REQUIRE(keys.Size() == 4);
    for (usize index = 0; index < keys.Size(); ++index) {
        CHECK(keys[index] == still[index]);
    }
}

TEST(TerrainBrush_StrokeKeysRefusals) {
    const Vec2d inside(1.0, 1.0);
    const Vec2d unknown(platform::PlatformMath::QuietNaN<double>(), 0.0);
    const Vec2d far(static_cast<double>(TerrainComponentStrokeMaxCrossings + 2) * StrokeQuads, 1.0);
    Array<IntVec2> keys(TerrainAllocator());
    const auto refused = [&](const Vec2d& from, const Vec2d& to, int32 quads, int32 size) noexcept {
        return keys.TryPushBack(IntVec2{}) &&
               TerrainComponentStrokeKeys(from, to, quads, size, keys).Error() ==
                   ErrorCode::InvalidArgument &&
               keys.IsEmpty();
    };
    CHECK(refused(unknown, inside, StrokeQuads, 1));
    CHECK(refused(inside, unknown, StrokeQuads, 1));
    CHECK(refused(inside, far, StrokeQuads, 1));
    CHECK(refused(inside, inside, 0, 1));
    CHECK(refused(inside, inside, StrokeQuads, 0));
}

} // namespace rocks::test::terrain_component_stroke_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
