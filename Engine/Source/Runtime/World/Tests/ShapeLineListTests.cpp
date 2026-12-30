#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <World/Primitives/ShapeLineList.h>

// 모양 선 시험이다(Docs/Design/AudioSystem 3.63.14절 5): 모양마다 선 수, 끝점이 모양 위에 있는지,
// 축과 scale, 할당 실패를 본다.
using namespace rocks;

namespace shape_line_list_tests_file {

namespace {

constexpr double Tolerance = 1.0e-6;
constexpr double Radius = 100.0;
constexpr usize CircleSides = 25;

bool IsNear(double left, double right) noexcept {
    return math::Abs(left - right) <= Tolerance;
}

// 모든 끝점이 center에서 distance만큼 떨어졌는지다.
bool AllAt(const ShapeLineList& lines, const Vec3d& center, double distance) noexcept {
    for (const ShapeLine& line : lines.Lines()) {
        if (!IsNear((line.start - center).Length(), distance) ||
            !IsNear((line.end - center).Length(), distance)) {
            return false;
        }
    }

    return true;
}

// 첫 limit번만 성공하는 할당자다.
class LimitedAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        if (count == limit) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        ++count;
        return system_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return system_.Deallocate(address);
    }

    uint32 limit = 1;
    uint32 count = 0;

private:
    SystemAllocator system_;
};

} // namespace

TEST(ShapeLineList_Sphere) {
    SystemAllocator allocator;
    ShapeLineList lines(allocator);
    const Vec3d center(10.0, 20.0, 30.0);
    lines.AddSphere(center, ShapeAxes{}, Radius, Color::Red(), 2.0f);
    REQUIRE(lines.Lines().Size() == CircleSides * 3 && !lines.HasFailed());
    CHECK(AllAt(lines, center, Radius));
    CHECK(lines.Lines()[0].color == Color::Red() && lines.Lines()[0].thickness == 2.0f);
    // 원은 닫혀 있다.
    CHECK((lines.Lines()[0].start - lines.Lines()[CircleSides - 1].end).Length() <= Tolerance);
    lines.Clear();
    CHECK(lines.Lines().IsEmpty());

    // 변 수는 16과 64 사이다. 아주 큰 반경도 넘치지 않는다.
    lines.AddSphere(center, ShapeAxes{}, 1.0, Color::Red());
    CHECK(lines.Lines().Size() == 16 * 3);
    lines.Clear();
    lines.AddSphere(center, ShapeAxes{}, 1.0e12, Color::Red());
    CHECK(lines.Lines().Size() == 64 * 3);
}

TEST(ShapeLineList_Box) {
    SystemAllocator allocator;
    ShapeLineList lines(allocator);
    Transform place;
    place.translation = Vec3d(100.0, 0.0, 0.0);
    place.rotation = Rotator(0.0, 90.0, 0.0).ToQuaternion();
    place.scale = Vec3d(2.0, 1.0, 1.0);
    lines.AddBox(place.ToMatrix(), Vec3d(10.0, 25.0, 30.0), Color::Green());
    REQUIRE(lines.Lines().Size() == 12);
    // yaw 90도라 두 배로 늘린 x가 world의 y로 간다.
    for (const ShapeLine& line : lines.Lines()) {
        CHECK(IsNear(math::Abs(line.start.x - 100.0), 25.0));
        CHECK(IsNear(math::Abs(line.start.y), 20.0));
        CHECK(IsNear(math::Abs(line.start.z), 30.0));
    }
}

TEST(ShapeLineList_Capsule) {
    SystemAllocator allocator;
    ShapeLineList lines(allocator);
    // 반경 64는 변 16개다: 원 둘, 반원 넷, 옆선 넷.
    constexpr usize Sides = 16;
    lines.AddCapsule(Vec3d(), ShapeAxes{}, 64.0, 200.0, Color::Blue());
    REQUIRE(lines.Lines().Size() == Sides * 2 + Sides / 2 * 4 + 4);
    double top = 0.0;
    double bottom = 0.0;
    double side = 0.0;
    for (const ShapeLine& line : lines.Lines()) {
        top = math::Max(top, math::Max(line.start.z, line.end.z));
        bottom = math::Min(bottom, math::Min(line.start.z, line.end.z));
        side = math::Max(side, math::Abs(line.start.x));
    }

    CHECK(IsNear(top, 200.0) && IsNear(bottom, -200.0) && IsNear(side, 64.0));

    // 변 수를 정하면 그대로 쓴다.
    lines.Clear();
    lines.AddCapsule(Vec3d(), ShapeAxes{}, 64.0, 200.0, Color::Blue(), 0.0f, 25);
    CHECK(lines.Lines().Size() == 25 * 2 + 12 * 4 + 4);

    // 반경이 반 높이보다 크면 구다.
    lines.Clear();
    lines.AddCapsule(Vec3d(), ShapeAxes{}, 100.0, 50.0, Color::Blue());
    CHECK(AllAt(lines, Vec3d(), 50.0));
}

TEST(ShapeLineList_CappedCone) {
    SystemAllocator allocator;
    ShapeLineList lines(allocator);
    const Vec3d origin(5.0, 0.0, 0.0);
    constexpr usize SideLines = 16;
    constexpr usize ArcLines = 2 * 10;
    lines.AddCappedCone(origin, ShapeAxes{}, Radius, 60.0, Color::White());
    REQUIRE(lines.Lines().Size() == SideLines + ArcLines + SideLines);
    double reach = 0.0;
    for (const ShapeLine& line : lines.Lines()) {
        // 끝점은 모두 구면 위에 있고, 옆선의 시작만 꼭짓점이다.
        CHECK(IsNear((line.end - origin).Length(), Radius));
        const double from = (line.start - origin).Length();
        CHECK(IsNear(from, 0.0) || IsNear(from, Radius));
        CHECK(line.end.x - origin.x >= Radius * 0.5 - Tolerance);
        reach = math::Max(reach, line.end.x - origin.x);
    }

    CHECK(IsNear(reach, Radius));

    // 90도를 넘으면 뒤로 벌어진다.
    lines.Clear();
    lines.AddCappedCone(origin, ShapeAxes{}, Radius, 120.0, Color::White());
    CHECK(IsNear(lines.Lines()[0].end.x - origin.x, -Radius * 0.5));
}

TEST(ShapeLineList_AllocationFailure) {
    LimitedAllocator allocator;
    ShapeLineList lines(allocator);
    lines.AddSphere(Vec3d(), ShapeAxes{}, 1.0e6, Color::Red());
    CHECK(lines.HasFailed());
    lines.Clear();
    CHECK(!lines.HasFailed() && lines.Lines().IsEmpty());
}

} // namespace shape_line_list_tests_file
