#include "PlumeUvLookupGoldens.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include "../Private/PlumeUvQuadTree.h"
#include "../Private/PlumeUvTriangleSearch.h"

// PU8g3c UV 찾기 기준값
// 시험이다(Docs/Design/Plume/09-DataPorts/09.20.10-Pu8g3EditorTestsDecisions.ko.md "UV"): UE
// quadtree·찾기를 double로 옮긴 Python 기준값(`Tools/PlumeUeGraphImport/port_goldens.py --uv`)과
// 노드 수·원소 수·찾은 삼각형 번호·좌표가 bit 같은지 본다. 메시는 퇴화·NaN 삼각형 뒤의 격자(삼각형
// 번호 — PUD349), 겹친 UV·뿌리 밖 원소, 깊이 상한에 닿는 작은 삼각형 무리다.
namespace engine_plume_uv_lookup_golden_tests_file {

using namespace rocks;
namespace goldens = plume_uv_lookup_goldens;

// 찾지 못하면 그대로 남아야 하는 좌표다.
constexpr double Untouched = 7.0;

float FloatOf(uint32 bits) noexcept {
    return platform::BitCast<float>(bits);
}

Vec2d PointOf(const uint32 (&bits)[2]) noexcept {
    return Vec2d(static_cast<double>(FloatOf(bits[0])), static_cast<double>(FloatOf(bits[1])));
}

// 기준값 메시의 accessor다(float UV를 double로 넓힘 — 메시 정점 읽기와 같음).
struct GoldenUvs {
    const goldens::UvMesh* mesh;

    Vec2d operator()(int32 triangle, int32 corner) const noexcept {
        const usize at = static_cast<usize>(triangle * 3 + corner) * 2;
        return Vec2d(static_cast<double>(FloatOf(mesh->uvs[at])),
                     static_cast<double>(FloatOf(mesh->uvs[at + 1])));
    }
};

// 찾은 결과가 기준값과 같은가다(찾지 못하면 좌표는 그대로).
bool SameResult(int32 found, const Vec3d& bary, int32 triangle,
                const uint64 (&expected)[3]) noexcept {
    if (found != triangle) {
        return false;
    }

    if (triangle == PlumeUvNoTriangle) {
        return bary.x == Untouched && bary.y == Untouched && bary.z == Untouched;
    }

    return platform::BitCast<uint64>(bary.x) == expected[0] &&
           platform::BitCast<uint64>(bary.y) == expected[1] &&
           platform::BitCast<uint64>(bary.z) == expected[2];
}

// 메시마다 quadtree를 만들고 모양이 기준값과 같은지 본다.
void Build(PlumeUvQuadTree& tree, const goldens::UvMesh& mesh) noexcept {
    REQUIRE(PlumeBuildUvQuadTree(tree, mesh.triangleCount, GoldenUvs{&mesh}));
    CHECK(tree.NodeCount() == mesh.nodeCount);
    CHECK(tree.ElementCount() == mesh.elementCount);
}

// 점 찾기: 삼각형 번호와 좌표가 bit 같다.
TEST(EnginePlumeUvLookup_PointGoldens) {
    SystemAllocator allocator;
    for (usize meshIndex = 0; meshIndex < sizeof(goldens::Meshes) / sizeof(goldens::Meshes[0]);
         ++meshIndex) {
        const goldens::UvMesh& mesh = goldens::Meshes[meshIndex];
        PlumeUvQuadTree tree(allocator);
        Build(tree, mesh);
        usize checked = 0;
        for (const goldens::PointCase& item : goldens::PointCases) {
            if (item.mesh != meshIndex) {
                continue;
            }

            Vec3d bary(Untouched, Untouched, Untouched);
            const int32 found = PlumeFindUvTriangleAt(tree, GoldenUvs{&mesh}, PointOf(item.point),
                                                      FloatOf(item.tolerance), bary);
            CHECK(SameResult(found, bary, item.triangle, item.bary));
            ++checked;
        }

        CHECK(checked > 0);
    }
}

// box 찾기: 삼각형 번호와 box 중심 좌표가 bit 같다.
TEST(EnginePlumeUvLookup_BoxGoldens) {
    SystemAllocator allocator;
    for (usize meshIndex = 0; meshIndex < sizeof(goldens::Meshes) / sizeof(goldens::Meshes[0]);
         ++meshIndex) {
        const goldens::UvMesh& mesh = goldens::Meshes[meshIndex];
        PlumeUvQuadTree tree(allocator);
        Build(tree, mesh);
        usize checked = 0;
        for (const goldens::BoxCase& item : goldens::BoxCases) {
            if (item.mesh != meshIndex) {
                continue;
            }

            Vec3d bary(Untouched, Untouched, Untouched);
            const int32 found = PlumeFindUvTriangleIn(
                tree, GoldenUvs{&mesh}, Box2<double>(PointOf(item.min), PointOf(item.max)), bary);
            CHECK(SameResult(found, bary, item.triangle, item.bary));
            ++checked;
        }

        CHECK(checked > 0);
    }
}

} // namespace engine_plume_uv_lookup_golden_tests_file
