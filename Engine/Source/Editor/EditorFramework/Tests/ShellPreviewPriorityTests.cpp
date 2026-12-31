#include "../Private/Shell/ShellPreviewPriority.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderData/ViewDesc.h>
#include <TestSupport/Test.h>

// 먼저 구울 물체를 고르는 규칙의 시험이다(Docs/Design/Ignis 14.20.8절): 보이는 것을 화면 크기
// 순으로 고르고, 정한 수에서 자르고, 여러 번에 나눠 훑어도 답이 같고, 그대로면 다시 고르지 않는다.
namespace shell_preview_priority_tests_file {

using namespace rocks;
using editor::ShellPreviewPriority;

namespace {

LightBakePreviewObject MakeBox(uint64 id, const Vec3d& center, double halfSize) noexcept {
    const Vec3d half(halfSize, halfSize, halfSize);
    return LightBakePreviewObject{LightBakeKey{1, id}, Box<double>(center - half, center + half)};
}

// 원점에서 +X를 보는 카메라다.
render::ViewDesc MakeCamera() noexcept {
    render::ViewDesc camera;
    camera.renderSize = IntVec2(1000, 1000);
    camera.bufferSize = camera.renderSize;
    return camera;
}

// 고른 것이 ids와 순서까지 같은지다.
bool Picks(const ShellPreviewPriority& priority, Span<const uint64> ids) noexcept {
    const Span<const LightBakeKey> keys = priority.Keys();
    bool isSame = keys.Size() == ids.Size();
    for (usize index = 0; isSame && index < keys.Size(); ++index) {
        isSame = keys[index] == LightBakeKey{1, ids[index]};
    }

    return isSame;
}

} // namespace

// 뒤에 있거나 옆으로 벗어난 것은 고르지 않는다. 멀면 커도 뒤로 간다. 크기가 같으면 앞의 것이
// 먼저다.
TEST(ShellPreviewPriority_PicksLargestOnScreen) {
    SystemAllocator allocator;
    ShellPreviewPriority priority(allocator);
    const LightBakePreviewObject objects[] = {
        MakeBox(1, Vec3d(1000.0, 0.0, 0.0), 10.0), MakeBox(2, Vec3d(-500.0, 0.0, 0.0), 100.0),
        MakeBox(3, Vec3d(10000.0, 0.0, 0.0), 50.0), MakeBox(4, Vec3d(200.0, 0.0, 0.0), 10.0),
        MakeBox(5, Vec3d(100.0, 5000.0, 0.0), 100.0), MakeBox(6, Vec3d(1000.0, 0.0, 0.0), 10.0),
        // 카메라를 품는다.
        MakeBox(7, Vec3d(), 5.0)};
    CHECK(priority.Keys().IsEmpty());
    REQUIRE(priority.Update(Span<const LightBakePreviewObject>(objects), MakeCamera()));
    const uint64 expected[] = {7, 4, 1, 6, 3};
    CHECK(Picks(priority, Span<const uint64>(expected)));
}

// 직교 카메라는 거리를 보지 않는다.
TEST(ShellPreviewPriority_OrthographicIgnoresDistance) {
    SystemAllocator allocator;
    ShellPreviewPriority priority(allocator);
    render::ViewDesc camera = MakeCamera();
    camera.projection = render::ViewProjection::Orthographic;
    camera.orthoWidth = 1000.0;
    camera.orthoNearPlane = 0.0;
    camera.orthoFarPlane = 100000.0;
    const LightBakePreviewObject objects[] = {MakeBox(1, Vec3d(100.0, 0.0, 0.0), 10.0),
                                              MakeBox(2, Vec3d(9000.0, 0.0, 0.0), 20.0),
                                              MakeBox(3, Vec3d(100.0, 900.0, 0.0), 20.0)};
    REQUIRE(priority.Update(Span<const LightBakePreviewObject>(objects), camera));
    const uint64 expected[] = {2, 1};
    CHECK(Picks(priority, Span<const uint64>(expected)));
}

// 카메라가 그대로면 다시 고르지 않고, 움직여도 고른 것이 같으면 알리지 않는다. 회전만 바뀌어도 다시
// 고른다. 새 굽기를 시작하면 처음부터다.
TEST(ShellPreviewPriority_ReportsOnlyChanges) {
    SystemAllocator allocator;
    ShellPreviewPriority priority(allocator);
    const LightBakePreviewObject boxes[] = {MakeBox(1, Vec3d(1000.0, 0.0, 0.0), 10.0),
                                            MakeBox(2, Vec3d(-1000.0, 0.0, 0.0), 10.0)};
    const Span<const LightBakePreviewObject> objects(boxes);
    render::ViewDesc camera = MakeCamera();
    CHECK(!priority.Update({}, camera));
    REQUIRE(priority.Update(objects, camera));
    const uint64 front[] = {1};
    CHECK(Picks(priority, Span<const uint64>(front)));
    CHECK(!priority.Update(objects, camera));

    camera.cameraLocation.x = 5.0;
    CHECK(!priority.Update(objects, camera));
    CHECK(Picks(priority, Span<const uint64>(front)));

    camera.cameraRotation.yaw = 180.0;
    REQUIRE(priority.Update(objects, camera));
    const uint64 back[] = {2};
    CHECK(Picks(priority, Span<const uint64>(back)));

    // 아무것도 보이지 않아도 바뀐 것이다. 앞에 보낸 목록을 비운다.
    camera.cameraRotation.yaw = 90.0;
    REQUIRE(priority.Update(objects, camera));
    CHECK(priority.Keys().IsEmpty());

    camera.cameraRotation.yaw = 180.0;
    REQUIRE(priority.Update(objects, camera));
    priority.Reset();
    CHECK(priority.Keys().IsEmpty());
    REQUIRE(priority.Update(objects, camera));
    CHECK(Picks(priority, Span<const uint64>(back)));

    // 처음부터 다시 할 때는 고른 것이 없어도 알린다. 받는 쪽에 옛 목록이 남아 있을 수 있다.
    priority.Reset();
    camera.cameraRotation.yaw = 90.0;
    REQUIRE((priority.Update(objects, camera) && priority.Keys().IsEmpty()));
    CHECK(!priority.Update(objects, camera));
    camera.cameraRotation.yaw = 180.0;
    REQUIRE(priority.Update(objects, camera));

    // 볼 수 없는 카메라는 아무것도 바꾸지 않는다.
    camera.renderSize = IntVec2();
    CHECK(!priority.Update(objects, camera));
    CHECK(Picks(priority, Span<const uint64>(back)));
}

// 물체가 많으면 여러 번에 나눠 훑고 큰 것 256개만 남긴다. 고른 것은 한 번에 훑은 것과 같다. 훑는
// 동안 카메라가 움직여도 시작할 때의 카메라로 마친 뒤 새 카메라로 다시 훑는다.
TEST(ShellPreviewPriority_ScansManyObjectsInParts) {
    constexpr usize Part = ShellPreviewPriority::ObjectsPerUpdate;
    constexpr usize Count = 2 * Part + 1;
    constexpr usize Kept = ShellPreviewPriority::MaximumObjects;
    // 크기의 차례가 이 간격으로 번호를 돈다. Count와 서로소라 큰 것이 세 부분에 고루 섞인다.
    constexpr usize Stride = 7919;
    SystemAllocator allocator;
    // rank번째로 큰 물체의 번호다. 크기는 둘씩 같고, 같으면 번호가 작은 것이 먼저다.
    Array<usize> order(allocator);
    Array<LightBakePreviewObject> objects(allocator);
    REQUIRE((order.TryResize(Count) && objects.TryResize(Count)));
    for (usize rank = 0; rank < Count; ++rank) {
        const usize index = rank * Stride % Count;
        order[rank] = index;
        const double size = 50.0 - static_cast<double>(rank / 2) * 0.001;
        objects[index] = MakeBox(index, Vec3d(1000.0, 0.0, 0.0), size);
    }

    bool isInPart[3] = {};
    for (usize rank = 0; rank < Kept; rank += 2) {
        if (order[rank] > order[rank + 1]) {
            const usize later = order[rank];
            order[rank] = order[rank + 1];
            order[rank + 1] = later;
        }

        isInPart[order[rank] / Part] = true;
        isInPart[order[rank + 1] / Part] = true;
    }

    // 고를 것이 앞의 두 부분에 모두 있다. 셋째는 물체 하나다.
    REQUIRE((isInPart[0] && isInPart[1]));
    ShellPreviewPriority priority(allocator);
    render::ViewDesc camera = MakeCamera();
    CHECK(!priority.Update(objects.View(), camera));
    camera.cameraRotation.yaw = 180.0;
    CHECK(!priority.Update(objects.View(), camera));
    CHECK(priority.Keys().IsEmpty());
    REQUIRE(priority.Update(objects.View(), camera));
    REQUIRE(priority.Keys().Size() == Kept);
    for (usize rank = 0; rank < Kept; ++rank) {
        CHECK((priority.Keys()[rank] == LightBakeKey{1, order[rank]}));
    }

    // 뒤를 보는 카메라의 차례다.
    CHECK(!priority.Update(objects.View(), camera));
    CHECK(!priority.Update(objects.View(), camera));
    REQUIRE(priority.Update(objects.View(), camera));
    CHECK(priority.Keys().IsEmpty());
}

} // namespace shell_preview_priority_tests_file
