// 볼륨 라이트맵 벽돌 atlas의 배치 시험이다(Docs/Design/Ignis 14.17.7절): 모든 번호가 atlas 안의
// 서로 다른 자리이고, 축마다 256을 넘지 않고, 빈자리가 y × z보다 적다.
#include <Base/InitializerList.h>
#include <StaticLighting/Volume/VolumeBrickAtlas.h>
#include <TestSupport/Test.h>

namespace rocks::test::volume_brick_atlas_tests_file {

TEST(VolumeBrickAtlas_WastesLessThanOneColumn) {
    struct Case {
        uint32 count;
        IntVec3 size;
    };
    const Case cases[] = {{1, IntVec3(1, 1, 1)},
                          {255, IntVec3(255, 1, 1)},
                          {256, IntVec3(256, 1, 1)},
                          {257, IntVec3(129, 2, 1)},
                          {65536, IntVec3(256, 256, 1)},
                          {65537, IntVec3(255, 129, 2)},
                          {VolumeBrickAtlasCapacity, IntVec3(256, 256, 256)}};
    for (const Case& test : cases) {
        CHECK(VolumeBrickAtlasSize(test.count) == test.size);
    }

    // 작은 수는 모두, 큰 수는 축이 바뀌는 둘레를 본다.
    const auto check = [](uint32 count) noexcept {
        const IntVec3 size = VolumeBrickAtlasSize(count);
        const uint64 plane = static_cast<uint64>(size.y) * static_cast<uint64>(size.z);
        const uint64 capacity = plane * static_cast<uint64>(size.x);
        return size.x > 0 && size.x <= 256 && size.y > 0 && size.y <= 256 && size.z > 0 &&
               size.z <= 256 && capacity >= count && capacity - count < plane;
    };
    for (uint32 count = 1; count <= 200000; ++count) {
        if (!check(count)) {
            CHECK(check(count));
            break;
        }
    }

    for (uint32 plane = 2; plane <= 256; ++plane) {
        const uint32 full = plane * 65536;
        CHECK((check(full - 1) && check(full) && (plane == 256 || check(full + 1))));
    }
}

// 번호가 자리를 x, y, z 순으로 편 것이면 서로 다른 번호의 자리는 다르다.
TEST(VolumeBrickAtlas_SlotsAreTheirOrder) {
    for (const uint32 count : {1u, 256u, 257u, 65537u, 200000u}) {
        const IntVec3 size = VolumeBrickAtlasSize(count);
        bool isOrdered = true;
        for (uint32 brick = 0; brick < count; ++brick) {
            const IntVec3 slot = VolumeBrickAtlasSlot(size, brick);
            const int32 order = (slot.z * size.y + slot.y) * size.x + slot.x;
            isOrdered = isOrdered && slot.x < size.x && slot.y < size.y && slot.z < size.z &&
                        static_cast<uint32>(order) == brick;
        }

        CHECK(isOrdered);
    }
}

} // namespace rocks::test::volume_brick_atlas_tests_file
