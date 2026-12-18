#include <Platform/Memory.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothSolver.h>
#include "../Private/ClothSolverInternal.h"

#include <string.h>

// 천 solver CX6b3 엉킴 풀기 시험이다(Docs/Design/ClothSimulation 12.5.15절): 켜짐, 위상, 선분
// 교차, 교차 찾기·윤곽·색·기울기·적용 golden(numpy float32 독립 모사 — UE
// PBDTriangleMeshCollisions.cpp 원본에서 바로 옮김), collision spring GIA 갈래, LOD offset, 자리,
// 입력 검사, 진행, 할당.
using namespace rocks;
namespace cloth_self_intersection_tests_file {

namespace {

constexpr float IntersectionTestDelta = 1.0f / 60.0f;
// 모사와 같은 자기 충돌 두께·마찰이다(spring 해시 LOD가 후보 차례를 정한다).
constexpr float IntersectionTestThickness = 0.2f;
constexpr float IntersectionTestFriction = 0.5f;
// 적용 golden의 m이다.
constexpr float IntersectionTestApplyMaxDelta = 0.3f;
// LOD offset 시험에서 앞에 두는 다른 입자 수다.
constexpr uint32 IntersectionTestLodOffset = 5;
// 진행 시험의 m이다(frame 값).
constexpr float IntersectionTestProgressMaxDelta = 0.05f;
// 동적 입자의 MaxDistance(닿지 않게 크다)와 고정 입자의 MaxDistance(고정 문턱 아래)다.
constexpr float IntersectionTestFree = 1000.0f;
constexpr float IntersectionTestPinned = 0.0f;
// 경계 경우에서 세로 띠의 첫 정점이다(앞 열둘은 수평 띠).
constexpr usize IntersectionTestBoundaryBandStart = 12;
// 자료 한 칸의 int32 수(쌍·구간·윤곽 최소화 항목 꼭짓점)다.
constexpr usize IntersectionTestPairValence = 10;
constexpr usize IntersectionTestSectionValence = 4;
constexpr usize IntersectionTestContourValence = 5;
// 쌍 칸의 닫힘 상태 자리와 UE EClosedStatus 열림이다.
constexpr usize IntersectionTestPairStatus = 0;
constexpr int32 IntersectionTestOpen = 0;
// collision spring 표지 bit(면 방향 뒤집음·GIA 뒤집음)다.
constexpr uint8 IntersectionTestGiaFlipped = 2;
constexpr const char* IntersectionTestNonManifoldWarning =
    "Cloth self intersections: non-manifold edges found, only the first two faces of each edge "
    "are used.";

bool IntersectionTestSameFloat(float value, uint32 expected) noexcept {
    return platform::BitCast<uint32>(value) == expected;
}

bool IntersectionTestSameVec(const Vec3& value, const uint32* expected) noexcept {
    return IntersectionTestSameFloat(value.x, expected[0]) &&
           IntersectionTestSameFloat(value.y, expected[1]) &&
           IntersectionTestSameFloat(value.z, expected[2]);
}

bool IntersectionTestSameSpan(Span<const Vec3> a, Span<const Vec3> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (platform::BitCast<uint32>(a[i].x) != platform::BitCast<uint32>(b[i].x) ||
            platform::BitCast<uint32>(a[i].y) != platform::BitCast<uint32>(b[i].y) ||
            platform::BitCast<uint32>(a[i].z) != platform::BitCast<uint32>(b[i].z)) {
            return false;
        }
    }

    return true;
}

// 시험 경우의 입력(입자 위치·역질량·LOD sim 삼각형)이다.
struct IntersectionTestCase {
    Span<const Vec3> positions;
    Span<const float> inverseMasses;
    Span<const uint32> triangles;
};

// 독립 모사가 낸 기대값이다. 켜진 묶음만 대조한다.
struct IntersectionTestExpected {
    bool hits = false;
    Span<const uint32> hitEdges;
    Span<const uint32> hitFaces;
    // 교차마다 (s, u, v, n_f)의 bit 여섯이다.
    Span<const uint32> hitBits;
    Span<const int32> pairs;
    Span<const int32> sections;
    Span<const uint32> pairHits;
    Span<const uint8> pairHitFlips;
    // 정점·삼각형마다 (윤곽 bit, 색 bit)다.
    Span<const uint32> vertexColors;
    Span<const uint32> triangleColors;
    bool contours = false;
    Span<const uint32> contourVertices;
    Span<const uint32> gradientBits;
};

// ---- 경우(독립 모사 입력)
const Vec3 IntersectionTestSimplePositions[] = {Vec3(-3.0f, -3.0f, 0.0f),
                                                Vec3(-2.0f, -3.0f, 0.0f),
                                                Vec3(-1.0f, -3.0f, 0.0f),
                                                Vec3(0.0f, -3.0f, 0.0f),
                                                Vec3(1.0f, -3.0f, 0.0f),
                                                Vec3(2.0f, -3.0f, 0.0f),
                                                Vec3(3.0f, -3.0f, 0.0f),
                                                Vec3(-3.0f, -2.0f, 0.0f),
                                                Vec3(-2.0f, -2.0f, 0.0f),
                                                Vec3(-1.0f, -2.0f, 0.0f),
                                                Vec3(0.0f, -2.0f, 0.0f),
                                                Vec3(1.0f, -2.0f, 0.0f),
                                                Vec3(2.0f, -2.0f, 0.0f),
                                                Vec3(3.0f, -2.0f, 0.0f),
                                                Vec3(-3.0f, -1.0f, 0.0f),
                                                Vec3(-2.0f, -1.0f, 0.0f),
                                                Vec3(-1.0f, -1.0f, 0.0f),
                                                Vec3(0.0f, -1.0f, 0.0f),
                                                Vec3(1.0f, -1.0f, 0.0f),
                                                Vec3(2.0f, -1.0f, 0.0f),
                                                Vec3(3.0f, -1.0f, 0.0f),
                                                Vec3(-3.0f, 0.0f, 0.0f),
                                                Vec3(-2.0f, 0.0f, 0.0f),
                                                Vec3(-1.0f, 0.0f, 0.0f),
                                                Vec3(0.0f, 0.0f, 0.0f),
                                                Vec3(1.0f, 0.0f, 0.0f),
                                                Vec3(2.0f, 0.0f, 0.0f),
                                                Vec3(3.0f, 0.0f, 0.0f),
                                                Vec3(-3.0f, 1.0f, 0.0f),
                                                Vec3(-2.0f, 1.0f, 0.0f),
                                                Vec3(-1.0f, 1.0f, 0.0f),
                                                Vec3(0.0f, 1.0f, 0.0f),
                                                Vec3(1.0f, 1.0f, 0.0f),
                                                Vec3(2.0f, 1.0f, 0.0f),
                                                Vec3(3.0f, 1.0f, 0.0f),
                                                Vec3(-3.0f, 2.0f, 0.0f),
                                                Vec3(-2.0f, 2.0f, 0.0f),
                                                Vec3(-1.0f, 2.0f, 0.0f),
                                                Vec3(0.0f, 2.0f, 0.0f),
                                                Vec3(1.0f, 2.0f, 0.0f),
                                                Vec3(2.0f, 2.0f, 0.0f),
                                                Vec3(3.0f, 2.0f, 0.0f),
                                                Vec3(-3.0f, 3.0f, 0.0f),
                                                Vec3(-2.0f, 3.0f, 0.0f),
                                                Vec3(-1.0f, 3.0f, 0.0f),
                                                Vec3(0.0f, 3.0f, 0.0f),
                                                Vec3(1.0f, 3.0f, 0.0f),
                                                Vec3(2.0f, 3.0f, 0.0f),
                                                Vec3(3.0f, 3.0f, 0.0f),
                                                Vec3(-1.87f, -1.73000002f, -0.5f),
                                                Vec3(-0.870000005f, -1.73000002f, -0.5f),
                                                Vec3(0.129999995f, -1.73000002f, -0.5f),
                                                Vec3(1.13f, -1.73000002f, -0.5f),
                                                Vec3(2.13000011f, -1.73000002f, -0.5f),
                                                Vec3(-1.87f, -0.730000019f, -0.5f),
                                                Vec3(-0.870000005f, -0.730000019f, -0.5f),
                                                Vec3(0.129999995f, -0.730000019f, -0.5f),
                                                Vec3(1.13f, -0.730000019f, -0.5f),
                                                Vec3(2.13000011f, -0.730000019f, -0.5f),
                                                Vec3(-1.87f, 0.270000011f, -0.5f),
                                                Vec3(-0.870000005f, 0.270000011f, -0.5f),
                                                Vec3(0.129999995f, 0.270000011f, 0.600000024f),
                                                Vec3(1.13f, 0.270000011f, -0.5f),
                                                Vec3(2.13000011f, 0.270000011f, -0.5f),
                                                Vec3(-1.87f, 1.26999998f, -0.5f),
                                                Vec3(-0.870000005f, 1.26999998f, -0.5f),
                                                Vec3(0.129999995f, 1.26999998f, -0.5f),
                                                Vec3(1.13f, 1.26999998f, -0.5f),
                                                Vec3(2.13000011f, 1.26999998f, -0.5f),
                                                Vec3(-1.87f, 2.26999998f, -0.5f),
                                                Vec3(-0.870000005f, 2.26999998f, -0.5f),
                                                Vec3(0.129999995f, 2.26999998f, -0.5f),
                                                Vec3(1.13f, 2.26999998f, -0.5f),
                                                Vec3(2.13000011f, 2.26999998f, -0.5f)};
const float IntersectionTestSimpleInverseMasses[] = {
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestSimpleTriangles[] = {
    0u,  1u,  7u,  7u,  1u,  8u,  1u,  2u,  8u,  8u,  2u,  9u,  2u,  3u,  9u,  9u,  3u,  10u, 3u,
    4u,  10u, 10u, 4u,  11u, 4u,  5u,  11u, 11u, 5u,  12u, 5u,  6u,  12u, 12u, 6u,  13u, 7u,  8u,
    14u, 14u, 8u,  15u, 8u,  9u,  15u, 15u, 9u,  16u, 9u,  10u, 16u, 16u, 10u, 17u, 10u, 11u, 17u,
    17u, 11u, 18u, 11u, 12u, 18u, 18u, 12u, 19u, 12u, 13u, 19u, 19u, 13u, 20u, 14u, 15u, 21u, 21u,
    15u, 22u, 15u, 16u, 22u, 22u, 16u, 23u, 16u, 17u, 23u, 23u, 17u, 24u, 17u, 18u, 24u, 24u, 18u,
    25u, 18u, 19u, 25u, 25u, 19u, 26u, 19u, 20u, 26u, 26u, 20u, 27u, 21u, 22u, 28u, 28u, 22u, 29u,
    22u, 23u, 29u, 29u, 23u, 30u, 23u, 24u, 30u, 30u, 24u, 31u, 24u, 25u, 31u, 31u, 25u, 32u, 25u,
    26u, 32u, 32u, 26u, 33u, 26u, 27u, 33u, 33u, 27u, 34u, 28u, 29u, 35u, 35u, 29u, 36u, 29u, 30u,
    36u, 36u, 30u, 37u, 30u, 31u, 37u, 37u, 31u, 38u, 31u, 32u, 38u, 38u, 32u, 39u, 32u, 33u, 39u,
    39u, 33u, 40u, 33u, 34u, 40u, 40u, 34u, 41u, 35u, 36u, 42u, 42u, 36u, 43u, 36u, 37u, 43u, 43u,
    37u, 44u, 37u, 38u, 44u, 44u, 38u, 45u, 38u, 39u, 45u, 45u, 39u, 46u, 39u, 40u, 46u, 46u, 40u,
    47u, 40u, 41u, 47u, 47u, 41u, 48u, 49u, 50u, 54u, 54u, 50u, 55u, 50u, 51u, 55u, 55u, 51u, 56u,
    51u, 52u, 56u, 56u, 52u, 57u, 52u, 53u, 57u, 57u, 53u, 58u, 54u, 55u, 59u, 59u, 55u, 60u, 55u,
    56u, 60u, 60u, 56u, 61u, 56u, 57u, 61u, 61u, 57u, 62u, 57u, 58u, 62u, 62u, 58u, 63u, 59u, 60u,
    64u, 64u, 60u, 65u, 60u, 61u, 65u, 65u, 61u, 66u, 61u, 62u, 66u, 66u, 62u, 67u, 62u, 63u, 67u,
    67u, 63u, 68u, 64u, 65u, 69u, 69u, 65u, 70u, 65u, 66u, 70u, 70u, 66u, 71u, 66u, 67u, 71u, 71u,
    67u, 72u, 67u, 68u, 72u, 72u, 68u, 73u};
const Vec3 IntersectionTestBoundaryPositions[] = {Vec3(0.0f, 0.0f, 0.0f),
                                                  Vec3(1.0f, 0.0f, 0.0f),
                                                  Vec3(2.0f, 0.0f, 0.0f),
                                                  Vec3(3.0f, 0.0f, 0.0f),
                                                  Vec3(4.0f, 0.0f, 0.0f),
                                                  Vec3(5.0f, 0.0f, 0.0f),
                                                  Vec3(0.0f, 1.0f, 0.0f),
                                                  Vec3(1.0f, 1.0f, 0.0f),
                                                  Vec3(2.0f, 1.0f, 0.0f),
                                                  Vec3(3.0f, 1.0f, 0.0f),
                                                  Vec3(4.0f, 1.0f, 0.0f),
                                                  Vec3(5.0f, 1.0f, 0.0f),
                                                  Vec3(1.54649997f, -0.699999988f, -0.649999976f),
                                                  Vec3(1.58099997f, 0.449999988f, -0.649999976f),
                                                  Vec3(1.62150002f, 1.79999995f, -0.649999976f),
                                                  Vec3(1.61399996f, -0.699999988f, 0.699999988f),
                                                  Vec3(1.64849997f, 0.449999988f, 0.699999988f),
                                                  Vec3(1.68900001f, 1.79999995f, 0.699999988f)};
const float IntersectionTestBoundaryInverseMasses[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                                       1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                                       1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestBoundaryTriangles[] = {
    0u, 1u,  6u,  6u,  1u,  7u,  1u,  2u,  7u,  7u,  2u,  8u,  2u,  3u,
    8u, 8u,  3u,  9u,  3u,  4u,  9u,  9u,  4u,  10u, 4u,  5u,  10u, 10u,
    5u, 11u, 12u, 13u, 15u, 15u, 13u, 16u, 13u, 14u, 16u, 16u, 14u, 17u};
const Vec3 IntersectionTestBoundaryEqualPositions[] = {
    Vec3(0.0f, 0.0f, 0.0f),
    Vec3(1.0f, 0.0f, 0.0f),
    Vec3(2.0f, 0.0f, 0.0f),
    Vec3(3.0f, 0.0f, 0.0f),
    Vec3(4.0f, 0.0f, 0.0f),
    Vec3(5.0f, 0.0f, 0.0f),
    Vec3(0.0f, 1.0f, 0.0f),
    Vec3(1.0f, 1.0f, 0.0f),
    Vec3(2.0f, 1.0f, 0.0f),
    Vec3(3.0f, 1.0f, 0.0f),
    Vec3(4.0f, 1.0f, 0.0f),
    Vec3(5.0f, 1.0f, 0.0f),
    Vec3(2.44650006f, -0.699999988f, -0.649999976f),
    Vec3(2.48099995f, 0.449999988f, -0.649999976f),
    Vec3(2.52149987f, 1.79999995f, -0.649999976f),
    Vec3(2.51400018f, -0.699999988f, 0.699999988f),
    Vec3(2.54850006f, 0.449999988f, 0.699999988f),
    Vec3(2.58899999f, 1.79999995f, 0.699999988f)};
const float IntersectionTestBoundaryEqualInverseMasses[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                                            1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                                            1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestBoundaryEqualTriangles[] = {
    0u, 1u,  6u,  6u,  1u,  7u,  1u,  2u,  7u,  7u,  2u,  8u,  2u,  3u,
    8u, 8u,  3u,  9u,  3u,  4u,  9u,  9u,  4u,  10u, 4u,  5u,  10u, 10u,
    5u, 11u, 12u, 13u, 15u, 15u, 13u, 16u, 13u, 14u, 16u, 16u, 14u, 17u};
const Vec3 IntersectionTestLoopPositions[] = {Vec3(0.0f, 0.0f, 0.0f),
                                              Vec3(1.0f, -1.0f, 0.0f),
                                              Vec3(2.0f, 0.0f, 0.0f),
                                              Vec3(1.0f, 1.0f, 0.0f),
                                              Vec3(1.20000005f, 0.100000001f, -1.0f),
                                              Vec3(1.0f, -0.100000001f, 1.0f)};
const float IntersectionTestLoopInverseMasses[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestLoopTriangles[] = {0u, 1u, 3u, 1u, 2u, 3u, 0u, 4u, 5u, 4u, 2u, 5u};
const Vec3 IntersectionTestOpenPositions[] = {Vec3(0.0f, 0.0f, 0.0f),
                                              Vec3(1.0f, -1.0f, 0.0f),
                                              Vec3(2.0f, 0.0f, 0.0f),
                                              Vec3(1.0f, 1.0f, 0.0f),
                                              Vec3(1.20000005f, 0.100000001f, -1.0f),
                                              Vec3(1.0f, -0.100000001f, 1.0f)};
const float IntersectionTestOpenInverseMasses[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestOpenTriangles[] = {0u, 1u, 3u, 1u, 2u, 3u, 0u, 4u, 5u};
const Vec3 IntersectionTestOctahedronPositions[] = {
    Vec3(-5.0f, -5.0f, 0.0f),
    Vec3(10.0f, -5.0f, 0.0f),
    Vec3(-5.0f, 10.0f, 0.0f),
    Vec3(0.300000012f, 0.200000003f, 1.0f),
    Vec3(0.300000012f, 0.200000003f, -1.0f),
    Vec3(1.29999995f, 0.200000003f, 0.300000012f),
    Vec3(0.300000012f, 1.20000005f, 0.300000012f),
    Vec3(-0.699999988f, 0.200000003f, -0.300000012f),
    Vec3(0.300000012f, -0.800000012f, -0.300000012f)};
const float IntersectionTestOctahedronInverseMasses[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                                         1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestOctahedronTriangles[] = {0u, 1u, 2u, 3u, 5u, 6u, 4u, 6u, 5u,
                                                      3u, 6u, 7u, 4u, 7u, 6u, 3u, 7u, 8u,
                                                      4u, 8u, 7u, 3u, 8u, 5u, 4u, 5u, 8u};
const Vec3 IntersectionTestBumpsPositions[] = {Vec3(-5.0f, -5.0f, 0.0f),
                                               Vec3(40.0f, -5.0f, 0.0f),
                                               Vec3(-5.0f, 40.0f, 0.0f),
                                               Vec3(0.109999999f, 0.230000004f, -0.5f),
                                               Vec3(1.11000001f, 0.230000004f, -0.5f),
                                               Vec3(2.1099999f, 0.230000004f, -0.5f),
                                               Vec3(3.1099999f, 0.230000004f, -0.5f),
                                               Vec3(4.11000013f, 0.230000004f, -0.5f),
                                               Vec3(5.11000013f, 0.230000004f, -0.5f),
                                               Vec3(6.11000013f, 0.230000004f, -0.5f),
                                               Vec3(7.11000013f, 0.230000004f, -0.5f),
                                               Vec3(8.10999966f, 0.230000004f, -0.5f),
                                               Vec3(9.10999966f, 0.230000004f, -0.5f),
                                               Vec3(10.1099997f, 0.230000004f, -0.5f),
                                               Vec3(11.1099997f, 0.230000004f, -0.5f),
                                               Vec3(12.1099997f, 0.230000004f, -0.5f),
                                               Vec3(13.1099997f, 0.230000004f, -0.5f),
                                               Vec3(14.1099997f, 0.230000004f, -0.5f),
                                               Vec3(0.109999999f, 1.23000002f, -0.5f),
                                               Vec3(1.11000001f, 1.23000002f, -0.5f),
                                               Vec3(2.1099999f, 1.23000002f, -0.5f),
                                               Vec3(3.1099999f, 1.23000002f, -0.5f),
                                               Vec3(4.11000013f, 1.23000002f, -0.5f),
                                               Vec3(5.11000013f, 1.23000002f, -0.5f),
                                               Vec3(6.11000013f, 1.23000002f, -0.5f),
                                               Vec3(7.11000013f, 1.23000002f, -0.5f),
                                               Vec3(8.10999966f, 1.23000002f, -0.5f),
                                               Vec3(9.10999966f, 1.23000002f, -0.5f),
                                               Vec3(10.1099997f, 1.23000002f, -0.5f),
                                               Vec3(11.1099997f, 1.23000002f, -0.5f),
                                               Vec3(12.1099997f, 1.23000002f, -0.5f),
                                               Vec3(13.1099997f, 1.23000002f, -0.5f),
                                               Vec3(14.1099997f, 1.23000002f, -0.5f),
                                               Vec3(0.109999999f, 2.23000002f, -0.5f),
                                               Vec3(1.11000001f, 2.23000002f, -0.5f),
                                               Vec3(2.1099999f, 2.23000002f, 0.5f),
                                               Vec3(3.1099999f, 2.23000002f, -0.5f),
                                               Vec3(4.11000013f, 2.23000002f, 0.5f),
                                               Vec3(5.11000013f, 2.23000002f, -0.5f),
                                               Vec3(6.11000013f, 2.23000002f, 0.5f),
                                               Vec3(7.11000013f, 2.23000002f, -0.5f),
                                               Vec3(8.10999966f, 2.23000002f, 0.5f),
                                               Vec3(9.10999966f, 2.23000002f, -0.5f),
                                               Vec3(10.1099997f, 2.23000002f, 0.5f),
                                               Vec3(11.1099997f, 2.23000002f, -0.5f),
                                               Vec3(12.1099997f, 2.23000002f, 0.5f),
                                               Vec3(13.1099997f, 2.23000002f, -0.5f),
                                               Vec3(14.1099997f, 2.23000002f, -0.5f),
                                               Vec3(0.109999999f, 3.23000002f, -0.5f),
                                               Vec3(1.11000001f, 3.23000002f, -0.5f),
                                               Vec3(2.1099999f, 3.23000002f, -0.5f),
                                               Vec3(3.1099999f, 3.23000002f, -0.5f),
                                               Vec3(4.11000013f, 3.23000002f, -0.5f),
                                               Vec3(5.11000013f, 3.23000002f, -0.5f),
                                               Vec3(6.11000013f, 3.23000002f, -0.5f),
                                               Vec3(7.11000013f, 3.23000002f, -0.5f),
                                               Vec3(8.10999966f, 3.23000002f, -0.5f),
                                               Vec3(9.10999966f, 3.23000002f, -0.5f),
                                               Vec3(10.1099997f, 3.23000002f, -0.5f),
                                               Vec3(11.1099997f, 3.23000002f, -0.5f),
                                               Vec3(12.1099997f, 3.23000002f, -0.5f),
                                               Vec3(13.1099997f, 3.23000002f, -0.5f),
                                               Vec3(14.1099997f, 3.23000002f, -0.5f),
                                               Vec3(0.109999999f, 4.23000002f, -0.5f),
                                               Vec3(1.11000001f, 4.23000002f, -0.5f),
                                               Vec3(2.1099999f, 4.23000002f, 0.5f),
                                               Vec3(3.1099999f, 4.23000002f, -0.5f),
                                               Vec3(4.11000013f, 4.23000002f, 0.5f),
                                               Vec3(5.11000013f, 4.23000002f, -0.5f),
                                               Vec3(6.11000013f, 4.23000002f, 0.5f),
                                               Vec3(7.11000013f, 4.23000002f, -0.5f),
                                               Vec3(8.10999966f, 4.23000002f, 0.5f),
                                               Vec3(9.10999966f, 4.23000002f, -0.5f),
                                               Vec3(10.1099997f, 4.23000002f, 0.5f),
                                               Vec3(11.1099997f, 4.23000002f, -0.5f),
                                               Vec3(12.1099997f, 4.23000002f, 0.5f),
                                               Vec3(13.1099997f, 4.23000002f, -0.5f),
                                               Vec3(14.1099997f, 4.23000002f, -0.5f),
                                               Vec3(0.109999999f, 5.23000002f, -0.5f),
                                               Vec3(1.11000001f, 5.23000002f, -0.5f),
                                               Vec3(2.1099999f, 5.23000002f, -0.5f),
                                               Vec3(3.1099999f, 5.23000002f, -0.5f),
                                               Vec3(4.11000013f, 5.23000002f, -0.5f),
                                               Vec3(5.11000013f, 5.23000002f, -0.5f),
                                               Vec3(6.11000013f, 5.23000002f, -0.5f),
                                               Vec3(7.11000013f, 5.23000002f, -0.5f),
                                               Vec3(8.10999966f, 5.23000002f, -0.5f),
                                               Vec3(9.10999966f, 5.23000002f, -0.5f),
                                               Vec3(10.1099997f, 5.23000002f, -0.5f),
                                               Vec3(11.1099997f, 5.23000002f, -0.5f),
                                               Vec3(12.1099997f, 5.23000002f, -0.5f),
                                               Vec3(13.1099997f, 5.23000002f, -0.5f),
                                               Vec3(14.1099997f, 5.23000002f, -0.5f),
                                               Vec3(0.109999999f, 6.23000002f, -0.5f),
                                               Vec3(1.11000001f, 6.23000002f, -0.5f),
                                               Vec3(2.1099999f, 6.23000002f, 0.5f),
                                               Vec3(3.1099999f, 6.23000002f, -0.5f),
                                               Vec3(4.11000013f, 6.23000002f, 0.5f),
                                               Vec3(5.11000013f, 6.23000002f, -0.5f),
                                               Vec3(6.11000013f, 6.23000002f, 0.5f),
                                               Vec3(7.11000013f, 6.23000002f, -0.5f),
                                               Vec3(8.10999966f, 6.23000002f, 0.5f),
                                               Vec3(9.10999966f, 6.23000002f, -0.5f),
                                               Vec3(10.1099997f, 6.23000002f, 0.5f),
                                               Vec3(11.1099997f, 6.23000002f, -0.5f),
                                               Vec3(12.1099997f, 6.23000002f, 0.5f),
                                               Vec3(13.1099997f, 6.23000002f, -0.5f),
                                               Vec3(14.1099997f, 6.23000002f, -0.5f),
                                               Vec3(0.109999999f, 7.23000002f, -0.5f),
                                               Vec3(1.11000001f, 7.23000002f, -0.5f),
                                               Vec3(2.1099999f, 7.23000002f, -0.5f),
                                               Vec3(3.1099999f, 7.23000002f, -0.5f),
                                               Vec3(4.11000013f, 7.23000002f, -0.5f),
                                               Vec3(5.11000013f, 7.23000002f, -0.5f),
                                               Vec3(6.11000013f, 7.23000002f, -0.5f),
                                               Vec3(7.11000013f, 7.23000002f, -0.5f),
                                               Vec3(8.10999966f, 7.23000002f, -0.5f),
                                               Vec3(9.10999966f, 7.23000002f, -0.5f),
                                               Vec3(10.1099997f, 7.23000002f, -0.5f),
                                               Vec3(11.1099997f, 7.23000002f, -0.5f),
                                               Vec3(12.1099997f, 7.23000002f, -0.5f),
                                               Vec3(13.1099997f, 7.23000002f, -0.5f),
                                               Vec3(14.1099997f, 7.23000002f, -0.5f),
                                               Vec3(0.109999999f, 8.22999954f, -0.5f),
                                               Vec3(1.11000001f, 8.22999954f, -0.5f),
                                               Vec3(2.1099999f, 8.22999954f, 0.5f),
                                               Vec3(3.1099999f, 8.22999954f, -0.5f),
                                               Vec3(4.11000013f, 8.22999954f, 0.5f),
                                               Vec3(5.11000013f, 8.22999954f, -0.5f),
                                               Vec3(6.11000013f, 8.22999954f, 0.5f),
                                               Vec3(7.11000013f, 8.22999954f, -0.5f),
                                               Vec3(8.10999966f, 8.22999954f, 0.5f),
                                               Vec3(9.10999966f, 8.22999954f, -0.5f),
                                               Vec3(10.1099997f, 8.22999954f, 0.5f),
                                               Vec3(11.1099997f, 8.22999954f, -0.5f),
                                               Vec3(12.1099997f, 8.22999954f, 0.5f),
                                               Vec3(13.1099997f, 8.22999954f, -0.5f),
                                               Vec3(14.1099997f, 8.22999954f, -0.5f),
                                               Vec3(0.109999999f, 9.22999954f, -0.5f),
                                               Vec3(1.11000001f, 9.22999954f, -0.5f),
                                               Vec3(2.1099999f, 9.22999954f, -0.5f),
                                               Vec3(3.1099999f, 9.22999954f, -0.5f),
                                               Vec3(4.11000013f, 9.22999954f, -0.5f),
                                               Vec3(5.11000013f, 9.22999954f, -0.5f),
                                               Vec3(6.11000013f, 9.22999954f, -0.5f),
                                               Vec3(7.11000013f, 9.22999954f, -0.5f),
                                               Vec3(8.10999966f, 9.22999954f, -0.5f),
                                               Vec3(9.10999966f, 9.22999954f, -0.5f),
                                               Vec3(10.1099997f, 9.22999954f, -0.5f),
                                               Vec3(11.1099997f, 9.22999954f, -0.5f),
                                               Vec3(12.1099997f, 9.22999954f, -0.5f),
                                               Vec3(13.1099997f, 9.22999954f, -0.5f),
                                               Vec3(14.1099997f, 9.22999954f, -0.5f),
                                               Vec3(0.109999999f, 10.2299995f, -0.5f),
                                               Vec3(1.11000001f, 10.2299995f, -0.5f),
                                               Vec3(2.1099999f, 10.2299995f, 0.5f),
                                               Vec3(3.1099999f, 10.2299995f, -0.5f),
                                               Vec3(4.11000013f, 10.2299995f, 0.5f),
                                               Vec3(5.11000013f, 10.2299995f, -0.5f),
                                               Vec3(6.11000013f, 10.2299995f, 0.5f),
                                               Vec3(7.11000013f, 10.2299995f, -0.5f),
                                               Vec3(8.10999966f, 10.2299995f, 0.5f),
                                               Vec3(9.10999966f, 10.2299995f, -0.5f),
                                               Vec3(10.1099997f, 10.2299995f, 0.5f),
                                               Vec3(11.1099997f, 10.2299995f, -0.5f),
                                               Vec3(12.1099997f, 10.2299995f, 0.5f),
                                               Vec3(13.1099997f, 10.2299995f, -0.5f),
                                               Vec3(14.1099997f, 10.2299995f, -0.5f),
                                               Vec3(0.109999999f, 11.2299995f, -0.5f),
                                               Vec3(1.11000001f, 11.2299995f, -0.5f),
                                               Vec3(2.1099999f, 11.2299995f, -0.5f),
                                               Vec3(3.1099999f, 11.2299995f, -0.5f),
                                               Vec3(4.11000013f, 11.2299995f, -0.5f),
                                               Vec3(5.11000013f, 11.2299995f, -0.5f),
                                               Vec3(6.11000013f, 11.2299995f, -0.5f),
                                               Vec3(7.11000013f, 11.2299995f, -0.5f),
                                               Vec3(8.10999966f, 11.2299995f, -0.5f),
                                               Vec3(9.10999966f, 11.2299995f, -0.5f),
                                               Vec3(10.1099997f, 11.2299995f, -0.5f),
                                               Vec3(11.1099997f, 11.2299995f, -0.5f),
                                               Vec3(12.1099997f, 11.2299995f, -0.5f),
                                               Vec3(13.1099997f, 11.2299995f, -0.5f),
                                               Vec3(14.1099997f, 11.2299995f, -0.5f),
                                               Vec3(0.109999999f, 12.2299995f, -0.5f),
                                               Vec3(1.11000001f, 12.2299995f, -0.5f),
                                               Vec3(2.1099999f, 12.2299995f, 0.5f),
                                               Vec3(3.1099999f, 12.2299995f, -0.5f),
                                               Vec3(4.11000013f, 12.2299995f, 0.5f),
                                               Vec3(5.11000013f, 12.2299995f, -0.5f),
                                               Vec3(6.11000013f, 12.2299995f, 0.5f),
                                               Vec3(7.11000013f, 12.2299995f, -0.5f),
                                               Vec3(8.10999966f, 12.2299995f, 0.5f),
                                               Vec3(9.10999966f, 12.2299995f, -0.5f),
                                               Vec3(10.1099997f, 12.2299995f, 0.5f),
                                               Vec3(11.1099997f, 12.2299995f, -0.5f),
                                               Vec3(12.1099997f, 12.2299995f, 0.5f),
                                               Vec3(13.1099997f, 12.2299995f, -0.5f),
                                               Vec3(14.1099997f, 12.2299995f, -0.5f),
                                               Vec3(0.109999999f, 13.2299995f, -0.5f),
                                               Vec3(1.11000001f, 13.2299995f, -0.5f),
                                               Vec3(2.1099999f, 13.2299995f, -0.5f),
                                               Vec3(3.1099999f, 13.2299995f, -0.5f),
                                               Vec3(4.11000013f, 13.2299995f, -0.5f),
                                               Vec3(5.11000013f, 13.2299995f, -0.5f),
                                               Vec3(6.11000013f, 13.2299995f, -0.5f),
                                               Vec3(7.11000013f, 13.2299995f, -0.5f),
                                               Vec3(8.10999966f, 13.2299995f, -0.5f),
                                               Vec3(9.10999966f, 13.2299995f, -0.5f),
                                               Vec3(10.1099997f, 13.2299995f, -0.5f),
                                               Vec3(11.1099997f, 13.2299995f, -0.5f),
                                               Vec3(12.1099997f, 13.2299995f, -0.5f),
                                               Vec3(13.1099997f, 13.2299995f, -0.5f),
                                               Vec3(14.1099997f, 13.2299995f, -0.5f),
                                               Vec3(0.109999999f, 14.2299995f, -0.5f),
                                               Vec3(1.11000001f, 14.2299995f, -0.5f),
                                               Vec3(2.1099999f, 14.2299995f, -0.5f),
                                               Vec3(3.1099999f, 14.2299995f, -0.5f),
                                               Vec3(4.11000013f, 14.2299995f, -0.5f),
                                               Vec3(5.11000013f, 14.2299995f, -0.5f),
                                               Vec3(6.11000013f, 14.2299995f, -0.5f),
                                               Vec3(7.11000013f, 14.2299995f, -0.5f),
                                               Vec3(8.10999966f, 14.2299995f, -0.5f),
                                               Vec3(9.10999966f, 14.2299995f, -0.5f),
                                               Vec3(10.1099997f, 14.2299995f, -0.5f),
                                               Vec3(11.1099997f, 14.2299995f, -0.5f),
                                               Vec3(12.1099997f, 14.2299995f, -0.5f),
                                               Vec3(13.1099997f, 14.2299995f, -0.5f),
                                               Vec3(14.1099997f, 14.2299995f, -0.5f)};
const float IntersectionTestBumpsInverseMasses[] = {
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestBumpsTriangles[] = {
    0u,   1u,   2u,   3u,   4u,   18u,  18u,  4u,   19u,  4u,   5u,   19u,  19u,  5u,   20u,  5u,
    6u,   20u,  20u,  6u,   21u,  6u,   7u,   21u,  21u,  7u,   22u,  7u,   8u,   22u,  22u,  8u,
    23u,  8u,   9u,   23u,  23u,  9u,   24u,  9u,   10u,  24u,  24u,  10u,  25u,  10u,  11u,  25u,
    25u,  11u,  26u,  11u,  12u,  26u,  26u,  12u,  27u,  12u,  13u,  27u,  27u,  13u,  28u,  13u,
    14u,  28u,  28u,  14u,  29u,  14u,  15u,  29u,  29u,  15u,  30u,  15u,  16u,  30u,  30u,  16u,
    31u,  16u,  17u,  31u,  31u,  17u,  32u,  18u,  19u,  33u,  33u,  19u,  34u,  19u,  20u,  34u,
    34u,  20u,  35u,  20u,  21u,  35u,  35u,  21u,  36u,  21u,  22u,  36u,  36u,  22u,  37u,  22u,
    23u,  37u,  37u,  23u,  38u,  23u,  24u,  38u,  38u,  24u,  39u,  24u,  25u,  39u,  39u,  25u,
    40u,  25u,  26u,  40u,  40u,  26u,  41u,  26u,  27u,  41u,  41u,  27u,  42u,  27u,  28u,  42u,
    42u,  28u,  43u,  28u,  29u,  43u,  43u,  29u,  44u,  29u,  30u,  44u,  44u,  30u,  45u,  30u,
    31u,  45u,  45u,  31u,  46u,  31u,  32u,  46u,  46u,  32u,  47u,  33u,  34u,  48u,  48u,  34u,
    49u,  34u,  35u,  49u,  49u,  35u,  50u,  35u,  36u,  50u,  50u,  36u,  51u,  36u,  37u,  51u,
    51u,  37u,  52u,  37u,  38u,  52u,  52u,  38u,  53u,  38u,  39u,  53u,  53u,  39u,  54u,  39u,
    40u,  54u,  54u,  40u,  55u,  40u,  41u,  55u,  55u,  41u,  56u,  41u,  42u,  56u,  56u,  42u,
    57u,  42u,  43u,  57u,  57u,  43u,  58u,  43u,  44u,  58u,  58u,  44u,  59u,  44u,  45u,  59u,
    59u,  45u,  60u,  45u,  46u,  60u,  60u,  46u,  61u,  46u,  47u,  61u,  61u,  47u,  62u,  48u,
    49u,  63u,  63u,  49u,  64u,  49u,  50u,  64u,  64u,  50u,  65u,  50u,  51u,  65u,  65u,  51u,
    66u,  51u,  52u,  66u,  66u,  52u,  67u,  52u,  53u,  67u,  67u,  53u,  68u,  53u,  54u,  68u,
    68u,  54u,  69u,  54u,  55u,  69u,  69u,  55u,  70u,  55u,  56u,  70u,  70u,  56u,  71u,  56u,
    57u,  71u,  71u,  57u,  72u,  57u,  58u,  72u,  72u,  58u,  73u,  58u,  59u,  73u,  73u,  59u,
    74u,  59u,  60u,  74u,  74u,  60u,  75u,  60u,  61u,  75u,  75u,  61u,  76u,  61u,  62u,  76u,
    76u,  62u,  77u,  63u,  64u,  78u,  78u,  64u,  79u,  64u,  65u,  79u,  79u,  65u,  80u,  65u,
    66u,  80u,  80u,  66u,  81u,  66u,  67u,  81u,  81u,  67u,  82u,  67u,  68u,  82u,  82u,  68u,
    83u,  68u,  69u,  83u,  83u,  69u,  84u,  69u,  70u,  84u,  84u,  70u,  85u,  70u,  71u,  85u,
    85u,  71u,  86u,  71u,  72u,  86u,  86u,  72u,  87u,  72u,  73u,  87u,  87u,  73u,  88u,  73u,
    74u,  88u,  88u,  74u,  89u,  74u,  75u,  89u,  89u,  75u,  90u,  75u,  76u,  90u,  90u,  76u,
    91u,  76u,  77u,  91u,  91u,  77u,  92u,  78u,  79u,  93u,  93u,  79u,  94u,  79u,  80u,  94u,
    94u,  80u,  95u,  80u,  81u,  95u,  95u,  81u,  96u,  81u,  82u,  96u,  96u,  82u,  97u,  82u,
    83u,  97u,  97u,  83u,  98u,  83u,  84u,  98u,  98u,  84u,  99u,  84u,  85u,  99u,  99u,  85u,
    100u, 85u,  86u,  100u, 100u, 86u,  101u, 86u,  87u,  101u, 101u, 87u,  102u, 87u,  88u,  102u,
    102u, 88u,  103u, 88u,  89u,  103u, 103u, 89u,  104u, 89u,  90u,  104u, 104u, 90u,  105u, 90u,
    91u,  105u, 105u, 91u,  106u, 91u,  92u,  106u, 106u, 92u,  107u, 93u,  94u,  108u, 108u, 94u,
    109u, 94u,  95u,  109u, 109u, 95u,  110u, 95u,  96u,  110u, 110u, 96u,  111u, 96u,  97u,  111u,
    111u, 97u,  112u, 97u,  98u,  112u, 112u, 98u,  113u, 98u,  99u,  113u, 113u, 99u,  114u, 99u,
    100u, 114u, 114u, 100u, 115u, 100u, 101u, 115u, 115u, 101u, 116u, 101u, 102u, 116u, 116u, 102u,
    117u, 102u, 103u, 117u, 117u, 103u, 118u, 103u, 104u, 118u, 118u, 104u, 119u, 104u, 105u, 119u,
    119u, 105u, 120u, 105u, 106u, 120u, 120u, 106u, 121u, 106u, 107u, 121u, 121u, 107u, 122u, 108u,
    109u, 123u, 123u, 109u, 124u, 109u, 110u, 124u, 124u, 110u, 125u, 110u, 111u, 125u, 125u, 111u,
    126u, 111u, 112u, 126u, 126u, 112u, 127u, 112u, 113u, 127u, 127u, 113u, 128u, 113u, 114u, 128u,
    128u, 114u, 129u, 114u, 115u, 129u, 129u, 115u, 130u, 115u, 116u, 130u, 130u, 116u, 131u, 116u,
    117u, 131u, 131u, 117u, 132u, 117u, 118u, 132u, 132u, 118u, 133u, 118u, 119u, 133u, 133u, 119u,
    134u, 119u, 120u, 134u, 134u, 120u, 135u, 120u, 121u, 135u, 135u, 121u, 136u, 121u, 122u, 136u,
    136u, 122u, 137u, 123u, 124u, 138u, 138u, 124u, 139u, 124u, 125u, 139u, 139u, 125u, 140u, 125u,
    126u, 140u, 140u, 126u, 141u, 126u, 127u, 141u, 141u, 127u, 142u, 127u, 128u, 142u, 142u, 128u,
    143u, 128u, 129u, 143u, 143u, 129u, 144u, 129u, 130u, 144u, 144u, 130u, 145u, 130u, 131u, 145u,
    145u, 131u, 146u, 131u, 132u, 146u, 146u, 132u, 147u, 132u, 133u, 147u, 147u, 133u, 148u, 133u,
    134u, 148u, 148u, 134u, 149u, 134u, 135u, 149u, 149u, 135u, 150u, 135u, 136u, 150u, 150u, 136u,
    151u, 136u, 137u, 151u, 151u, 137u, 152u, 138u, 139u, 153u, 153u, 139u, 154u, 139u, 140u, 154u,
    154u, 140u, 155u, 140u, 141u, 155u, 155u, 141u, 156u, 141u, 142u, 156u, 156u, 142u, 157u, 142u,
    143u, 157u, 157u, 143u, 158u, 143u, 144u, 158u, 158u, 144u, 159u, 144u, 145u, 159u, 159u, 145u,
    160u, 145u, 146u, 160u, 160u, 146u, 161u, 146u, 147u, 161u, 161u, 147u, 162u, 147u, 148u, 162u,
    162u, 148u, 163u, 148u, 149u, 163u, 163u, 149u, 164u, 149u, 150u, 164u, 164u, 150u, 165u, 150u,
    151u, 165u, 165u, 151u, 166u, 151u, 152u, 166u, 166u, 152u, 167u, 153u, 154u, 168u, 168u, 154u,
    169u, 154u, 155u, 169u, 169u, 155u, 170u, 155u, 156u, 170u, 170u, 156u, 171u, 156u, 157u, 171u,
    171u, 157u, 172u, 157u, 158u, 172u, 172u, 158u, 173u, 158u, 159u, 173u, 173u, 159u, 174u, 159u,
    160u, 174u, 174u, 160u, 175u, 160u, 161u, 175u, 175u, 161u, 176u, 161u, 162u, 176u, 176u, 162u,
    177u, 162u, 163u, 177u, 177u, 163u, 178u, 163u, 164u, 178u, 178u, 164u, 179u, 164u, 165u, 179u,
    179u, 165u, 180u, 165u, 166u, 180u, 180u, 166u, 181u, 166u, 167u, 181u, 181u, 167u, 182u, 168u,
    169u, 183u, 183u, 169u, 184u, 169u, 170u, 184u, 184u, 170u, 185u, 170u, 171u, 185u, 185u, 171u,
    186u, 171u, 172u, 186u, 186u, 172u, 187u, 172u, 173u, 187u, 187u, 173u, 188u, 173u, 174u, 188u,
    188u, 174u, 189u, 174u, 175u, 189u, 189u, 175u, 190u, 175u, 176u, 190u, 190u, 176u, 191u, 176u,
    177u, 191u, 191u, 177u, 192u, 177u, 178u, 192u, 192u, 178u, 193u, 178u, 179u, 193u, 193u, 179u,
    194u, 179u, 180u, 194u, 194u, 180u, 195u, 180u, 181u, 195u, 195u, 181u, 196u, 181u, 182u, 196u,
    196u, 182u, 197u, 183u, 184u, 198u, 198u, 184u, 199u, 184u, 185u, 199u, 199u, 185u, 200u, 185u,
    186u, 200u, 200u, 186u, 201u, 186u, 187u, 201u, 201u, 187u, 202u, 187u, 188u, 202u, 202u, 188u,
    203u, 188u, 189u, 203u, 203u, 189u, 204u, 189u, 190u, 204u, 204u, 190u, 205u, 190u, 191u, 205u,
    205u, 191u, 206u, 191u, 192u, 206u, 206u, 192u, 207u, 192u, 193u, 207u, 207u, 193u, 208u, 193u,
    194u, 208u, 208u, 194u, 209u, 194u, 195u, 209u, 209u, 195u, 210u, 195u, 196u, 210u, 210u, 196u,
    211u, 196u, 197u, 211u, 211u, 197u, 212u, 198u, 199u, 213u, 213u, 199u, 214u, 199u, 200u, 214u,
    214u, 200u, 215u, 200u, 201u, 215u, 215u, 201u, 216u, 201u, 202u, 216u, 216u, 202u, 217u, 202u,
    203u, 217u, 217u, 203u, 218u, 203u, 204u, 218u, 218u, 204u, 219u, 204u, 205u, 219u, 219u, 205u,
    220u, 205u, 206u, 220u, 220u, 206u, 221u, 206u, 207u, 221u, 221u, 207u, 222u, 207u, 208u, 222u,
    222u, 208u, 223u, 208u, 209u, 223u, 223u, 209u, 224u, 209u, 210u, 224u, 224u, 210u, 225u, 210u,
    211u, 225u, 225u, 211u, 226u, 211u, 212u, 226u, 226u, 212u, 227u};
const Vec3 IntersectionTestTinyPositions[] = {Vec3(-5.0f, -5.0f, 0.0f),
                                              Vec3(10.0f, -5.0f, 0.0f),
                                              Vec3(-5.0f, 10.0f, 0.0f),
                                              Vec3(0.100000001f, 0.100000001f, -1.99999994e-09f),
                                              Vec3(0.101000004f, 0.100000001f, 1.99999994e-09f),
                                              Vec3(0.100000001f, 0.100500003f, 1.0f)};
const float IntersectionTestTinyInverseMasses[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestTinyTriangles[] = {0u, 1u, 2u, 3u, 4u, 5u};
const Vec3 IntersectionTestKinematicPositions[] = {Vec3(-3.0f, -3.0f, 0.0f),
                                                   Vec3(-2.0f, -3.0f, 0.0f),
                                                   Vec3(-1.0f, -3.0f, 0.0f),
                                                   Vec3(0.0f, -3.0f, 0.0f),
                                                   Vec3(1.0f, -3.0f, 0.0f),
                                                   Vec3(2.0f, -3.0f, 0.0f),
                                                   Vec3(3.0f, -3.0f, 0.0f),
                                                   Vec3(-3.0f, -2.0f, 0.0f),
                                                   Vec3(-2.0f, -2.0f, 0.0f),
                                                   Vec3(-1.0f, -2.0f, 0.0f),
                                                   Vec3(0.0f, -2.0f, 0.0f),
                                                   Vec3(1.0f, -2.0f, 0.0f),
                                                   Vec3(2.0f, -2.0f, 0.0f),
                                                   Vec3(3.0f, -2.0f, 0.0f),
                                                   Vec3(-3.0f, -1.0f, 0.0f),
                                                   Vec3(-2.0f, -1.0f, 0.0f),
                                                   Vec3(-1.0f, -1.0f, 0.0f),
                                                   Vec3(0.0f, -1.0f, 0.0f),
                                                   Vec3(1.0f, -1.0f, 0.0f),
                                                   Vec3(2.0f, -1.0f, 0.0f),
                                                   Vec3(3.0f, -1.0f, 0.0f),
                                                   Vec3(-3.0f, 0.0f, 0.0f),
                                                   Vec3(-2.0f, 0.0f, 0.0f),
                                                   Vec3(-1.0f, 0.0f, 0.0f),
                                                   Vec3(0.0f, 0.0f, 0.0f),
                                                   Vec3(1.0f, 0.0f, 0.0f),
                                                   Vec3(2.0f, 0.0f, 0.0f),
                                                   Vec3(3.0f, 0.0f, 0.0f),
                                                   Vec3(-3.0f, 1.0f, 0.0f),
                                                   Vec3(-2.0f, 1.0f, 0.0f),
                                                   Vec3(-1.0f, 1.0f, 0.0f),
                                                   Vec3(0.0f, 1.0f, 0.0f),
                                                   Vec3(1.0f, 1.0f, 0.0f),
                                                   Vec3(2.0f, 1.0f, 0.0f),
                                                   Vec3(3.0f, 1.0f, 0.0f),
                                                   Vec3(-3.0f, 2.0f, 0.0f),
                                                   Vec3(-2.0f, 2.0f, 0.0f),
                                                   Vec3(-1.0f, 2.0f, 0.0f),
                                                   Vec3(0.0f, 2.0f, 0.0f),
                                                   Vec3(1.0f, 2.0f, 0.0f),
                                                   Vec3(2.0f, 2.0f, 0.0f),
                                                   Vec3(3.0f, 2.0f, 0.0f),
                                                   Vec3(-3.0f, 3.0f, 0.0f),
                                                   Vec3(-2.0f, 3.0f, 0.0f),
                                                   Vec3(-1.0f, 3.0f, 0.0f),
                                                   Vec3(0.0f, 3.0f, 0.0f),
                                                   Vec3(1.0f, 3.0f, 0.0f),
                                                   Vec3(2.0f, 3.0f, 0.0f),
                                                   Vec3(3.0f, 3.0f, 0.0f),
                                                   Vec3(-1.87f, -1.73000002f, -0.5f),
                                                   Vec3(-0.870000005f, -1.73000002f, -0.5f),
                                                   Vec3(0.129999995f, -1.73000002f, -0.5f),
                                                   Vec3(1.13f, -1.73000002f, -0.5f),
                                                   Vec3(2.13000011f, -1.73000002f, -0.5f),
                                                   Vec3(-1.87f, -0.730000019f, -0.5f),
                                                   Vec3(-0.870000005f, -0.730000019f, -0.5f),
                                                   Vec3(0.129999995f, -0.730000019f, -0.5f),
                                                   Vec3(1.13f, -0.730000019f, -0.5f),
                                                   Vec3(2.13000011f, -0.730000019f, -0.5f),
                                                   Vec3(-1.87f, 0.270000011f, -0.5f),
                                                   Vec3(-0.870000005f, 0.270000011f, -0.5f),
                                                   Vec3(0.129999995f, 0.270000011f, 0.600000024f),
                                                   Vec3(1.13f, 0.270000011f, -0.5f),
                                                   Vec3(2.13000011f, 0.270000011f, -0.5f),
                                                   Vec3(-1.87f, 1.26999998f, -0.5f),
                                                   Vec3(-0.870000005f, 1.26999998f, -0.5f),
                                                   Vec3(0.129999995f, 1.26999998f, -0.5f),
                                                   Vec3(1.13f, 1.26999998f, -0.5f),
                                                   Vec3(2.13000011f, 1.26999998f, -0.5f),
                                                   Vec3(-1.87f, 2.26999998f, -0.5f),
                                                   Vec3(-0.870000005f, 2.26999998f, -0.5f),
                                                   Vec3(0.129999995f, 2.26999998f, -0.5f),
                                                   Vec3(1.13f, 2.26999998f, -0.5f),
                                                   Vec3(2.13000011f, 2.26999998f, -0.5f)};
const float IntersectionTestKinematicInverseMasses[] = {
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestKinematicTriangles[] = {
    0u,  1u,  7u,  7u,  1u,  8u,  1u,  2u,  8u,  8u,  2u,  9u,  2u,  3u,  9u,  9u,  3u,  10u, 3u,
    4u,  10u, 10u, 4u,  11u, 4u,  5u,  11u, 11u, 5u,  12u, 5u,  6u,  12u, 12u, 6u,  13u, 7u,  8u,
    14u, 14u, 8u,  15u, 8u,  9u,  15u, 15u, 9u,  16u, 9u,  10u, 16u, 16u, 10u, 17u, 10u, 11u, 17u,
    17u, 11u, 18u, 11u, 12u, 18u, 18u, 12u, 19u, 12u, 13u, 19u, 19u, 13u, 20u, 14u, 15u, 21u, 21u,
    15u, 22u, 15u, 16u, 22u, 22u, 16u, 23u, 16u, 17u, 23u, 23u, 17u, 24u, 17u, 18u, 24u, 24u, 18u,
    25u, 18u, 19u, 25u, 25u, 19u, 26u, 19u, 20u, 26u, 26u, 20u, 27u, 21u, 22u, 28u, 28u, 22u, 29u,
    22u, 23u, 29u, 29u, 23u, 30u, 23u, 24u, 30u, 30u, 24u, 31u, 24u, 25u, 31u, 31u, 25u, 32u, 25u,
    26u, 32u, 32u, 26u, 33u, 26u, 27u, 33u, 33u, 27u, 34u, 28u, 29u, 35u, 35u, 29u, 36u, 29u, 30u,
    36u, 36u, 30u, 37u, 30u, 31u, 37u, 37u, 31u, 38u, 31u, 32u, 38u, 38u, 32u, 39u, 32u, 33u, 39u,
    39u, 33u, 40u, 33u, 34u, 40u, 40u, 34u, 41u, 35u, 36u, 42u, 42u, 36u, 43u, 36u, 37u, 43u, 43u,
    37u, 44u, 37u, 38u, 44u, 44u, 38u, 45u, 38u, 39u, 45u, 45u, 39u, 46u, 39u, 40u, 46u, 46u, 40u,
    47u, 40u, 41u, 47u, 47u, 41u, 48u, 49u, 50u, 54u, 54u, 50u, 55u, 50u, 51u, 55u, 55u, 51u, 56u,
    51u, 52u, 56u, 56u, 52u, 57u, 52u, 53u, 57u, 57u, 53u, 58u, 54u, 55u, 59u, 59u, 55u, 60u, 55u,
    56u, 60u, 60u, 56u, 61u, 56u, 57u, 61u, 61u, 57u, 62u, 57u, 58u, 62u, 62u, 58u, 63u, 59u, 60u,
    64u, 64u, 60u, 65u, 60u, 61u, 65u, 65u, 61u, 66u, 61u, 62u, 66u, 66u, 62u, 67u, 62u, 63u, 67u,
    67u, 63u, 68u, 64u, 65u, 69u, 69u, 65u, 70u, 65u, 66u, 70u, 70u, 66u, 71u, 66u, 67u, 71u, 71u,
    67u, 72u, 67u, 68u, 72u, 72u, 68u, 73u};
const Vec3 IntersectionTestSpringPositions[] = {Vec3(0.0f, 0.0f, 0.0f),
                                                Vec3(1.0f, -1.0f, 0.0f),
                                                Vec3(2.0f, 0.0f, 0.0f),
                                                Vec3(1.0f, 1.0f, 0.0f),
                                                Vec3(1.20000005f, 0.100000001f, -1.0f),
                                                Vec3(1.0f, -0.100000001f, 1.0f),
                                                Vec3(2.45000005f, 0.0f, 0.0f),
                                                Vec3(3.45000005f, -1.0f, 0.0f),
                                                Vec3(4.44999981f, 0.0f, 0.0f),
                                                Vec3(3.45000005f, 1.0f, 0.0f),
                                                Vec3(3.6500001f, 0.100000001f, -1.0f),
                                                Vec3(3.45000005f, -0.100000001f, 1.0f),
                                                Vec3(0.0f, 10.0f, 0.0f),
                                                Vec3(1.0f, 10.0f, 0.0f),
                                                Vec3(2.0f, 10.0f, 0.0f),
                                                Vec3(3.0f, 10.0f, 0.0f),
                                                Vec3(4.0f, 10.0f, 0.0f),
                                                Vec3(5.0f, 10.0f, 0.0f),
                                                Vec3(0.0f, 11.0f, 0.0f),
                                                Vec3(1.0f, 11.0f, 0.0f),
                                                Vec3(2.0f, 11.0f, 0.0f),
                                                Vec3(3.0f, 11.0f, 0.0f),
                                                Vec3(4.0f, 11.0f, 0.0f),
                                                Vec3(5.0f, 11.0f, 0.0f),
                                                Vec3(1.54649997f, 9.30000019f, -0.649999976f),
                                                Vec3(1.58099997f, 10.4499998f, -0.649999976f),
                                                Vec3(1.62150002f, 11.8000002f, -0.649999976f),
                                                Vec3(1.61399996f, 9.30000019f, 0.699999988f),
                                                Vec3(1.64849997f, 10.4499998f, 0.699999988f),
                                                Vec3(1.68900001f, 11.8000002f, 0.699999988f),
                                                Vec3(-5.0f, 15.0f, 0.0f),
                                                Vec3(40.0f, 15.0f, 0.0f),
                                                Vec3(-5.0f, 60.0f, 0.0f),
                                                Vec3(0.109999999f, 20.2299995f, -0.5f),
                                                Vec3(1.11000001f, 20.2299995f, -0.5f),
                                                Vec3(2.1099999f, 20.2299995f, -0.5f),
                                                Vec3(3.1099999f, 20.2299995f, -0.5f),
                                                Vec3(4.11000013f, 20.2299995f, -0.5f),
                                                Vec3(0.109999999f, 21.2299995f, -0.5f),
                                                Vec3(1.11000001f, 21.2299995f, -0.5f),
                                                Vec3(2.1099999f, 21.2299995f, -0.5f),
                                                Vec3(3.1099999f, 21.2299995f, -0.5f),
                                                Vec3(4.11000013f, 21.2299995f, -0.5f),
                                                Vec3(0.109999999f, 22.2299995f, -0.5f),
                                                Vec3(1.11000001f, 22.2299995f, -0.5f),
                                                Vec3(2.1099999f, 22.2299995f, 0.5f),
                                                Vec3(3.1099999f, 22.2299995f, -0.5f),
                                                Vec3(4.11000013f, 22.2299995f, -0.5f),
                                                Vec3(0.109999999f, 23.2299995f, -0.5f),
                                                Vec3(1.11000001f, 23.2299995f, -0.5f),
                                                Vec3(2.1099999f, 23.2299995f, -0.5f),
                                                Vec3(3.1099999f, 23.2299995f, -0.5f),
                                                Vec3(4.11000013f, 23.2299995f, -0.5f),
                                                Vec3(0.109999999f, 24.2299995f, -0.5f),
                                                Vec3(1.11000001f, 24.2299995f, -0.5f),
                                                Vec3(2.1099999f, 24.2299995f, -0.5f),
                                                Vec3(3.1099999f, 24.2299995f, -0.5f),
                                                Vec3(4.11000013f, 24.2299995f, -0.5f)};
const float IntersectionTestSpringInverseMasses[] = {
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const uint32 IntersectionTestSpringTriangles[] = {
    0u,  1u,  3u,  1u,  2u,  3u,  0u,  4u,  5u,  4u,  2u,  5u,  6u,  7u,  9u,  7u,  8u,  9u,  6u,
    10u, 11u, 10u, 8u,  11u, 12u, 13u, 18u, 18u, 13u, 19u, 13u, 14u, 19u, 19u, 14u, 20u, 14u, 15u,
    20u, 20u, 15u, 21u, 15u, 16u, 21u, 21u, 16u, 22u, 16u, 17u, 22u, 22u, 17u, 23u, 24u, 25u, 27u,
    27u, 25u, 28u, 25u, 26u, 28u, 28u, 26u, 29u, 30u, 31u, 32u, 33u, 34u, 38u, 38u, 34u, 39u, 34u,
    35u, 39u, 39u, 35u, 40u, 35u, 36u, 40u, 40u, 36u, 41u, 36u, 37u, 41u, 41u, 37u, 42u, 38u, 39u,
    43u, 43u, 39u, 44u, 39u, 40u, 44u, 44u, 40u, 45u, 40u, 41u, 45u, 45u, 41u, 46u, 41u, 42u, 46u,
    46u, 42u, 47u, 43u, 44u, 48u, 48u, 44u, 49u, 44u, 45u, 49u, 49u, 45u, 50u, 45u, 46u, 50u, 50u,
    46u, 51u, 46u, 47u, 51u, 51u, 47u, 52u, 48u, 49u, 53u, 53u, 49u, 54u, 49u, 50u, 54u, 54u, 50u,
    55u, 50u, 51u, 55u, 55u, 51u, 56u, 51u, 52u, 56u, 56u, 52u, 57u};

const uint32 IntersectionTestTopologyEdges[] = {
    0u,  1u,  1u,  6u,  0u,  6u,  1u,  7u,  6u,  7u,  1u,  2u,  2u,  7u,  2u,
    8u,  7u,  8u,  2u,  3u,  3u,  8u,  3u,  9u,  8u,  9u,  3u,  4u,  4u,  9u,
    4u,  10u, 9u,  10u, 4u,  5u,  5u,  10u, 5u,  11u, 10u, 11u, 12u, 13u, 13u,
    15u, 12u, 15u, 13u, 16u, 15u, 16u, 13u, 14u, 14u, 16u, 14u, 17u, 16u, 17u};
const int32 IntersectionTestTopologyEdgeFaces[] = {
    0, -1, 0,  1,  0,  -1, 1,  2,  1,  -1, 2,  -1, 2,  3,  3,  4,  3,  -1, 4,  -1,
    4, 5,  5,  6,  5,  -1, 6,  -1, 6,  7,  7,  8,  7,  -1, 8,  -1, 8,  9,  9,  -1,
    9, -1, 10, -1, 10, 11, 10, -1, 11, 12, 11, -1, 12, -1, 12, 13, 13, -1, 13, -1};
const uint32 IntersectionTestTopologyFaceEdges[] = {
    0u,  1u,  2u,  1u,  3u,  4u,  5u,  6u,  3u,  6u,  7u,  8u,  9u,  10u,
    7u,  10u, 11u, 12u, 13u, 14u, 11u, 14u, 15u, 16u, 17u, 18u, 15u, 18u,
    19u, 20u, 21u, 22u, 23u, 22u, 24u, 25u, 26u, 27u, 24u, 27u, 28u, 29u};
const uint32 IntersectionTestTopologyPointStarts[] = {
    0u, 1u, 4u, 7u, 10u, 13u, 15u, 17u, 20u, 23u, 26u, 29u, 30u, 31u, 34u, 36u, 38u, 41u, 42u};
const uint32 IntersectionTestTopologyPointTriangles[] = {
    0u, 0u, 1u, 2u, 2u, 3u, 4u, 4u, 5u, 6u,  6u,  7u,  8u,  8u,  9u,  0u,  1u,  1u,  2u,  3u,  3u,
    4u, 5u, 5u, 6u, 7u, 7u, 8u, 9u, 9u, 10u, 10u, 11u, 12u, 12u, 13u, 10u, 11u, 11u, 12u, 13u, 13u};
const Vec3 IntersectionTestLineInputs[] = {Vec3(0.25f, 0.300000012f, -1.0f),
                                           Vec3(0.25f, 0.300000012f, 1.0f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(0.0f, 0.5f, -1.0f),
                                           Vec3(0.0f, 0.5f, 1.0f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(0.5f, 0.0f, -1.0f),
                                           Vec3(0.5f, 0.0f, 1.0f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(0.5f, 0.5f, -1.0f),
                                           Vec3(0.5f, 0.5f, 1.0f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(0.5f, 0.500000119f, -1.0f),
                                           Vec3(0.5f, 0.500000119f, 1.0f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(0.200000003f, 0.200000003f, 0.5f),
                                           Vec3(0.300000012f, 0.200000003f, 0.5f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(0.25f, 0.300000012f, 0.5f),
                                           Vec3(0.25f, 0.300000012f, 1.0f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(0.25f, 0.300000012f, -4.99999987e-05f),
                                           Vec3(0.25f, 0.300000012f, 3.9999999e-05f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(0.25f, 0.300000012f, 0.0f),
                                           Vec3(0.25f, 0.300000012f, 1.0f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(1.25f, 0.300000012f, -1.0f),
                                           Vec3(1.25f, 0.300000012f, 1.0f),
                                           Vec3(0.0f, 0.0f, 0.0f),
                                           Vec3(1.0f, 0.0f, 0.0f),
                                           Vec3(0.0f, 1.0f, 0.0f),
                                           Vec3(-4.28792477f, -1.29206407f, -8551.61133f),
                                           Vec3(-4.0261097f, 0.497734696f, -8551.08789f),
                                           Vec3(-4.33508444f, -0.0447769947f, -8550.45508f),
                                           Vec3(-4.09394836f, -1.03845859f, -8551.4375f),
                                           Vec3(-4.04201889f, -0.108258501f, -8552.15625f)};
const uint8 IntersectionTestLineHits[] = {1u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 1u};
const uint32 IntersectionTestLineBits[] = {
    0x3f000000u, 0x3e800000u, 0x3e99999au, 0x3f000000u, 0x80000000u, 0x3f000000u, 0x3f000000u,
    0x3f000000u, 0x00000000u, 0x3f000000u, 0x3f000000u, 0x3f000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x80000000u, 0x3e800000u, 0x3e99999au, 0x00000000u,
    0x00000000u, 0x00000000u, 0x3f000000u, 0x3eaaaaa9u, 0x3eaaaaaau};
const uint32 IntersectionTestLineFloatCross[] = {0x3f000000u, 0x3eaaaaaau, 0x3eaaaaa8u};
const uint32 IntersectionTestKinematicHitEdges[] = {52u,  53u,  54u,  70u,  71u, 142u,
                                                    143u, 144u, 146u, 154u, 155u};
const uint32 IntersectionTestKinematicHitFaces[] = {83u, 83u, 84u, 90u, 91u, 30u,
                                                    40u, 31u, 42u, 41u, 42u};
const uint32 IntersectionTestKinematicHitBits[] = {
    0x3f5ac37cu, 0x3ed4b675u, 0x3ee8ba2eu, 0xbf184597u, 0xbf184597u, 0x3f0a6dcfu, 0x3f5ac37du,
    0x3e8a3d71u, 0x3ee8ba2eu, 0xbf184597u, 0xbf184597u, 0x3f0a6dcfu, 0x3f397bcfu, 0x3e14f20au,
    0x3ee8ba2eu, 0x00000000u, 0xbf3d6cb7u, 0x3f2c3449u, 0x3ed4b675u, 0x3ee8ba2eu, 0x3e14f208u,
    0xbf3d6cb7u, 0x00000000u, 0x3f2c3449u, 0x3f50c1a0u, 0x3ee8ba2eu, 0x3ed4b675u, 0x80000000u,
    0x3f3d6cb7u, 0x3f2c3449u, 0x3ee8ba2eu, 0x3e051eb8u, 0x3f397bcfu, 0x00000000u, 0x00000000u,
    0x3f800000u, 0x3ee8ba2eu, 0x3f15a4c5u, 0x3e8a3d71u, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x3ee8ba2fu, 0x3e8d0861u, 0x3ecccccdu, 0x80000000u, 0x00000000u, 0x3f800000u, 0x3f0ba2e8u,
    0x3f2cea97u, 0x3e8a3d71u, 0x00000000u, 0x00000000u, 0x3f800000u, 0x3f0ba2e9u, 0x3e3cf97cu,
    0x3ecccccdu, 0x80000000u, 0x00000000u, 0x3f800000u, 0x3f0ba2e8u, 0x3e051eb8u, 0x3f50c1a1u,
    0x00000000u, 0x00000000u, 0x3f800000u};

IntersectionTestExpected IntersectionTestKinematicExpected() noexcept {
    IntersectionTestExpected e;
    e.hits = true;
    e.hitEdges = Span<const uint32>(IntersectionTestKinematicHitEdges, 11);
    e.hitFaces = Span<const uint32>(IntersectionTestKinematicHitFaces, 11);
    e.hitBits = Span<const uint32>(IntersectionTestKinematicHitBits, 66);
    return e;
}

const uint32 IntersectionTestSimpleHitEdges[] = {52u,  53u,  54u,  56u,  70u,  71u,
                                                 142u, 143u, 144u, 146u, 154u, 155u};
const uint32 IntersectionTestSimpleHitFaces[] = {83u, 83u, 84u, 85u, 90u, 91u,
                                                 30u, 40u, 31u, 42u, 41u, 42u};
const uint32 IntersectionTestSimpleHitBits[] = {
    0x3f5ac37cu, 0x3ed4b675u, 0x3ee8ba2eu, 0xbf184597u, 0xbf184597u, 0x3f0a6dcfu, 0x3f5ac37du,
    0x3e8a3d71u, 0x3ee8ba2eu, 0xbf184597u, 0xbf184597u, 0x3f0a6dcfu, 0x3f397bcfu, 0x3e14f20au,
    0x3ee8ba2eu, 0x00000000u, 0xbf3d6cb7u, 0x3f2c3449u, 0x3f2cea97u, 0x3e8a3d71u, 0x3e8d0861u,
    0x3f3d6cb7u, 0x00000000u, 0x3f2c3449u, 0x3ed4b675u, 0x3ee8ba2eu, 0x3e14f208u, 0xbf3d6cb7u,
    0x00000000u, 0x3f2c3449u, 0x3f50c1a0u, 0x3ee8ba2eu, 0x3ed4b675u, 0x80000000u, 0x3f3d6cb7u,
    0x3f2c3449u, 0x3ee8ba2eu, 0x3e051eb8u, 0x3f397bcfu, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x3ee8ba2eu, 0x3f15a4c5u, 0x3e8a3d71u, 0x00000000u, 0x00000000u, 0x3f800000u, 0x3ee8ba2fu,
    0x3e8d0861u, 0x3ecccccdu, 0x80000000u, 0x00000000u, 0x3f800000u, 0x3f0ba2e8u, 0x3f2cea97u,
    0x3e8a3d71u, 0x00000000u, 0x00000000u, 0x3f800000u, 0x3f0ba2e9u, 0x3e3cf97cu, 0x3ecccccdu,
    0x80000000u, 0x00000000u, 0x3f800000u, 0x3f0ba2e8u, 0x3e051eb8u, 0x3f50c1a1u, 0x00000000u,
    0x00000000u, 0x3f800000u};
const int32 IntersectionTestSimplePairs[] = {1, 0, 0, 0, 0, 6, 6, 6, 0, 12};
const int32 IntersectionTestSimpleSections[] = {
    83, -1, 1, 2, 90, -1, 0, 1, 91, -1, 0, 1, 92, -1, 2, 0, 85, -1, 2, 0, 84, -1, 1, 2,
    29, -1, 1, 2, 40, -1, 0, 1, 41, -1, 0, 1, 42, -1, 2, 0, 31, -1, 2, 0, 30, -1, 1, 2};
const uint32 IntersectionTestSimplePairHits[] = {0u, 1u, 7u, 4u, 10u, 5u, 11u, 9u, 3u, 8u, 2u, 6u};
const uint8 IntersectionTestSimplePairHitFlips[] = {0u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 0u, 1u, 0u, 1u};
const uint32 IntersectionTestSimpleVertexColors[] = {
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 2u, 2u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 2u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestSimpleTriangleColors[] = {
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};

IntersectionTestExpected IntersectionTestSimpleExpected() noexcept {
    IntersectionTestExpected e;
    e.hits = true;
    e.hitEdges = Span<const uint32>(IntersectionTestSimpleHitEdges, 12);
    e.hitFaces = Span<const uint32>(IntersectionTestSimpleHitFaces, 12);
    e.hitBits = Span<const uint32>(IntersectionTestSimpleHitBits, 72);
    e.pairs = Span<const int32>(IntersectionTestSimplePairs, 10);
    e.sections = Span<const int32>(IntersectionTestSimpleSections, 48);
    e.pairHits = Span<const uint32>(IntersectionTestSimplePairHits, 12);
    e.pairHitFlips = Span<const uint8>(IntersectionTestSimplePairHitFlips, 12);
    e.vertexColors = Span<const uint32>(IntersectionTestSimpleVertexColors, 148);
    e.triangleColors = Span<const uint32>(IntersectionTestSimpleTriangleColors, 208);
    e.contours = true;
    return e;
}

const uint32 IntersectionTestBoundaryHitEdges[] = {5u, 6u, 8u, 24u};
const uint32 IntersectionTestBoundaryHitFaces[] = {11u, 11u, 12u, 3u};
const uint32 IntersectionTestBoundaryHitBits[] = {
    0x3f199998u, 0x3f04bda1u, 0x3db8aec9u, 0x3f7f90e0u, 0xbcf557e3u, 0xbd4c73e6u,
    0x3ec6d5c1u, 0x3f04bda2u, 0x3edb1215u, 0x3f7f90e0u, 0xbcf557e3u, 0xbd4c73e6u,
    0x3f2147afu, 0x3ed097b5u, 0x3ef684beu, 0x3f7f90dfu, 0xbcf557f4u, 0xbd4c73e6u,
    0x3ef684beu, 0x3f0ccccdu, 0x3d820c49u, 0x80000000u, 0x00000000u, 0x3f800000u};
const int32 IntersectionTestBoundaryPairs[] = {3, 0, 0, 2, 0, 2, 2, 2, 0, 4};
const int32 IntersectionTestBoundarySections[] = {11, -1, -1, 1, 12, -1, 2, -1,
                                                  2,  -1, 0,  1, 3,  -1, 0, 2};
const uint32 IntersectionTestBoundaryPairHits[] = {0u, 1u, 3u, 2u};
const uint8 IntersectionTestBoundaryPairHitFlips[] = {0u, 0u, 1u, 0u};
const uint32 IntersectionTestBoundaryVertexColors[] = {
    1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestBoundaryTriangleColors[] = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
                                                         0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
                                                         0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestBoundaryContourVertices[] = {
    1u, 2u, 15u, 13u, 16u, 2u, 7u, 15u, 13u, 16u, 13u, 16u, 7u, 2u, 8u, 7u, 8u, 13u, 14u, 16u};
const uint32 IntersectionTestBoundaryGradientBits[] = {
    0x00000000u, 0x34800000u, 0x00000000u, 0x00000000u, 0x34800000u, 0x00000000u,
    0x80000000u, 0xb4800000u, 0x80000000u, 0x00000000u, 0x34800000u, 0x00000000u};

IntersectionTestExpected IntersectionTestBoundaryExpected() noexcept {
    IntersectionTestExpected e;
    e.hits = true;
    e.hitEdges = Span<const uint32>(IntersectionTestBoundaryHitEdges, 4);
    e.hitFaces = Span<const uint32>(IntersectionTestBoundaryHitFaces, 4);
    e.hitBits = Span<const uint32>(IntersectionTestBoundaryHitBits, 24);
    e.pairs = Span<const int32>(IntersectionTestBoundaryPairs, 10);
    e.sections = Span<const int32>(IntersectionTestBoundarySections, 16);
    e.pairHits = Span<const uint32>(IntersectionTestBoundaryPairHits, 4);
    e.pairHitFlips = Span<const uint8>(IntersectionTestBoundaryPairHitFlips, 4);
    e.vertexColors = Span<const uint32>(IntersectionTestBoundaryVertexColors, 36);
    e.triangleColors = Span<const uint32>(IntersectionTestBoundaryTriangleColors, 28);
    e.contours = true;
    e.contourVertices = Span<const uint32>(IntersectionTestBoundaryContourVertices, 20);
    e.gradientBits = Span<const uint32>(IntersectionTestBoundaryGradientBits, 12);
    return e;
}

const uint32 IntersectionTestBoundaryEqualHitEdges[] = {9u, 10u, 12u, 24u};
const uint32 IntersectionTestBoundaryEqualHitFaces[] = {11u, 12u, 12u, 4u};
const uint32 IntersectionTestBoundaryEqualHitBits[] = {
    0x3f000001u, 0x3f04bda1u, 0x3db8aec9u, 0x3f7f90e0u, 0xbcf557aau, 0xbd4c73feu,
    0x3ef88b31u, 0x3cd70952u, 0x3ef684bdu, 0x3f7f90dfu, 0xbcf557c5u, 0xbd4c73fdu,
    0x3f07ae14u, 0x3ed097b5u, 0x3ef684beu, 0x3f7f90dfu, 0xbcf557c5u, 0xbd4c73fdu,
    0x3ef684beu, 0x3f0374bdu, 0x3ee66666u, 0x00000000u, 0x00000000u, 0x3f800000u};
const int32 IntersectionTestBoundaryEqualPairs[] = {0, 0, 0, 2, 0, 2, 2, 2, 0, 4};
const int32 IntersectionTestBoundaryEqualSections[] = {11, -1, -1, 1, 12, -1, 2, -1,
                                                       4,  -1, 0,  1, 5,  -1, 0, 2};
const uint32 IntersectionTestBoundaryEqualPairHits[] = {0u, 3u, 1u, 2u};
const uint8 IntersectionTestBoundaryEqualPairHitFlips[] = {0u, 1u, 0u, 0u};
const uint32 IntersectionTestBoundaryEqualVertexColors[] = {
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestBoundaryEqualTriangleColors[] = {
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestBoundaryEqualContourVertices[] = {
    2u, 3u, 15u, 13u, 16u, 13u, 16u, 2u, 3u, 8u, 3u, 8u, 13u, 14u, 16u, 8u, 9u, 13u, 14u, 16u};
const uint32 IntersectionTestBoundaryEqualGradientBits[] = {
    0x00000000u, 0x34800000u, 0xaf800000u, 0x80000000u, 0xb4800000u, 0x2f800000u,
    0x00000000u, 0x34800000u, 0xaf800000u, 0x00000000u, 0x34800000u, 0xaf800000u};

IntersectionTestExpected IntersectionTestBoundaryEqualExpected() noexcept {
    IntersectionTestExpected e;
    e.hits = true;
    e.hitEdges = Span<const uint32>(IntersectionTestBoundaryEqualHitEdges, 4);
    e.hitFaces = Span<const uint32>(IntersectionTestBoundaryEqualHitFaces, 4);
    e.hitBits = Span<const uint32>(IntersectionTestBoundaryEqualHitBits, 24);
    e.pairs = Span<const int32>(IntersectionTestBoundaryEqualPairs, 10);
    e.sections = Span<const int32>(IntersectionTestBoundaryEqualSections, 16);
    e.pairHits = Span<const uint32>(IntersectionTestBoundaryEqualPairHits, 4);
    e.pairHitFlips = Span<const uint8>(IntersectionTestBoundaryEqualPairHitFlips, 4);
    e.vertexColors = Span<const uint32>(IntersectionTestBoundaryEqualVertexColors, 36);
    e.triangleColors = Span<const uint32>(IntersectionTestBoundaryEqualTriangleColors, 28);
    e.contours = true;
    e.contourVertices = Span<const uint32>(IntersectionTestBoundaryEqualContourVertices, 20);
    e.gradientBits = Span<const uint32>(IntersectionTestBoundaryEqualGradientBits, 12);
    return e;
}

const uint32 IntersectionTestLoopHitEdges[] = {1u, 6u};
const uint32 IntersectionTestLoopHitFaces[] = {2u, 1u};
const uint32 IntersectionTestLoopHitBits[] = {0x3f000000u, 0x3ee8ba2eu, 0x3ee8ba2eu, 0x00000000u,
                                              0xbf7ebac3u, 0xbdcbc89bu, 0x3f000000u, 0x3dccccd1u,
                                              0x3ee66666u, 0x00000000u, 0x00000000u, 0x3f800000u};
const int32 IntersectionTestLoopPairs[] = {2, 2, 0, 0, 0, 2, 2, 2, 0, 2};
const int32 IntersectionTestLoopSections[] = {2, 0, 1, -1, 3, 1, -1, 2, 0, 0, 1, -1, 1, 1, -1, 2};
const uint32 IntersectionTestLoopPairHits[] = {0u, 1u};
const uint8 IntersectionTestLoopPairHitFlips[] = {0u, 1u};
const uint32 IntersectionTestLoopVertexColors[] = {1u, 1u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestLoopTriangleColors[] = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestLoopContourVertices[] = {1u, 3u, 0u, 4u, 5u, 4u, 5u, 1u, 2u, 3u};
const uint32 IntersectionTestLoopGradientBits[] = {0x00000000u, 0x00000000u, 0x00000000u,
                                                   0x80000000u, 0x80000000u, 0x80000000u};

IntersectionTestExpected IntersectionTestLoopExpected() noexcept {
    IntersectionTestExpected e;
    e.hits = true;
    e.hitEdges = Span<const uint32>(IntersectionTestLoopHitEdges, 2);
    e.hitFaces = Span<const uint32>(IntersectionTestLoopHitFaces, 2);
    e.hitBits = Span<const uint32>(IntersectionTestLoopHitBits, 12);
    e.pairs = Span<const int32>(IntersectionTestLoopPairs, 10);
    e.sections = Span<const int32>(IntersectionTestLoopSections, 16);
    e.pairHits = Span<const uint32>(IntersectionTestLoopPairHits, 2);
    e.pairHitFlips = Span<const uint8>(IntersectionTestLoopPairHitFlips, 2);
    e.vertexColors = Span<const uint32>(IntersectionTestLoopVertexColors, 12);
    e.triangleColors = Span<const uint32>(IntersectionTestLoopTriangleColors, 8);
    e.contours = true;
    e.contourVertices = Span<const uint32>(IntersectionTestLoopContourVertices, 10);
    e.gradientBits = Span<const uint32>(IntersectionTestLoopGradientBits, 6);
    return e;
}

const uint32 IntersectionTestOpenHitEdges[] = {1u, 6u};
const uint32 IntersectionTestOpenHitFaces[] = {2u, 1u};
const uint32 IntersectionTestOpenHitBits[] = {0x3f000000u, 0x3ee8ba2eu, 0x3ee8ba2eu, 0x00000000u,
                                              0xbf7ebac3u, 0xbdcbc89bu, 0x3f000000u, 0x3dccccd1u,
                                              0x3ee66666u, 0x00000000u, 0x00000000u, 0x3f800000u};
const int32 IntersectionTestOpenPairs[] = {0, 1, 1, 0, 0, 1, 1, 2, 0, 2};
const int32 IntersectionTestOpenSections[] = {2, 0, 1, -1, 0, 0, 1, -1, 1, -1, -1, 2};
const uint32 IntersectionTestOpenPairHits[] = {0u, 1u};
const uint8 IntersectionTestOpenPairHitFlips[] = {0u, 1u};
const uint32 IntersectionTestOpenVertexColors[] = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestOpenTriangleColors[] = {0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestOpenContourVertices[] = {1u, 3u, 0u, 4u, 5u, 4u, 5u, 1u, 2u, 3u};
const uint32 IntersectionTestOpenGradientBits[] = {0x3f800000u, 0x00000000u, 0x3e4cccd0u,
                                                   0xbf800000u, 0x80000000u, 0xbe4cccd0u};

IntersectionTestExpected IntersectionTestOpenExpected() noexcept {
    IntersectionTestExpected e;
    e.hits = true;
    e.hitEdges = Span<const uint32>(IntersectionTestOpenHitEdges, 2);
    e.hitFaces = Span<const uint32>(IntersectionTestOpenHitFaces, 2);
    e.hitBits = Span<const uint32>(IntersectionTestOpenHitBits, 12);
    e.pairs = Span<const int32>(IntersectionTestOpenPairs, 10);
    e.sections = Span<const int32>(IntersectionTestOpenSections, 12);
    e.pairHits = Span<const uint32>(IntersectionTestOpenPairHits, 2);
    e.pairHitFlips = Span<const uint8>(IntersectionTestOpenPairHitFlips, 2);
    e.vertexColors = Span<const uint32>(IntersectionTestOpenVertexColors, 12);
    e.triangleColors = Span<const uint32>(IntersectionTestOpenTriangleColors, 6);
    e.contours = true;
    e.contourVertices = Span<const uint32>(IntersectionTestOpenContourVertices, 10);
    e.gradientBits = Span<const uint32>(IntersectionTestOpenGradientBits, 6);
    return e;
}

const uint32 IntersectionTestOctahedronHitEdges[] = {6u, 7u, 8u, 9u, 12u, 14u};
const uint32 IntersectionTestOctahedronHitFaces[] = {0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestOctahedronHitBits[] = {
    0x3f44ec4fu, 0x3eb4e81cu, 0x3ecbbfefu, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x3f44ec4fu, 0x3ecf29c1u, 0x3eb17e4cu, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x3effffffu, 0x3ea3d70au, 0x3ec28f5bu, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x3f44ec4fu, 0x3e9aa677u, 0x3eb17e4bu, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x3f44ec4fu, 0x3eb4e81cu, 0x3e973ca7u, 0x00000000u, 0x00000000u, 0x3f800000u,
    0x3effffffu, 0x3ec5f92cu, 0x3ea06d39u, 0x00000000u, 0x00000000u, 0x3f800000u};
const int32 IntersectionTestOctahedronPairs[] = {0, 0, 0, 0, 0, 1, 1, 6, 0, 6};
const int32 IntersectionTestOctahedronSections[] = {
    0, -1, -1, -1, 2, -1, 0, 2, 8, -1, 0, 1, 7, -1, 1, 0, 5, -1, 2, 0, 3, -1, 2, 1, 4, -1, 1, 2};
const uint32 IntersectionTestOctahedronPairHits[] = {0u, 1u, 5u, 4u, 3u, 2u};
const uint8 IntersectionTestOctahedronPairHitFlips[] = {0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestOctahedronVertexColors[] = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
                                                         0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestOctahedronTriangleColors[] = {2u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
                                                           0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestOctahedronContourVertices[] = {4u, 6u, 0u, 1u, 2u, 4u, 5u, 0u, 1u, 2u,
                                                            5u, 8u, 0u, 1u, 2u, 3u, 8u, 0u, 1u, 2u,
                                                            3u, 7u, 0u, 1u, 2u, 6u, 7u, 0u, 1u, 2u};
const uint32 IntersectionTestOctahedronGradientBits[] = {
    0x34000000u, 0x33800000u, 0xb4800000u, 0x34000000u, 0x33800000u, 0xb4800000u,
    0x34000000u, 0x33800000u, 0xb4800000u, 0x34000000u, 0x33800000u, 0xb4800000u,
    0x34000000u, 0x33800000u, 0xb4800000u, 0x34000000u, 0x33800000u, 0xb4800000u};

IntersectionTestExpected IntersectionTestOctahedronExpected() noexcept {
    IntersectionTestExpected e;
    e.hits = true;
    e.hitEdges = Span<const uint32>(IntersectionTestOctahedronHitEdges, 6);
    e.hitFaces = Span<const uint32>(IntersectionTestOctahedronHitFaces, 6);
    e.hitBits = Span<const uint32>(IntersectionTestOctahedronHitBits, 36);
    e.pairs = Span<const int32>(IntersectionTestOctahedronPairs, 10);
    e.sections = Span<const int32>(IntersectionTestOctahedronSections, 28);
    e.pairHits = Span<const uint32>(IntersectionTestOctahedronPairHits, 6);
    e.pairHitFlips = Span<const uint8>(IntersectionTestOctahedronPairHitFlips, 6);
    e.vertexColors = Span<const uint32>(IntersectionTestOctahedronVertexColors, 18);
    e.triangleColors = Span<const uint32>(IntersectionTestOctahedronTriangleColors, 18);
    e.contours = true;
    e.contourVertices = Span<const uint32>(IntersectionTestOctahedronContourVertices, 30);
    e.gradientBits = Span<const uint32>(IntersectionTestOctahedronGradientBits, 18);
    return e;
}

const uint32 IntersectionTestTinyHitEdges[] = {3u, 5u};
const uint32 IntersectionTestTinyHitFaces[] = {0u, 0u};
const uint32 IntersectionTestTinyHitBits[] = {0x3f000000u, 0x3eae18d9u, 0x3eae147bu, 0x00000000u,
                                              0x00000000u, 0x3f800000u, 0x3109705fu, 0x3eae147bu,
                                              0x3eae147bu, 0x00000000u, 0x00000000u, 0x3f800000u};
const int32 IntersectionTestTinyPairs[] = {3, 0, 0, 2, 0, 1, 1, 1, 0, 2};
const int32 IntersectionTestTinySections[] = {0, -1, -1, -1, 1, -1, 0, 2};
const uint32 IntersectionTestTinyPairHits[] = {0u, 1u};
const uint8 IntersectionTestTinyPairHitFlips[] = {0u, 0u};
const uint32 IntersectionTestTinyVertexColors[] = {0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestTinyTriangleColors[] = {0u, 0u, 0u, 0u};
const uint32 IntersectionTestTinyContourVertices[] = {3u, 4u, 0u, 1u, 2u, 3u, 5u, 0u, 1u, 2u};
const uint32 IntersectionTestTinyGradientBits[] = {0x3f800000u, 0xb109705fu, 0x2c0cbcdeu,
                                                   0x3f800000u, 0xb109705fu, 0x2c0cbcdeu};

IntersectionTestExpected IntersectionTestTinyExpected() noexcept {
    IntersectionTestExpected e;
    e.hits = true;
    e.hitEdges = Span<const uint32>(IntersectionTestTinyHitEdges, 2);
    e.hitFaces = Span<const uint32>(IntersectionTestTinyHitFaces, 2);
    e.hitBits = Span<const uint32>(IntersectionTestTinyHitBits, 12);
    e.pairs = Span<const int32>(IntersectionTestTinyPairs, 10);
    e.sections = Span<const int32>(IntersectionTestTinySections, 8);
    e.pairHits = Span<const uint32>(IntersectionTestTinyPairHits, 2);
    e.pairHitFlips = Span<const uint8>(IntersectionTestTinyPairHitFlips, 2);
    e.vertexColors = Span<const uint32>(IntersectionTestTinyVertexColors, 12);
    e.triangleColors = Span<const uint32>(IntersectionTestTinyTriangleColors, 4);
    e.contours = true;
    e.contourVertices = Span<const uint32>(IntersectionTestTinyContourVertices, 10);
    e.gradientBits = Span<const uint32>(IntersectionTestTinyGradientBits, 6);
    return e;
}

const int32 IntersectionTestBumpsPairs[] = {
    1,   0, 0,   0, 0,   1, 1,   6, 0,   6, 1,   0, 0,   0, 7,   1, 8,   6, 6,   6, 1,   0, 0,   0,
    14,  1, 15,  6, 12,  6, 1,   0, 0,   0, 21,  1, 22,  6, 18,  6, 1,   0, 0,   0, 28,  1, 29,  6,
    24,  6, 1,   0, 0,   0, 35,  1, 36,  6, 30,  6, 1,   0, 0,   0, 42,  1, 43,  6, 36,  6, 1,   0,
    0,   0, 49,  1, 50,  6, 42,  6, 1,   0, 0,   0, 56,  1, 57,  6, 48,  6, 1,   0, 0,   0, 63,  1,
    64,  6, 54,  6, 1,   0, 0,   0, 70,  1, 71,  6, 60,  6, 1,   0, 0,   0, 77,  1, 78,  6, 66,  6,
    1,   0, 0,   0, 84,  1, 85,  6, 72,  6, 1,   0, 0,   0, 91,  1, 92,  6, 78,  6, 1,   0, 0,   0,
    98,  1, 99,  6, 84,  6, 1,   0, 0,   0, 105, 1, 106, 6, 90,  6, 1,   0, 0,   0, 112, 1, 113, 6,
    96,  6, 1,   0, 0,   0, 119, 1, 120, 6, 102, 6, 1,   0, 0,   0, 126, 1, 127, 6, 108, 6, 1,   0,
    0,   0, 133, 1, 134, 6, 114, 6, 1,   0, 0,   0, 140, 1, 141, 6, 120, 6, 1,   0, 0,   0, 147, 1,
    148, 6, 126, 6, 1,   0, 0,   0, 154, 1, 155, 6, 132, 6, 1,   0, 0,   0, 161, 1, 162, 6, 138, 6,
    1,   0, 0,   0, 168, 1, 169, 6, 144, 6, 1,   0, 0,   0, 175, 1, 176, 6, 150, 6, 1,   0, 0,   0,
    182, 1, 183, 6, 156, 6, 1,   0, 0,   0, 189, 1, 190, 6, 162, 6, 1,   0, 0,   0, 196, 1, 197, 6,
    168, 6, 1,   0, 0,   0, 203, 1, 204, 6, 174, 6, 1,   0, 0,   0, 210, 1, 211, 6, 180, 6, 1,   0,
    0,   0, 217, 1, 218, 6, 186, 6, 1,   0, 0,   0, 224, 1, 225, 6, 192, 6, 1,   0, 0,   0, 231, 1,
    232, 6, 198, 6, 1,   0, 0,   0, 238, 1, 239, 6, 204, 6, 1,   0, 0,   0, 245, 1, 246, 6, 210, 6};
const int32 IntersectionTestBumpsSections[] = {
    0,   -1, -1, -1, 32,  -1, 1,  2,  59,  -1, 0,  1,  60,  -1, 0,  1,  61,  -1, 2,  0,
    34,  -1, 2,  0,  33,  -1, 1,  2,  0,   -1, -1, -1, 36,  -1, 1,  2,  63,  -1, 0,  1,
    64,  -1, 0,  1,  65,  -1, 2,  0,  38,  -1, 2,  0,  37,  -1, 1,  2,  0,   -1, -1, -1,
    40,  -1, 1,  2,  67,  -1, 0,  1,  68,  -1, 0,  1,  69,  -1, 2,  0,  42,  -1, 2,  0,
    41,  -1, 1,  2,  0,   -1, -1, -1, 44,  -1, 1,  2,  71,  -1, 0,  1,  72,  -1, 0,  1,
    73,  -1, 2,  0,  46,  -1, 2,  0,  45,  -1, 1,  2,  0,   -1, -1, -1, 48,  -1, 1,  2,
    75,  -1, 0,  1,  76,  -1, 0,  1,  77,  -1, 2,  0,  50,  -1, 2,  0,  49,  -1, 1,  2,
    0,   -1, -1, -1, 52,  -1, 1,  2,  79,  -1, 0,  1,  80,  -1, 0,  1,  81,  -1, 2,  0,
    54,  -1, 2,  0,  53,  -1, 1,  2,  0,   -1, -1, -1, 88,  -1, 1,  2,  115, -1, 0,  1,
    116, -1, 0,  1,  117, -1, 2,  0,  90,  -1, 2,  0,  89,  -1, 1,  2,  0,   -1, -1, -1,
    92,  -1, 1,  2,  119, -1, 0,  1,  120, -1, 0,  1,  121, -1, 2,  0,  94,  -1, 2,  0,
    93,  -1, 1,  2,  0,   -1, -1, -1, 96,  -1, 1,  2,  123, -1, 0,  1,  124, -1, 0,  1,
    125, -1, 2,  0,  98,  -1, 2,  0,  97,  -1, 1,  2,  0,   -1, -1, -1, 100, -1, 1,  2,
    127, -1, 0,  1,  128, -1, 0,  1,  129, -1, 2,  0,  102, -1, 2,  0,  101, -1, 1,  2,
    0,   -1, -1, -1, 104, -1, 1,  2,  131, -1, 0,  1,  132, -1, 0,  1,  133, -1, 2,  0,
    106, -1, 2,  0,  105, -1, 1,  2,  0,   -1, -1, -1, 108, -1, 1,  2,  135, -1, 0,  1,
    136, -1, 0,  1,  137, -1, 2,  0,  110, -1, 2,  0,  109, -1, 1,  2,  0,   -1, -1, -1,
    144, -1, 1,  2,  171, -1, 0,  1,  172, -1, 0,  1,  173, -1, 2,  0,  146, -1, 2,  0,
    145, -1, 1,  2,  0,   -1, -1, -1, 148, -1, 1,  2,  175, -1, 0,  1,  176, -1, 0,  1,
    177, -1, 2,  0,  150, -1, 2,  0,  149, -1, 1,  2,  0,   -1, -1, -1, 152, -1, 1,  2,
    179, -1, 0,  1,  180, -1, 0,  1,  181, -1, 2,  0,  154, -1, 2,  0,  153, -1, 1,  2,
    0,   -1, -1, -1, 156, -1, 1,  2,  183, -1, 0,  1,  184, -1, 0,  1,  185, -1, 2,  0,
    158, -1, 2,  0,  157, -1, 1,  2,  0,   -1, -1, -1, 160, -1, 1,  2,  187, -1, 0,  1,
    188, -1, 0,  1,  189, -1, 2,  0,  162, -1, 2,  0,  161, -1, 1,  2,  0,   -1, -1, -1,
    164, -1, 1,  2,  191, -1, 0,  1,  192, -1, 0,  1,  193, -1, 2,  0,  166, -1, 2,  0,
    165, -1, 1,  2,  0,   -1, -1, -1, 200, -1, 1,  2,  227, -1, 0,  1,  228, -1, 0,  1,
    229, -1, 2,  0,  202, -1, 2,  0,  201, -1, 1,  2,  0,   -1, -1, -1, 204, -1, 1,  2,
    231, -1, 0,  1,  232, -1, 0,  1,  233, -1, 2,  0,  206, -1, 2,  0,  205, -1, 1,  2,
    0,   -1, -1, -1, 208, -1, 1,  2,  235, -1, 0,  1,  236, -1, 0,  1,  237, -1, 2,  0,
    210, -1, 2,  0,  209, -1, 1,  2,  0,   -1, -1, -1, 212, -1, 1,  2,  239, -1, 0,  1,
    240, -1, 0,  1,  241, -1, 2,  0,  214, -1, 2,  0,  213, -1, 1,  2,  0,   -1, -1, -1,
    216, -1, 1,  2,  243, -1, 0,  1,  244, -1, 0,  1,  245, -1, 2,  0,  218, -1, 2,  0,
    217, -1, 1,  2,  0,   -1, -1, -1, 220, -1, 1,  2,  247, -1, 0,  1,  248, -1, 0,  1,
    249, -1, 2,  0,  222, -1, 2,  0,  221, -1, 1,  2,  0,   -1, -1, -1, 256, -1, 1,  2,
    283, -1, 0,  1,  284, -1, 0,  1,  285, -1, 2,  0,  258, -1, 2,  0,  257, -1, 1,  2,
    0,   -1, -1, -1, 260, -1, 1,  2,  287, -1, 0,  1,  288, -1, 0,  1,  289, -1, 2,  0,
    262, -1, 2,  0,  261, -1, 1,  2,  0,   -1, -1, -1, 264, -1, 1,  2,  291, -1, 0,  1,
    292, -1, 0,  1,  293, -1, 2,  0,  266, -1, 2,  0,  265, -1, 1,  2,  0,   -1, -1, -1,
    268, -1, 1,  2,  295, -1, 0,  1,  296, -1, 0,  1,  297, -1, 2,  0,  270, -1, 2,  0,
    269, -1, 1,  2,  0,   -1, -1, -1, 272, -1, 1,  2,  299, -1, 0,  1,  300, -1, 0,  1,
    301, -1, 2,  0,  274, -1, 2,  0,  273, -1, 1,  2,  0,   -1, -1, -1, 276, -1, 1,  2,
    303, -1, 0,  1,  304, -1, 0,  1,  305, -1, 2,  0,  278, -1, 2,  0,  277, -1, 1,  2,
    0,   -1, -1, -1, 312, -1, 1,  2,  339, -1, 0,  1,  340, -1, 0,  1,  341, -1, 2,  0,
    314, -1, 2,  0,  313, -1, 1,  2,  0,   -1, -1, -1, 316, -1, 1,  2,  343, -1, 0,  1,
    344, -1, 0,  1,  345, -1, 2,  0,  318, -1, 2,  0,  317, -1, 1,  2,  0,   -1, -1, -1,
    320, -1, 1,  2,  347, -1, 0,  1,  348, -1, 0,  1,  349, -1, 2,  0,  322, -1, 2,  0,
    321, -1, 1,  2,  0,   -1, -1, -1, 324, -1, 1,  2,  351, -1, 0,  1,  352, -1, 0,  1,
    353, -1, 2,  0,  326, -1, 2,  0,  325, -1, 1,  2,  0,   -1, -1, -1, 328, -1, 1,  2,
    355, -1, 0,  1,  356, -1, 0,  1,  357, -1, 2,  0,  330, -1, 2,  0,  329, -1, 1,  2,
    0,   -1, -1, -1, 332, -1, 1,  2,  359, -1, 0,  1,  360, -1, 0,  1,  361, -1, 2,  0,
    334, -1, 2,  0,  333, -1, 1,  2};
const uint32 IntersectionTestBumpsPairHits[] = {
    0u,   1u,   24u,  25u,  3u,   2u,   4u,   5u,   26u,  27u,  7u,   6u,   8u,   9u,   28u,  29u,
    11u,  10u,  12u,  13u,  30u,  31u,  15u,  14u,  16u,  17u,  32u,  33u,  19u,  18u,  20u,  21u,
    34u,  35u,  23u,  22u,  36u,  37u,  60u,  61u,  39u,  38u,  40u,  41u,  62u,  63u,  43u,  42u,
    44u,  45u,  64u,  65u,  47u,  46u,  48u,  49u,  66u,  67u,  51u,  50u,  52u,  53u,  68u,  69u,
    55u,  54u,  56u,  57u,  70u,  71u,  59u,  58u,  72u,  73u,  96u,  97u,  75u,  74u,  76u,  77u,
    98u,  99u,  79u,  78u,  80u,  81u,  100u, 101u, 83u,  82u,  84u,  85u,  102u, 103u, 87u,  86u,
    88u,  89u,  104u, 105u, 91u,  90u,  92u,  93u,  106u, 107u, 95u,  94u,  108u, 109u, 132u, 133u,
    111u, 110u, 112u, 113u, 134u, 135u, 115u, 114u, 116u, 117u, 136u, 137u, 119u, 118u, 120u, 121u,
    138u, 139u, 123u, 122u, 124u, 125u, 140u, 141u, 127u, 126u, 128u, 129u, 142u, 143u, 131u, 130u,
    144u, 145u, 168u, 169u, 147u, 146u, 148u, 149u, 170u, 171u, 151u, 150u, 152u, 153u, 172u, 173u,
    155u, 154u, 156u, 157u, 174u, 175u, 159u, 158u, 160u, 161u, 176u, 177u, 163u, 162u, 164u, 165u,
    178u, 179u, 167u, 166u, 180u, 181u, 204u, 205u, 183u, 182u, 184u, 185u, 206u, 207u, 187u, 186u,
    188u, 189u, 208u, 209u, 191u, 190u, 192u, 193u, 210u, 211u, 195u, 194u, 196u, 197u, 212u, 213u,
    199u, 198u, 200u, 201u, 214u, 215u, 203u, 202u};
const uint8 IntersectionTestBumpsPairHitFlips[] = {
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
const uint32 IntersectionTestBumpsVertexColors[] = {
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 2u,         2u,
    0u, 0u, 4u,          4u,          0u, 0u, 8u,         8u,
    0u, 0u, 16u,         16u,         0u, 0u, 32u,        32u,
    0u, 0u, 64u,         64u,         0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 128u,        128u,        0u, 0u, 256u,       256u,
    0u, 0u, 512u,        512u,        0u, 0u, 1024u,      1024u,
    0u, 0u, 2048u,       2048u,       0u, 0u, 4096u,      4096u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 8192u,      8192u,
    0u, 0u, 16384u,      16384u,      0u, 0u, 32768u,     32768u,
    0u, 0u, 65536u,      65536u,      0u, 0u, 131072u,    131072u,
    0u, 0u, 262144u,     262144u,     0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 524288u,     524288u,     0u, 0u, 1048576u,   1048576u,
    0u, 0u, 2097152u,    2097152u,    0u, 0u, 4194304u,   4194304u,
    0u, 0u, 8388608u,    8388608u,    0u, 0u, 16777216u,  16777216u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 33554432u,  33554432u,
    0u, 0u, 67108864u,   67108864u,   0u, 0u, 134217728u, 134217728u,
    0u, 0u, 268435456u,  268435456u,  0u, 0u, 536870912u, 536870912u,
    0u, 0u, 1073741824u, 1073741824u, 0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 2147483648u, 2147483648u, 0u, 0u, 2u,         2u,
    0u, 0u, 4u,          4u,          0u, 0u, 8u,         8u,
    0u, 0u, 16u,         16u,         0u, 0u, 32u,        32u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u,
    0u, 0u, 0u,          0u,          0u, 0u, 0u,         0u};
const uint32 IntersectionTestBumpsTriangleColors[] = {
    4294967294u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u,          0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};

IntersectionTestExpected IntersectionTestBumpsExpected() noexcept {
    IntersectionTestExpected e;
    e.pairs = Span<const int32>(IntersectionTestBumpsPairs, 360);
    e.sections = Span<const int32>(IntersectionTestBumpsSections, 1008);
    e.pairHits = Span<const uint32>(IntersectionTestBumpsPairHits, 216);
    e.pairHitFlips = Span<const uint8>(IntersectionTestBumpsPairHitFlips, 216);
    e.vertexColors = Span<const uint32>(IntersectionTestBumpsVertexColors, 456);
    e.triangleColors = Span<const uint32>(IntersectionTestBumpsTriangleColors, 786);
    e.contours = true;
    return e;
}

const Vec3 IntersectionTestBoundaryApplyP[] = {Vec3(-0.0199999996f, -0.0195000004f, 0.0199999996f),
                                               Vec3(1.0f, 0.0195000004f, -0.0199999996f),
                                               Vec3(2.01999998f, 0.00650000013f, 0.0f),
                                               Vec3(2.99000001f, -0.00650000013f, 0.0199999996f),
                                               Vec3(4.01000023f, -0.0195000004f, -0.0199999996f),
                                               Vec3(4.98000002f, 0.0195000004f, 0.0f),
                                               Vec3(0.0f, 1.00650001f, 0.0199999996f),
                                               Vec3(1.01999998f, 0.993499994f, -0.0199999996f),
                                               Vec3(1.99000001f, 0.980499983f, 0.0f),
                                               Vec3(3.00999999f, 1.01950002f, 0.0199999996f),
                                               Vec3(3.98000002f, 1.00650001f, -0.0199999996f),
                                               Vec3(5.0f, 0.993499994f, 0.0f),
                                               Vec3(1.56649995f, -0.719500005f, -0.629999995f),
                                               Vec3(1.57099998f, 0.469499975f, -0.669999957f),
                                               Vec3(1.63150001f, 1.80649996f, -0.649999976f),
                                               Vec3(1.59399998f, -0.706499994f, 0.719999969f),
                                               Vec3(1.64849997f, 0.430500001f, 0.680000007f),
                                               Vec3(1.70899999f, 1.81949997f, 0.699999988f)};
const uint32 IntersectionTestBoundaryApplyBits[] = {
    0xbca3d70au, 0xbc9fbe77u, 0x3ca3d70au, 0x3f800000u, 0x3c9fbe77u, 0xbca3d70au, 0x400147aeu,
    0x3bd4ffc2u, 0x00000000u, 0x403f5c29u, 0xbbd4fdf4u, 0x3ca3d70au, 0x408051ecu, 0xbc9fbe77u,
    0xbca3d70au, 0x409f5c29u, 0x3c9fbe77u, 0x00000000u, 0x00000000u, 0x3f80d4feu, 0x3ca3d70au,
    0x3f828f5cu, 0x3f7e5607u, 0xbca3d70au, 0x3ffeb852u, 0x3f7b020eu, 0x00000000u, 0x4040a3d7u,
    0x3f827efau, 0x3ca3d70au, 0x407eb852u, 0x3f80d4feu, 0xbca3d70au, 0x40a00000u, 0x3f7e5604u,
    0x00000000u, 0x3fc88312u, 0xbf383127u, 0xbf2147aeu, 0x3fc91687u, 0x3ef06245u, 0xbf2b851eu,
    0x3fd0d4feu, 0x3fe73b63u, 0xbf266666u, 0x3fcc0831u, 0xbf34dd31u, 0x3f3851ebu, 0x3fd3020cu,
    0x3edc6a77u, 0x3f2e147bu, 0x3fdac083u, 0x3fe8e560u, 0x3f333333u};
// 같은 경우를 m = −0.3으로 적용한 값이다(Δ 방향이 뒤집힌다 — numpy float32 독립 모사).
const uint32 IntersectionTestBoundaryNegativeApplyBits[] = {
    0xbca3d70au, 0xbc9fbe77u, 0x3ca3d70au, 0x3f800000u, 0x3c9fbe77u, 0xbca3d70au, 0x400147aeu,
    0x3bd4fc26u, 0x00000000u, 0x403f5c29u, 0xbbd4fdf4u, 0x3ca3d70au, 0x408051ecu, 0xbc9fbe77u,
    0xbca3d70au, 0x409f5c29u, 0x3c9fbe77u, 0x00000000u, 0x00000000u, 0x3f80d4feu, 0x3ca3d70au,
    0x3f828f5cu, 0x3f7e5601u, 0xbca3d70au, 0x3ffeb852u, 0x3f7b020au, 0x00000000u, 0x4040a3d7u,
    0x3f827efau, 0x3ca3d70au, 0x407eb852u, 0x3f80d4feu, 0xbca3d70au, 0x40a00000u, 0x3f7e5604u,
    0x00000000u, 0x3fc88312u, 0xbf383127u, 0xbf2147aeu, 0x3fc91687u, 0x3ef06255u, 0xbf2b851eu,
    0x3fd0d4feu, 0x3fe73b65u, 0xbf266666u, 0x3fcc0831u, 0xbf34dd2du, 0x3f3851ebu, 0x3fd3020cu,
    0x3edc6a87u, 0x3f2e147bu, 0x3fdac083u, 0x3fe8e560u, 0x3f333333u};
const Vec3 IntersectionTestLoopApplyP[] = {Vec3(-0.0199999996f, -0.0195000004f, 0.0199999996f),
                                           Vec3(1.0f, -0.980499983f, -0.0199999996f),
                                           Vec3(2.01999998f, 0.00650000013f, 0.0f),
                                           Vec3(0.99000001f, 0.993499994f, 0.0199999996f),
                                           Vec3(1.21000004f, 0.0804999992f, -1.01999998f),
                                           Vec3(0.980000019f, -0.0804999992f, 1.0f)};
const uint32 IntersectionTestLoopApplyBits[] = {
    0xbca3d70au, 0xbc9fbe77u, 0x3ca3d70au, 0x3f800000u, 0xbf7b020cu, 0xbca3d70au,
    0x400147aeu, 0x3bd4fdf4u, 0x00000000u, 0x3f7d70a4u, 0x3f7e5604u, 0x3ca3d70au,
    0x3f9ae148u, 0x3da4dd2fu, 0xbf828f5cu, 0x3f7ae148u, 0xbda4dd2fu, 0x3f800000u};
const uint32 IntersectionTestSpringConstraints[] = {
    14u, 24u, 25u, 27u, 14u, 25u, 26u, 28u, 33u, 30u, 31u, 32u, 34u, 30u, 31u, 32u, 38u, 30u,
    31u, 32u, 39u, 30u, 31u, 32u, 35u, 30u, 31u, 32u, 40u, 30u, 31u, 32u, 36u, 30u, 31u, 32u,
    41u, 30u, 31u, 32u, 37u, 30u, 31u, 32u, 42u, 30u, 31u, 32u, 43u, 30u, 31u, 32u, 44u, 30u,
    31u, 32u, 45u, 30u, 31u, 32u, 46u, 30u, 31u, 32u, 47u, 30u, 31u, 32u, 48u, 30u, 31u, 32u,
    49u, 30u, 31u, 32u, 50u, 30u, 31u, 32u, 51u, 30u, 31u, 32u, 52u, 30u, 31u, 32u, 53u, 30u,
    31u, 32u, 54u, 30u, 31u, 32u, 55u, 30u, 31u, 32u, 56u, 30u, 31u, 32u, 57u, 30u, 31u, 32u};
const uint32 IntersectionTestSpringBarys[] = {
    0x00000000u, 0x3f0d5cceu, 0x3ee54665u, 0x3f0115d6u, 0x00000000u, 0x3efdd455u, 0x3f452d49u,
    0x3de88fd2u, 0x3dee05e9u, 0x3f3f7ceeu, 0x3e0b0954u, 0x3dee05e9u, 0x3f3f7ceeu, 0x3de88fd2u,
    0x3e0dc460u, 0x3f39cc93u, 0x3e0b0954u, 0x3e0dc460u, 0x3f39cc93u, 0x3e21cabfu, 0x3dee05e9u,
    0x3f341c38u, 0x3e21cabfu, 0x3e0dc460u, 0x3f341c38u, 0x3e388c2cu, 0x3dee05e9u, 0x3f2e6bddu,
    0x3e388c2cu, 0x3e0dc460u, 0x3f2e6bddu, 0x3e4f4d99u, 0x3dee05e9u, 0x3f28bb82u, 0x3e4f4d99u,
    0x3e0dc460u, 0x3f39cc93u, 0x3de88fd2u, 0x3e2485ccu, 0x3f341c38u, 0x3e0b0954u, 0x3e2485ccu,
    0x3f2e6bddu, 0x3e21cabfu, 0x3e2485ccu, 0x3f28bb82u, 0x3e388c2cu, 0x3e2485ccu, 0x3f230b27u,
    0x3e4f4d99u, 0x3e2485ccu, 0x3f341c38u, 0x3de88fd2u, 0x3e3b4739u, 0x3f2e6bddu, 0x3e0b0954u,
    0x3e3b4739u, 0x3f28bb82u, 0x3e21cabfu, 0x3e3b4739u, 0x3f230b27u, 0x3e388c2cu, 0x3e3b4739u,
    0x3f1d5accu, 0x3e4f4d99u, 0x3e3b4739u, 0x3f2e6bddu, 0x3de88fd2u, 0x3e5208a5u, 0x3f28bb82u,
    0x3e0b0954u, 0x3e5208a5u, 0x3f230b27u, 0x3e21cabfu, 0x3e5208a5u, 0x3f1d5accu, 0x3e388c2cu,
    0x3e5208a5u, 0x3f17aa71u, 0x3e4f4d99u, 0x3e5208a5u};
const uint8 IntersectionTestSpringFlips[] = {0u, 0u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u,
                                             3u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u};
const Vec3 IntersectionTestSpringP[] = {Vec3(-0.0599999987f, 0.0299999993f, -0.00999999978f),
                                        Vec3(1.03999996f, -1.01499999f, 0.00999999978f),
                                        Vec3(2.0f, 0.0149999997f, 0.0f),
                                        Vec3(0.959999979f, 0.970000029f, -0.00999999978f),
                                        Vec3(1.25999999f, 0.100000001f, -0.99000001f),
                                        Vec3(1.01999998f, -0.0700000003f, 1.0f),
                                        Vec3(2.43000007f, -0.0149999997f, -0.00999999978f),
                                        Vec3(3.3900001f, -0.985000014f, 0.00999999978f),
                                        Vec3(4.48999977f, -0.0299999993f, 0.0f),
                                        Vec3(3.45000005f, 1.0f, -0.00999999978f),
                                        Vec3(3.61000013f, 0.129999995f, -0.99000001f),
                                        Vec3(3.50999999f, -0.115000002f, 1.0f),
                                        Vec3(0.0199999996f, 10.0150003f, -0.00999999978f),
                                        Vec3(0.980000019f, 9.97000027f, 0.00999999978f),
                                        Vec3(1.94000006f, 10.0f, 0.0f),
                                        Vec3(3.03999996f, 10.0299997f, -0.00999999978f),
                                        Vec3(4.0f, 9.98499966f, 0.00999999978f),
                                        Vec3(4.96000004f, 10.0150003f, 0.0f),
                                        Vec3(0.0599999987f, 10.9700003f, -0.00999999978f),
                                        Vec3(1.01999998f, 11.0f, 0.00999999978f),
                                        Vec3(1.98000002f, 11.0299997f, 0.0f),
                                        Vec3(2.94000006f, 10.9849997f, -0.00999999978f),
                                        Vec3(4.03999996f, 11.0150003f, 0.00999999978f),
                                        Vec3(5.0f, 10.9700003f, 0.0f),
                                        Vec3(1.50650001f, 9.30000019f, -0.659999967f),
                                        Vec3(1.64099991f, 10.4799995f, -0.639999986f),
                                        Vec3(1.6415f, 11.7849998f, -0.649999976f),
                                        Vec3(1.59399998f, 9.31500053f, 0.689999998f),
                                        Vec3(1.58850002f, 10.4200001f, 0.709999979f),
                                        Vec3(1.72899997f, 11.8000002f, 0.699999988f),
                                        Vec3(-5.0f, 15.0299997f, -0.00999999978f),
                                        Vec3(39.9599991f, 14.9849997f, 0.00999999978f),
                                        Vec3(-4.94000006f, 60.0149994f, 0.0f),
                                        Vec3(0.129999995f, 20.1999989f, -0.50999999f),
                                        Vec3(1.09000003f, 20.2299995f, -0.49000001f),
                                        Vec3(2.04999995f, 20.2600002f, -0.5f),
                                        Vec3(3.14999986f, 20.2150002f, -0.50999999f),
                                        Vec3(4.11000013f, 20.2449989f, -0.49000001f),
                                        Vec3(0.0700000003f, 21.1999989f, -0.5f),
                                        Vec3(1.16999996f, 21.2299995f, -0.50999999f),
                                        Vec3(2.12999988f, 21.2600002f, -0.49000001f),
                                        Vec3(3.08999991f, 21.2150002f, -0.5f),
                                        Vec3(4.05000019f, 21.2449989f, -0.50999999f),
                                        Vec3(0.150000006f, 22.1999989f, -0.49000001f),
                                        Vec3(1.11000001f, 22.2299995f, -0.5f),
                                        Vec3(2.06999993f, 22.2600002f, 0.49000001f),
                                        Vec3(3.16999984f, 22.2150002f, -0.49000001f),
                                        Vec3(4.13000011f, 22.2449989f, -0.5f),
                                        Vec3(0.0900000036f, 23.1999989f, -0.50999999f),
                                        Vec3(1.05000007f, 23.2299995f, -0.49000001f),
                                        Vec3(2.14999986f, 23.2600002f, -0.5f),
                                        Vec3(3.1099999f, 23.2150002f, -0.50999999f),
                                        Vec3(4.07000017f, 23.2449989f, -0.49000001f),
                                        Vec3(0.170000002f, 24.1999989f, -0.5f),
                                        Vec3(1.13f, 24.2299995f, -0.50999999f),
                                        Vec3(2.08999991f, 24.2600002f, -0.49000001f),
                                        Vec3(3.04999995f, 24.2150002f, -0.5f),
                                        Vec3(4.1500001f, 24.2449989f, -0.50999999f)};
const uint32 IntersectionTestSpringApplyBits[] = {
    0xbd75c28fu, 0x3cf5c28fu, 0xbc23d70au, 0x3f851eb8u, 0xbf81eb85u, 0x3c23d70au, 0x40000000u,
    0x3c75c28fu, 0x00000000u, 0x3f75c28fu, 0x3f7851ecu, 0xbc23d70au, 0x3fa147aeu, 0x3dcccccdu,
    0xbf7d70a4u, 0x3f828f5cu, 0xbd8f5c29u, 0x3f800000u, 0x401b851fu, 0xbc75c28fu, 0xbc23d70au,
    0x4058f5c3u, 0xbf7c28f6u, 0x3c23d70au, 0x408fae14u, 0xbcf5c28fu, 0x00000000u, 0x405ccccdu,
    0x3f800000u, 0xbc23d70au, 0x40670a3eu, 0x3e051eb8u, 0xbf7d70a4u, 0x4060a3d7u, 0xbdeb851fu,
    0x3f800000u, 0x3ca3d70au, 0x41203d71u, 0xbc23d70au, 0x3f7ae148u, 0x411f851fu, 0x3c23d70au,
    0x3ffcb36du, 0x412014e4u, 0x3bb2d765u, 0x40428f5cu, 0x41207ae1u, 0xbc23d70au, 0x40800000u,
    0x411fc28fu, 0x3c23d70au, 0x409eb852u, 0x41203d71u, 0x00000000u, 0x3d75c28fu, 0x412f851fu,
    0xbc23d70au, 0x3f828f5cu, 0x41300000u, 0x3c23d70au, 0x3ffd70a4u, 0x41307ae1u, 0x00000000u,
    0x403c28f6u, 0x412fc28fu, 0xbc23d70au, 0x408147aeu, 0x41303d71u, 0x3c23d70au, 0x40a00000u,
    0x412f851fu, 0x00000000u, 0x3fc0d4feu, 0x4114cccdu, 0xbf28f5c2u, 0x3fcfb082u, 0x4127a0deu,
    0xbf249094u, 0x3fd21cacu, 0x413c8f5cu, 0xbf266666u, 0x3fcaa2dcu, 0x4114f137u, 0x3f307370u,
    0x3fcab393u, 0x4126c9acu, 0x3f3546d2u, 0x3fdd4fdfu, 0x413ccccdu, 0x3f333333u, 0xc0a0008eu,
    0x41707abeu, 0x3e11e927u, 0x421fd706u, 0x416fc287u, 0x3d39cde8u, 0xc09e149du, 0x42700f5au,
    0x3d1349f9u, 0x3e051eb8u, 0x41a19999u, 0xbf028f5cu, 0x3f8b851fu, 0x41a1d70au, 0xbefae148u,
    0x40033333u, 0x41a2147bu, 0xbf000000u, 0x40499999u, 0x41a1b852u, 0xbf028f5cu, 0x4083851fu,
    0x41a1f5c2u, 0xbefae148u, 0x3d8f5c29u, 0x41a99999u, 0xbf000000u, 0x3f95c28fu, 0x41a9d70au,
    0xbf028f5cu, 0x400851ebu, 0x41aa147bu, 0xbefae148u, 0x4045c28fu, 0x41a9b852u, 0xbf000000u,
    0x4081999au, 0x41a9f5c2u, 0xbf028f5cu, 0x3e19999au, 0x41b19999u, 0xbefae148u, 0x3f8e147bu,
    0x41b1d70au, 0xbf000000u, 0x40047c83u, 0x41b21495u, 0x3e8849b8u, 0x404ae147u, 0x41b1b852u,
    0xbefae148u, 0x408428f6u, 0x41b1f5c2u, 0xbf000000u, 0x3db851ecu, 0x41b99999u, 0xbf028f5cu,
    0x3f866667u, 0x41b9d70au, 0xbefae148u, 0x40099999u, 0x41ba147bu, 0xbf000000u, 0x40470a3du,
    0x41b9b852u, 0xbf028f5cu, 0x40823d71u, 0x41b9f5c2u, 0xbefae148u, 0x3e2e147bu, 0x41c19999u,
    0xbf000000u, 0x3f90a3d7u, 0x41c1d70au, 0xbf028f5cu, 0x4005c28fu, 0x41c2147bu, 0xbefae148u,
    0x40433333u, 0x41c1b852u, 0xbf000000u, 0x4084cccdu, 0x41c1f5c2u, 0xbf028f5cu};

IntersectionTestCase IntersectionTestSimpleCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestSimplePositions, 74),
                                Span<const float>(IntersectionTestSimpleInverseMasses, 74),
                                Span<const uint32>(IntersectionTestSimpleTriangles, 312)};
}

IntersectionTestCase IntersectionTestBoundaryCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestBoundaryPositions, 18),
                                Span<const float>(IntersectionTestBoundaryInverseMasses, 18),
                                Span<const uint32>(IntersectionTestBoundaryTriangles, 42)};
}

IntersectionTestCase IntersectionTestBoundaryEqualCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestBoundaryEqualPositions, 18),
                                Span<const float>(IntersectionTestBoundaryEqualInverseMasses, 18),
                                Span<const uint32>(IntersectionTestBoundaryEqualTriangles, 42)};
}

IntersectionTestCase IntersectionTestLoopCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestLoopPositions, 6),
                                Span<const float>(IntersectionTestLoopInverseMasses, 6),
                                Span<const uint32>(IntersectionTestLoopTriangles, 12)};
}

IntersectionTestCase IntersectionTestOpenCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestOpenPositions, 6),
                                Span<const float>(IntersectionTestOpenInverseMasses, 6),
                                Span<const uint32>(IntersectionTestOpenTriangles, 9)};
}

IntersectionTestCase IntersectionTestOctahedronCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestOctahedronPositions, 9),
                                Span<const float>(IntersectionTestOctahedronInverseMasses, 9),
                                Span<const uint32>(IntersectionTestOctahedronTriangles, 27)};
}

IntersectionTestCase IntersectionTestBumpsCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestBumpsPositions, 228),
                                Span<const float>(IntersectionTestBumpsInverseMasses, 228),
                                Span<const uint32>(IntersectionTestBumpsTriangles, 1179)};
}

IntersectionTestCase IntersectionTestTinyCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestTinyPositions, 6),
                                Span<const float>(IntersectionTestTinyInverseMasses, 6),
                                Span<const uint32>(IntersectionTestTinyTriangles, 6)};
}

IntersectionTestCase IntersectionTestKinematicCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestKinematicPositions, 74),
                                Span<const float>(IntersectionTestKinematicInverseMasses, 74),
                                Span<const uint32>(IntersectionTestKinematicTriangles, 312)};
}

IntersectionTestCase IntersectionTestSpringCase() noexcept {
    return IntersectionTestCase{Span<const Vec3>(IntersectionTestSpringPositions, 58),
                                Span<const float>(IntersectionTestSpringInverseMasses, 58),
                                Span<const uint32>(IntersectionTestSpringTriangles, 165)};
}

// 단계 함수 시험용 입자 상태와 천 하나(LOD 하나 — [0, count) 구간)다. 공기·감쇠·마찰은 0이고
// 자기 충돌(collision spring)·엉킴 풀기가 켜져 있다.
struct IntersectionTestDirect {
    IntersectionTestDirect(Allocator& allocator, ClothingData& data) noexcept
        : state(allocator), cloth(allocator), mesh(allocator) {
        data.config.dampingCoefficient = 0.0f;
        data.config.drag = ClothWeightedValue{0.0f, 0.0f};
        data.config.lift = ClothWeightedValue{0.0f, 0.0f};
        data.config.pressure = ClothWeightedValue{0.0f, 0.0f};
        data.config.frictionCoefficient = 0.0f;
        data.config.collisionThickness = 0.0f;
        data.config.useSelfCollisions = true;
        data.config.useSelfIntersections = true;
        data.config.selfCollisionThickness = IntersectionTestThickness;
        data.config.selfCollisionFriction = IntersectionTestFriction;
        cloth.data = &data;
    }

    // 입자를 놓고(x = p = 보간 애니메이션 위치) LOD를 만든다(v = 0). offset이 0이 아니면 앞에 고정
    // 입자 offset개를 멀리 두고 LOD가 그 뒤에서 시작한다.
    bool Init(Allocator& allocator, const IntersectionTestCase& input, uint32 offset = 0) noexcept {
        const usize count = input.positions.Size() + offset;
        Array<Vec3>* const vectors[] = {&state.x,
                                        &state.v,
                                        &state.p,
                                        &state.animPositions,
                                        &state.oldAnimPositions,
                                        &state.interpolatedAnimPositions,
                                        &state.animNormals,
                                        &state.oldAnimNormals,
                                        &state.interpolatedAnimNormals,
                                        &state.animVelocities,
                                        &state.normals};
        for (Array<Vec3>* values : vectors) {
            if (!values->TryResize(count)) {
                return false;
            }

            for (Vec3& value : *values) {
                value = Vec3(0.0f, 0.0f, 0.0f);
            }
        }

        if (!state.m.TryResize(count) || !state.invM.TryResize(count)) {
            return false;
        }

        for (usize i = 0; i < offset; ++i) {
            const Vec3 far(-1000.0f - static_cast<float>(i), 0.0f, 0.0f);
            state.x[i] = far;
            state.p[i] = far;
            state.interpolatedAnimPositions[i] = far;
            state.invM[i] = 0.0f;
            state.m[i] = 0.0f;
        }

        for (usize i = 0; i < input.positions.Size(); ++i) {
            const usize particle = offset + i;
            state.x[particle] = input.positions[i];
            state.p[particle] = input.positions[i];
            state.interpolatedAnimPositions[particle] = input.positions[i];
            state.invM[particle] = input.inverseMasses[i];
            state.m[particle] =
                input.inverseMasses[i] != 0.0f ? 1.0f / input.inverseMasses[i] : 0.0f;
        }

        auto lod = cloth.lods.TryEmplaceBack(allocator);
        if (!lod) {
            return false;
        }

        lod.Value()->offset = offset;
        lod.Value()->count = static_cast<uint32>(input.positions.Size());
        if (!lod.Value()->triangles.TryAppend(input.triangles)) {
            return false;
        }

        return cloth_solver::BuildLodVelocityField(*lod.Value(), mesh).IsOk() &&
               cloth_solver::BuildLodCollisionSprings(state, *lod.Value(), cloth.data->config,
                                                      allocator)
                   .IsOk() &&
               cloth_solver::BuildLodSelfIntersections(*lod.Value(), cloth.data->config, allocator)
                   .IsOk();
    }

    ClothCollisionSprings& Springs() noexcept {
        return cloth.lods[0].collisionSprings;
    }

    ClothSelfIntersections& Intersections() noexcept {
        return cloth.lods[0].selfIntersections;
    }

    // collision spring init(해시 → 교차 분석 → 제약 찾기)을 부른다.
    Result<void> InitSprings() noexcept {
        ClothSolverLod& lod = cloth.lods[0];
        return cloth_solver::InitCollisionSprings(state, lod.collisionSprings,
                                                  lod.selfIntersections, lod.offset, lod.count);
    }

    ClothSolverState state;
    ClothSolverCloth cloth;
    ClothSimMesh mesh;
};

// 분석 결과가 기대값과 같은지 본다.
void IntersectionTestCheck(const ClothSelfIntersections& intersections,
                           const IntersectionTestExpected& expected) noexcept {
    if (expected.hits) {
        REQUIRE(intersections.hitCount == expected.hitEdges.Size());
        for (usize h = 0; h < expected.hitEdges.Size(); ++h) {
            CHECK(intersections.hitEdges[h] == expected.hitEdges[h]);
            CHECK(intersections.hitFaces[h] == expected.hitFaces[h]);
            CHECK(IntersectionTestSameVec(intersections.hitCoordinates[h],
                                          expected.hitBits.Data() + h * 6));
            CHECK(IntersectionTestSameVec(intersections.hitNormals[h],
                                          expected.hitBits.Data() + h * 6 + 3));
        }
    }

    if (!expected.pairs.IsEmpty()) {
        REQUIRE(intersections.pairCount * IntersectionTestPairValence == expected.pairs.Size());
        for (usize k = 0; k < expected.pairs.Size(); ++k) {
            CHECK(intersections.pairs[k] == expected.pairs[k]);
        }

        REQUIRE(intersections.sectionCount * IntersectionTestSectionValence ==
                expected.sections.Size());
        for (usize k = 0; k < expected.sections.Size(); ++k) {
            CHECK(intersections.sections[k] == expected.sections[k]);
        }

        REQUIRE(intersections.pairHitCount == expected.pairHits.Size());
        for (usize k = 0; k < expected.pairHits.Size(); ++k) {
            CHECK(intersections.pairHits[k] == expected.pairHits[k]);
            CHECK(intersections.pairHitFlips[k] == expected.pairHitFlips[k]);
        }
    }

    if (!expected.vertexColors.IsEmpty()) {
        REQUIRE(intersections.vertexContours.Size() * 2 == expected.vertexColors.Size());
        for (usize i = 0; i < intersections.vertexContours.Size(); ++i) {
            CHECK(intersections.vertexContours[i] == expected.vertexColors[i * 2]);
            CHECK(intersections.vertexColors[i] == expected.vertexColors[i * 2 + 1]);
        }

        REQUIRE(intersections.triangleContours.Size() * 2 == expected.triangleColors.Size());
        for (usize j = 0; j < intersections.triangleContours.Size(); ++j) {
            CHECK(intersections.triangleContours[j] == expected.triangleColors[j * 2]);
            CHECK(intersections.triangleColors[j] == expected.triangleColors[j * 2 + 1]);
        }
    }

    if (expected.contours) {
        REQUIRE(intersections.contourCount * IntersectionTestContourValence ==
                expected.contourVertices.Size());
        for (usize k = 0; k < expected.contourVertices.Size(); ++k) {
            CHECK(intersections.contourVertices[k] == expected.contourVertices[k]);
        }

        for (usize k = 0; k < intersections.contourCount; ++k) {
            CHECK(IntersectionTestSameVec(intersections.contourGradients[k],
                                          expected.gradientBits.Data() + k * 3));
        }
    }
}

// 경우 하나를 init해 기대값과 대조한다.
void IntersectionTestRunCase(const IntersectionTestCase& input,
                             const IntersectionTestExpected& expected) noexcept {
    SystemAllocator allocator;
    ClothingData data(allocator);
    IntersectionTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, input));
    REQUIRE(direct.InitSprings());
    IntersectionTestCheck(direct.Intersections(), expected);
    // 다시 부르면 같은 결과다(앞 substep 자료를 비운다).
    REQUIRE(direct.InitSprings());
    IntersectionTestCheck(direct.Intersections(), expected);
}

// Cloth 범주 Warning template을 센다.
class IntersectionTestLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 160;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != StringView("Cloth") || count >= MaxRecords) {
            return Result<void>::Success();
        }

        levels[count] = event.level;
        const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                ? event.messageTemplate.ByteCount()
                                : TextBytes - 1;
        memcpy(templates[count], event.messageTemplate.Data(), bytes);
        templates[count][bytes] = 0;
        ++count;
        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct IntersectionTestLogs {
    IntersectionTestLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    IntersectionTestLogCapture capture;
    LogSystem logs;
    LogInstallScope installed{logs};
};

// 입자 위치·sim 삼각형·MaxDistance로 천 자료를 만든다(뼈 하나, 공기·감쇠·압력 0, 자기 충돌·엉킴
// 풀기 켬). 두께는 thickness다.
bool IntersectionTestClothData(ClothingData& data, Allocator& allocator, Span<const Vec3> positions,
                               Span<const uint32> indices, Span<const float> maxDistances,
                               float thickness) noexcept {
    data.config.dampingCoefficient = 0.0f;
    data.config.pressure = ClothWeightedValue{0.0f, 0.0f};
    data.config.drag = ClothWeightedValue{0.0f, 0.0f};
    data.config.lift = ClothWeightedValue{0.0f, 0.0f};
    data.config.useSelfCollisions = true;
    data.config.useSelfIntersections = true;
    data.config.selfCollisionThickness = thickness;
    if (!data.usedBoneIndices.TryPushBack(0)) {
        return false;
    }

    auto lod = data.lods.TryEmplaceBack(allocator);
    if (!lod) {
        return false;
    }

    ClothSimMesh& mesh = lod.Value()->simMesh;
    auto distances = mesh.weightMaps.TryEmplaceBack(allocator);
    if (!distances) {
        return false;
    }

    distances.Value()->target = ClothWeightTarget::MaxDistance;
    for (usize i = 0; i < positions.Size(); ++i) {
        ClothVertexBones bones;
        bones.influenceCount = 1;
        bones.boneIndices[0] = 0;
        bones.boneWeights[0] = 1.0f;
        if (!mesh.positions.TryPushBack(positions[i]) ||
            !mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
            !mesh.boneData.TryPushBack(bones) ||
            !distances.Value()->values.TryPushBack(maxDistances[i])) {
            return false;
        }
    }

    return static_cast<bool>(mesh.indices.TryAppend(indices));
}

// 진행 시험의 두 층이다: 아래층(5 × 5, z = 0, 가장자리 고정)과 위층(5 × 5, 대각선으로 기울어
// z = −0.15 … 0.65)이 처음부터 서로 뚫는다(위층 모서리 하나가 아래층 밑으로 나옴 — 윤곽을
// 줄이면 풀린다). 두께 0이라 collision spring은 거의 일하지 않는다.
struct IntersectionTestLayers {
    static constexpr uint32 Columns = 5;
    static constexpr uint32 VertexCount = Columns * Columns * 2;
    static constexpr uint32 IndexCount = (Columns - 1) * (Columns - 1) * 6 * 2;

    IntersectionTestLayers() noexcept {
        uint32 index = 0;
        for (uint32 layer = 0; layer < 2; ++layer) {
            for (uint32 row = 0; row < Columns; ++row) {
                for (uint32 column = 0; column < Columns; ++column) {
                    const uint32 vertex = layer * Columns * Columns + row * Columns + column;
                    const float u = static_cast<float>(column);
                    const float v = static_cast<float>(row);
                    if (layer == 0) {
                        positions[vertex] = Vec3(u, v, 0.0f);
                        const bool edge =
                            row == 0 || column == 0 || row + 1 == Columns || column + 1 == Columns;
                        maxDistances[vertex] = edge ? IntersectionTestPinned : IntersectionTestFree;
                    } else {
                        positions[vertex] =
                            Vec3(u * 0.8f + 0.7f, v * 0.8f + 0.7f, (u + v) * 0.1f - 0.15f);
                        maxDistances[vertex] = IntersectionTestFree;
                    }
                }
            }

            for (uint32 row = 0; row + 1 < Columns; ++row) {
                for (uint32 column = 0; column + 1 < Columns; ++column) {
                    const uint32 corner = layer * Columns * Columns + row * Columns + column;
                    const uint32 quad[] = {corner,           corner + 1, corner + Columns,
                                           corner + Columns, corner + 1, corner + Columns + 1};
                    for (const uint32 value : quad) {
                        indices[index++] = value;
                    }
                }
            }
        }
    }

    Vec3 positions[VertexCount];
    float maxDistances[VertexCount];
    uint32 indices[IndexCount];
};

// 교차 수 늘리기 시험의 더미다: 수평 삼각형 열둘(z = 0.1k)과 세로 삼각형 열둘(x = 0.05k)이 모두
// 서로 뚫는다(교차 288 > 용량 3 × 가장자리 216).
struct IntersectionTestStack {
    static constexpr uint32 Layers = 12;
    static constexpr uint32 VertexCount = Layers * 2 * 3;

    IntersectionTestStack() noexcept {
        for (uint32 k = 0; k < Layers; ++k) {
            const float height = static_cast<float>(k) * 0.1f;
            const float side = static_cast<float>(k) * 0.05f;
            positions[k * 3] = Vec3(-3.0f, -3.0f, height);
            positions[k * 3 + 1] = Vec3(5.0f, -3.0f, height);
            positions[k * 3 + 2] = Vec3(-3.0f, 5.0f, height);
            const uint32 base = (Layers + k) * 3;
            positions[base] = Vec3(side, -0.5f, -0.5f);
            positions[base + 1] = Vec3(side, 0.5f, -0.5f);
            positions[base + 2] = Vec3(side, 0.0f, 2.0f);
        }

        for (uint32 i = 0; i < VertexCount; ++i) {
            indices[i] = i;
            maxDistances[i] = IntersectionTestFree;
        }
    }

    Vec3 positions[VertexCount];
    float maxDistances[VertexCount];
    uint32 indices[VertexCount];
};

ClothSolverFrame IntersectionTestFrame(const Mat4* bones) noexcept {
    ClothSolverFrame frame;
    frame.timeStepSmoothing = false;
    frame.deltaTime = IntersectionTestDelta;
    frame.boneMatrices = Span<const Mat4>(bones, 1);
    frame.gravity = Vec3(0.0f, 0.0f, 0.0f);
    frame.triangleIntersectionMaxDelta = IntersectionTestProgressMaxDelta;
    return frame;
}

// 천을 stepCount번 진행한 위치다.
bool IntersectionTestRun(Allocator& allocator, const ClothingData& data, uint32 stepCount,
                         Array<Vec3>& out) noexcept {
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = IntersectionTestFrame(bones);
    ClothSolver solver(allocator);
    if (!solver.AddCloth(data, frame) || !solver.SetActiveLod(0, 0)) {
        return false;
    }

    for (uint32 step = 0; step < stepCount; ++step) {
        if (!solver.Step(frame)) {
            return false;
        }
    }

    out.Clear();
    return static_cast<bool>(out.TryAppend(solver.Positions(0)));
}

// 위치 x에서 삼각형 목록의 가장자리–면 교차 수다(꼭짓점을 나누는 쌍 제외, 안쪽 가장자리는 두 번
// 센다).
usize IntersectionTestCount(Span<const Vec3> x, Span<const uint32> indices) noexcept {
    usize count = 0;
    for (usize face = 0; face < indices.Size(); face += 3) {
        const uint32 a = indices[face];
        const uint32 b = indices[face + 1];
        const uint32 c = indices[face + 2];
        for (usize owner = 0; owner < indices.Size(); owner += 3) {
            for (usize k = 0; k < 3; ++k) {
                const uint32 v0 = indices[owner + k];
                const uint32 v1 = indices[owner + (k + 1) % 3];
                if (v0 == a || v0 == b || v0 == c || v1 == a || v1 == b || v1 == c) {
                    continue;
                }

                Vec3 coordinates;
                if (cloth_solver::ClothLineIntersection(x[v0], x[v1], x[a], x[b], x[c],
                                                        coordinates)) {
                    ++count;
                }
            }
        }
    }

    return count;
}

} // namespace

// 12.5.1절: useSelfCollisions ∧ useSelfIntersections가 켜짐이다. 하나만 켜면 자료가 없고(spring만
// 켜면 GIA 표지가 없다), 둘 다 켜면 위상·색 자료가 있다.
TEST(ClothSelfIntersection_Enable) {
    SystemAllocator allocator;
    const IntersectionTestCase input = IntersectionTestSimpleCase();
    {
        ClothingData data(allocator);
        IntersectionTestDirect direct(allocator, data);
        data.config.useSelfCollisions = false;
        REQUIRE(direct.Init(allocator, input));
        CHECK(!direct.Intersections().enabled);
        CHECK(direct.Intersections().edges.IsEmpty());
        CHECK(direct.Intersections().vertexContours.IsEmpty());
    }

    {
        ClothingData data(allocator);
        IntersectionTestDirect direct(allocator, data);
        data.config.useSelfIntersections = false;
        REQUIRE(direct.Init(allocator, input));
        CHECK(!direct.Intersections().enabled);
        CHECK(direct.Intersections().edges.IsEmpty());
        REQUIRE(direct.InitSprings());
        CHECK(direct.Intersections().hitCount == 0);
        for (usize c = 0; c < direct.Springs().constraintCount; ++c) {
            CHECK((direct.Springs().flips[c] & IntersectionTestGiaFlipped) == 0);
        }
    }

    ClothingData data(allocator);
    IntersectionTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, input));
    const ClothSelfIntersections& intersections = direct.Intersections();
    CHECK(intersections.enabled);
    CHECK(!intersections.edges.IsEmpty());
    CHECK(intersections.vertexContours.Size() == input.positions.Size());
    CHECK(intersections.triangleContours.Size() == input.triangles.Size() / 3);
    CHECK(intersections.capacity == intersections.edges.Size() / 2 * 3);
}

// 12.5.1절: 교차 없는 천은 켜고 끈 결과가 같은 bit다(색이 모두 0이고 윤곽 최소화 목록이 비어
// 있다).
TEST(ClothSelfIntersection_NoIntersectionSame) {
    SystemAllocator allocator;
    IntersectionTestLayers layers;
    for (usize i = IntersectionTestLayers::Columns * IntersectionTestLayers::Columns;
         i < IntersectionTestLayers::VertexCount; ++i) {
        layers.positions[i].z += 1.0f;
    }

    ClothingData onData(allocator);
    REQUIRE(IntersectionTestClothData(
        onData, allocator, Span<const Vec3>(layers.positions, IntersectionTestLayers::VertexCount),
        Span<const uint32>(layers.indices, IntersectionTestLayers::IndexCount),
        Span<const float>(layers.maxDistances, IntersectionTestLayers::VertexCount),
        IntersectionTestThickness));
    ClothingData offData(allocator);
    REQUIRE(IntersectionTestClothData(
        offData, allocator, Span<const Vec3>(layers.positions, IntersectionTestLayers::VertexCount),
        Span<const uint32>(layers.indices, IntersectionTestLayers::IndexCount),
        Span<const float>(layers.maxDistances, IntersectionTestLayers::VertexCount),
        IntersectionTestThickness));
    offData.config.useSelfIntersections = false;
    Array<Vec3> on(allocator);
    REQUIRE(IntersectionTestRun(allocator, onData, 4, on));
    Array<Vec3> off(allocator);
    REQUIRE(IntersectionTestRun(allocator, offData, 4, off));
    CHECK(IntersectionTestSameSpan(on.View(), off.View()));
}

// 12.5.3절: 가장자리 차례·(작은, 큰)·면 → 가장자리·가장자리 → 면(경계 −1)·점 → 삼각형을 독립 모사와
// 대조한다. 비다양체 가장자리는 앞 두 면만 쓰고 Warning이 한 번이다(CXD30).
TEST(ClothSelfIntersection_Topology) {
    SystemAllocator allocator;
    {
        ClothingData data(allocator);
        IntersectionTestDirect direct(allocator, data);
        REQUIRE(direct.Init(allocator, IntersectionTestBoundaryCase()));
        const ClothSelfIntersections& intersections = direct.Intersections();
        const usize edgeValues = sizeof(IntersectionTestTopologyEdges) / sizeof(uint32);
        REQUIRE(intersections.edges.Size() == edgeValues);
        for (usize k = 0; k < edgeValues; ++k) {
            CHECK(intersections.edges[k] == IntersectionTestTopologyEdges[k]);
            CHECK(intersections.edgeFaces[k] == IntersectionTestTopologyEdgeFaces[k]);
        }

        const usize faceValues = sizeof(IntersectionTestTopologyFaceEdges) / sizeof(uint32);
        REQUIRE(intersections.faceEdges.Size() == faceValues);
        for (usize k = 0; k < faceValues; ++k) {
            CHECK(intersections.faceEdges[k] == IntersectionTestTopologyFaceEdges[k]);
        }

        const usize startValues = sizeof(IntersectionTestTopologyPointStarts) / sizeof(uint32);
        REQUIRE(intersections.pointTriangleStarts.Size() == startValues);
        for (usize k = 0; k < startValues; ++k) {
            CHECK(intersections.pointTriangleStarts[k] == IntersectionTestTopologyPointStarts[k]);
        }

        const usize pointValues = sizeof(IntersectionTestTopologyPointTriangles) / sizeof(uint32);
        REQUIRE(intersections.pointTriangles.Size() == pointValues);
        for (usize k = 0; k < pointValues; ++k) {
            CHECK(intersections.pointTriangles[k] == IntersectionTestTopologyPointTriangles[k]);
        }
    }

    IntersectionTestLogs logs;
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f),
                              Vec3(0.0f, 0.0f, 1.0f)};
    const float inverseMasses[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    const uint32 triangles[] = {0, 1, 2, 1, 0, 3, 0, 1, 4};
    ClothingData data(allocator);
    IntersectionTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, IntersectionTestCase{Span<const Vec3>(positions, 5),
                                                        Span<const float>(inverseMasses, 5),
                                                        Span<const uint32>(triangles, 9)}));
    const ClothSelfIntersections& intersections = direct.Intersections();
    REQUIRE(intersections.edges.Size() >= 2);
    CHECK(intersections.edges[0] == 0);
    CHECK(intersections.edges[1] == 1);
    CHECK(intersections.edgeFaces[0] == 0);
    CHECK(intersections.edgeFaces[1] == 1);
    CHECK(intersections.faceEdges[6] == 0);
    CHECK(logs.Count(LogLevel::Warning, IntersectionTestNonManifoldWarning) == 1);
}

// 12.5.4절: UE TTriangle::LineIntersection — 안쪽, u = −0, v = 0, u + v = 1 정확히(받음), 1 ulp
// 밖, 평행(|den| < 1e-8), τ 밖, 짧은 선분(L² < 1e-8), τ = −0, 삼각형 밖을 float 모사와 bit
// 대조한다. 마지막 입력은 double 외적과 float 외적이 갈리고 double 쪽 값이다.
TEST(ClothSelfIntersection_LineIntersection) {
    const usize caseCount = sizeof(IntersectionTestLineHits) / sizeof(uint8);
    for (usize c = 0; c < caseCount; ++c) {
        const Vec3* input = IntersectionTestLineInputs + c * 5;
        Vec3 coordinates(-1.0f, -1.0f, -1.0f);
        const bool hit = cloth_solver::ClothLineIntersection(input[0], input[1], input[2], input[3],
                                                             input[4], coordinates);
        CHECK(hit == (IntersectionTestLineHits[c] != 0));
        if (hit) {
            CHECK(IntersectionTestSameVec(coordinates, IntersectionTestLineBits + c * 3));
        }

        if (c + 1 == caseCount) {
            CHECK(!IntersectionTestSameVec(coordinates, IntersectionTestLineFloatCross));
        }
    }
}

// 12.5.4절: 교차 목록(e, j, s, u, v, n_f)과 차례가 독립 모사와 같다. 두 꼭짓점이 고정인 가장자리는
// 건너뛰고, 가장자리와 꼭짓점을 나누는 삼각형은 후보가 아니다.
TEST(ClothSelfIntersection_HitGolden) {
    IntersectionTestRunCase(IntersectionTestKinematicCase(), IntersectionTestKinematicExpected());
    SystemAllocator allocator;
    ClothingData data(allocator);
    IntersectionTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, IntersectionTestKinematicCase()));
    REQUIRE(direct.InitSprings());
    const ClothSelfIntersections& intersections = direct.Intersections();
    const Array<uint32>& triangles = direct.Springs().triangles;
    for (uint32 h = 0; h < intersections.hitCount; ++h) {
        const uint32 v0 = intersections.edges[intersections.hitEdges[h] * 2];
        const uint32 v1 = intersections.edges[intersections.hitEdges[h] * 2 + 1];
        CHECK(direct.state.invM[v0] != 0.0f || direct.state.invM[v1] != 0.0f);
        for (usize k = 0; k < 3; ++k) {
            const uint32 corner = triangles[intersections.hitFaces[h] * 3 + k];
            CHECK(corner != v0 && corner != v1);
        }
    }
}

// 12.5.5절–12.5.7절: 단순 닫힘(평평한 장 가운데를 가운데 정점을 올린 장이 뚫음) — 두 색 윤곽이 모두
// 정점 채우기로 칠해지고 윤곽 최소화 항목이 없다.
TEST(ClothSelfIntersection_SimpleClosedGolden) {
    IntersectionTestRunCase(IntersectionTestSimpleCase(), IntersectionTestSimpleExpected());
}

// 12.5.5절–12.5.7절: 경계 닫힘(띠를 세로 띠가 가로질러 뚫음) — 경계 둘인 색 윤곽의 작은 쪽이 경계
// 색이고, 쌍은 윤곽 최소화 항목이다.
TEST(ClothSelfIntersection_BoundaryClosedGolden) {
    IntersectionTestRunCase(IntersectionTestBoundaryCase(), IntersectionTestBoundaryExpected());
}

// 12.5.5절–12.5.7절: 고리 닫힘(두 장이 정점 둘을 나누고 그 사이를 따라 꿰뚫음) — 고리 꼭짓점 둘이
// 고리 색이다.
TEST(ClothSelfIntersection_LoopClosedGolden) {
    IntersectionTestRunCase(IntersectionTestLoopCase(), IntersectionTestLoopExpected());
}

// 12.5.5절–12.5.7절: 열림(고리 꼭짓점 하나와 경계에서 멈춤) — 색이 없고 윤곽 최소화 항목이다.
TEST(ClothSelfIntersection_OpenGolden) {
    IntersectionTestRunCase(IntersectionTestOpenCase(), IntersectionTestOpenExpected());
}

// 12.5.6절: 채우기 실패는 쌍을 열림으로 바꾼다. 크기가 같은 두 영역(경계 닫힘), 둘째 색 윤곽 실패
// (팔면체 — 첫 색 윤곽의 삼각형 색이 남음)다.
TEST(ClothSelfIntersection_FillFailureGolden) {
    IntersectionTestRunCase(IntersectionTestBoundaryEqualCase(),
                            IntersectionTestBoundaryEqualExpected());
    IntersectionTestRunCase(IntersectionTestOctahedronCase(), IntersectionTestOctahedronExpected());
    CHECK(IntersectionTestBoundaryEqualPairs[IntersectionTestPairStatus] == IntersectionTestOpen);
    CHECK(IntersectionTestOctahedronPairs[IntersectionTestPairStatus] == IntersectionTestOpen);
    CHECK(IntersectionTestOctahedronTriangleColors[0] != 0);
}

// 12.5.6절: 단순 닫힘 윤곽 번호는 1 … 31을 돈다(혹 36개 — 32번째 쌍이 번호 1).
TEST(ClothSelfIntersection_ContourIndexWrap) {
    IntersectionTestRunCase(IntersectionTestBumpsCase(), IntersectionTestBumpsExpected());
    CHECK(sizeof(IntersectionTestBumpsPairs) / sizeof(int32) / IntersectionTestPairValence == 36);
    CHECK(IntersectionTestBumpsTriangleColors[0] == 0xfffffffeu);
}

// 12.5.7절: |E · n_f| < 1e-8인 교차의 지역 기울기는 0이고 쌍의 전역 합·뒤집음이 독립 모사와 같다.
TEST(ClothSelfIntersection_GradientGolden) {
    IntersectionTestRunCase(IntersectionTestTinyCase(), IntersectionTestTinyExpected());
}

// 12.5.9절: 윤곽 최소화 목록 차례로 Δ를 더하고 뺀다(invM = 0 꼭짓점은 건너뜀). m은 인자다.
TEST(ClothSelfIntersection_ApplyGolden) {
    SystemAllocator allocator;
    const IntersectionTestCase inputs[] = {IntersectionTestBoundaryCase(),
                                           IntersectionTestLoopCase()};
    const Vec3* const pressed[] = {IntersectionTestBoundaryApplyP, IntersectionTestLoopApplyP};
    const uint32* const expected[] = {IntersectionTestBoundaryApplyBits,
                                      IntersectionTestLoopApplyBits};
    const uint32 fixed[] = {1, 1};
    for (usize run = 0; run < 2; ++run) {
        ClothingData data(allocator);
        IntersectionTestDirect direct(allocator, data);
        REQUIRE(direct.Init(allocator, inputs[run]));
        REQUIRE(direct.InitSprings());
        REQUIRE(direct.Intersections().contourCount > 0);
        for (usize i = 0; i < inputs[run].positions.Size(); ++i) {
            direct.state.p[i] = pressed[run][i];
        }

        direct.state.invM[fixed[run]] = 0.0f;
        cloth_solver::ApplySelfIntersections(direct.state, direct.Intersections(),
                                             IntersectionTestApplyMaxDelta);
        for (usize i = 0; i < inputs[run].positions.Size(); ++i) {
            CHECK(IntersectionTestSameVec(direct.state.p[i], expected[run] + i * 3));
        }
    }

    // 음수 m은 그대로 쓴다(Δ 방향이 뒤집힌다 — 12.5.1절).
    ClothingData negativeData(allocator);
    IntersectionTestDirect negative(allocator, negativeData);
    REQUIRE(negative.Init(allocator, inputs[0]));
    REQUIRE(negative.InitSprings());
    for (usize i = 0; i < inputs[0].positions.Size(); ++i) {
        negative.state.p[i] = pressed[0][i];
    }

    negative.state.invM[fixed[0]] = 0.0f;
    cloth_solver::ApplySelfIntersections(negative.state, negative.Intersections(),
                                         -IntersectionTestApplyMaxDelta);
    bool differs = false;
    for (usize i = 0; i < inputs[0].positions.Size(); ++i) {
        CHECK(IntersectionTestSameVec(negative.state.p[i],
                                      IntersectionTestBoundaryNegativeApplyBits + i * 3));
        differs = differs || !IntersectionTestSameVec(negative.state.p[i], expected[0] + i * 3);
    }

    CHECK(differs);
}

// 12.5.8절: 경계 색·고리 색 쌍은 넓은 시험에서 빠지고(엉킴 풀기를 끈 천보다 제약이 적다), 색이 갈린
// 쌍은 뒤집음 반대·GIA 표지다. 적용에서 GIA 뒤집음 제약의 마찰은 0이다(독립 모사와 bit 대조).
TEST(ClothSelfIntersection_SpringGia) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    IntersectionTestDirect direct(allocator, data);
    REQUIRE(direct.Init(allocator, IntersectionTestSpringCase()));
    REQUIRE(direct.InitSprings());
    ClothCollisionSprings& springs = direct.Springs();
    const usize count = sizeof(IntersectionTestSpringFlips) / sizeof(uint8);
    REQUIRE(springs.constraintCount == count);
    for (usize c = 0; c < count; ++c) {
        for (usize k = 0; k < 4; ++k) {
            CHECK(springs.constraints[c * 4 + k] == IntersectionTestSpringConstraints[c * 4 + k]);
        }

        CHECK(IntersectionTestSameVec(springs.barys[c], IntersectionTestSpringBarys + c * 3));
        CHECK(springs.flips[c] == IntersectionTestSpringFlips[c]);
    }

    ClothingData plainData(allocator);
    IntersectionTestDirect plain(allocator, plainData);
    plainData.config.useSelfIntersections = false;
    REQUIRE(plain.Init(allocator, IntersectionTestSpringCase()));
    REQUIRE(plain.InitSprings());
    CHECK(plain.Springs().constraintCount > springs.constraintCount);

    constexpr usize vertexCount = 58;
    for (usize i = 0; i < vertexCount; ++i) {
        direct.state.p[i] = IntersectionTestSpringP[i];
    }

    cloth_solver::ApplyCollisionSprings(direct.state, springs);
    for (usize i = 0; i < vertexCount; ++i) {
        CHECK(IntersectionTestSameVec(direct.state.p[i], IntersectionTestSpringApplyBits + i * 3));
    }
}

// 12.5.15절 LOD offset: 앞에 다른 입자가 있는 LOD(offset 5)도 offset 0과 같은 결과다. 지역 번호
// 자료(교차·쌍·구간·색·기울기)는 그대로이고, 전역 번호 자료(윤곽 최소화 꼭짓점·spring 제약)는
// offset만큼 옮긴 값이며, 적용 뒤 위치는 같은 bit다(전역·지역 번호 바꿈을 가른다).
TEST(ClothSelfIntersection_LodOffset) {
    SystemAllocator allocator;
    constexpr uint32 offset = IntersectionTestLodOffset;
    const IntersectionTestCase inputs[] = {IntersectionTestSimpleCase(), IntersectionTestLoopCase(),
                                           IntersectionTestBoundaryCase(),
                                           IntersectionTestSpringCase()};
    for (const IntersectionTestCase& input : inputs) {
        ClothingData baseData(allocator);
        IntersectionTestDirect base(allocator, baseData);
        REQUIRE(base.Init(allocator, input));
        REQUIRE(base.InitSprings());
        ClothingData shiftedData(allocator);
        IntersectionTestDirect shifted(allocator, shiftedData);
        REQUIRE(shifted.Init(allocator, input, offset));
        REQUIRE(shifted.InitSprings());
        const ClothSelfIntersections& a = base.Intersections();
        const ClothSelfIntersections& b = shifted.Intersections();
        REQUIRE(a.hitCount == b.hitCount);
        for (uint32 h = 0; h < a.hitCount; ++h) {
            CHECK(a.hitEdges[h] == b.hitEdges[h]);
            CHECK(a.hitFaces[h] == b.hitFaces[h]);
        }

        REQUIRE(a.pairCount == b.pairCount);
        for (usize k = 0; k < a.pairCount * IntersectionTestPairValence; ++k) {
            CHECK(a.pairs[k] == b.pairs[k]);
        }

        REQUIRE(a.sectionCount == b.sectionCount);
        for (usize k = 0; k < a.sectionCount * IntersectionTestSectionValence; ++k) {
            CHECK(a.sections[k] == b.sections[k]);
        }

        REQUIRE(a.vertexColors.Size() == b.vertexColors.Size());
        for (usize i = 0; i < a.vertexColors.Size(); ++i) {
            CHECK(a.vertexContours[i] == b.vertexContours[i]);
            CHECK(a.vertexColors[i] == b.vertexColors[i]);
        }

        REQUIRE(a.triangleColors.Size() == b.triangleColors.Size());
        for (usize j = 0; j < a.triangleColors.Size(); ++j) {
            CHECK(a.triangleContours[j] == b.triangleContours[j]);
            CHECK(a.triangleColors[j] == b.triangleColors[j]);
        }

        REQUIRE(a.contourCount == b.contourCount);
        for (usize k = 0; k < a.contourCount * IntersectionTestContourValence; ++k) {
            CHECK(b.contourVertices[k] == a.contourVertices[k] + offset);
        }

        CHECK(
            IntersectionTestSameSpan(Span<const Vec3>(a.contourGradients.Data(), a.contourCount),
                                     Span<const Vec3>(b.contourGradients.Data(), b.contourCount)));
        const ClothCollisionSprings& springsA = base.Springs();
        const ClothCollisionSprings& springsB = shifted.Springs();
        REQUIRE(springsA.constraintCount == springsB.constraintCount);
        for (usize c = 0; c < springsA.constraintCount; ++c) {
            for (usize k = 0; k < 4; ++k) {
                CHECK(springsB.constraints[c * 4 + k] == springsA.constraints[c * 4 + k] + offset);
            }

            CHECK(springsA.flips[c] == springsB.flips[c]);
        }

        cloth_solver::ApplySelfIntersections(base.state, a, IntersectionTestApplyMaxDelta);
        cloth_solver::ApplyCollisionSprings(base.state, base.Springs());
        cloth_solver::ApplySelfIntersections(shifted.state, b, IntersectionTestApplyMaxDelta);
        cloth_solver::ApplyCollisionSprings(shifted.state, shifted.Springs());
        CHECK(IntersectionTestSameSpan(
            base.state.p.View(),
            Span<const Vec3>(shifted.state.p.Data() + offset, input.positions.Size())));
    }
}

// 12.5.2절: 교차 분석은 collision spring init 안(해시 뒤·제약 찾기 앞)이고 적용은 spring init 뒤·
// tether 앞이다. 같은 함수를 그 차례로 손으로 부른 값과 bit가 같고, 적용을 tether 뒤나 spring 적용
// 뒤로 옮기면 다르다(시험 천의 tether는 고정 0 → 동적 2, 기준 길이 0 — 적용이 미는 정점을 당긴다).
TEST(ClothSelfIntersection_Placement) {
    SystemAllocator allocator;
    // 경계 경우에서 두께 0.3(h = 0.6)이고 세로 띠의 기준 위치를 멀리 두어(거르기에 안 걸림) 띠
    // 둘레 정점의 제약이 엉킴 풀기가 미는 정점과 겹친다.
    constexpr float placementThickness = 0.3f;
    // 기울기가 2^-22뿐이라 기본 m(0.01)로는 Δ가 ~1e-9라 뒤 규칙의 반올림에 묻힌다. 큰 m으로 Δ를
    // 키워(윤곽마다 ~0.024) 차례 차이가 bit로 남게 한다.
    constexpr float placementMaxDelta = 1.0e5f;
    const Vec3 referenceShift(0.0f, 0.0f, 5.0f);
    const IntersectionTestCase input = IntersectionTestBoundaryCase();
    const auto prepare = [&](ClothingData& data, IntersectionTestDirect& direct) noexcept {
        data.config.selfCollisionThickness = placementThickness;
        ClothTethers& tethers = data.config.useGeodesicDistance ? direct.mesh.geodesicTethers
                                                                : direct.mesh.euclideanTethers;
        ClothTether tether;
        tether.kinematicIndex = 0;
        tether.dynamicIndex = 2;
        tether.referenceLength = 0.0f;
        if (!tethers.tethers.TryPushBack(tether) || !direct.Init(allocator, input) ||
            !cloth_solver::BuildLodAttachments(direct.cloth.lods[0], data.config, direct.mesh)) {
            return false;
        }

        direct.state.triangleIntersectionMaxDelta = placementMaxDelta;
        for (usize i = IntersectionTestBoundaryBandStart; i < input.positions.Size(); ++i) {
            direct.state.interpolatedAnimPositions[i] += referenceShift;
        }

        return true;
    };

    ClothingData advancedData(allocator);
    IntersectionTestDirect advanced(allocator, advancedData);
    REQUIRE(prepare(advancedData, advanced));
    ClothingData manualData(allocator);
    IntersectionTestDirect manual(allocator, manualData);
    REQUIRE(prepare(manualData, manual));
    ClothingData reversedData(allocator);
    IntersectionTestDirect reversed(allocator, reversedData);
    REQUIRE(prepare(reversedData, reversed));
    ClothingData tetherFirstData(allocator);
    IntersectionTestDirect tetherFirst(allocator, tetherFirstData);
    REQUIRE(prepare(tetherFirstData, tetherFirst));

    // 직접 만든 천의 실행 중 설정은 데이터 설정이다(13.6.1절).
    advanced.cloth.config = advanced.cloth.data->config;
    REQUIRE(cloth_solver::AdvanceOneTimeStep(advanced.state, advanced.cloth, advanced.cloth.lods[0],
                                             IntersectionTestDelta, 1));
    // tether 강성·배율 표는 진행한 천이 준비한 값을 쓴다.
    const ClothTetherConstraints& prepared = advanced.cloth.lods[0].tethers;
    REQUIRE(prepared.enabled);
    IntersectionTestDirect* const manuals[] = {&manual, &reversed, &tetherFirst};
    for (IntersectionTestDirect* direct : manuals) {
        direct->cloth.lods[0].tethers.stiffness = prepared.stiffness;
        direct->cloth.lods[0].tethers.scale = prepared.scale;
        REQUIRE(direct->InitSprings());
    }

    REQUIRE(manual.Intersections().contourCount > 0);
    REQUIRE(manual.Springs().constraintCount > 0);
    cloth_solver::ApplySelfIntersections(manual.state, manual.Intersections(),
                                         manual.state.triangleIntersectionMaxDelta);
    cloth_solver::ApplyTethers(manual.state, manual.cloth.lods[0]);
    cloth_solver::ApplyCollisionSprings(manual.state, manual.Springs());
    cloth_solver::ApplyTethers(reversed.state, reversed.cloth.lods[0]);
    cloth_solver::ApplyCollisionSprings(reversed.state, reversed.Springs());
    cloth_solver::ApplySelfIntersections(reversed.state, reversed.Intersections(),
                                         reversed.state.triangleIntersectionMaxDelta);
    cloth_solver::ApplyTethers(tetherFirst.state, tetherFirst.cloth.lods[0]);
    cloth_solver::ApplySelfIntersections(tetherFirst.state, tetherFirst.Intersections(),
                                         tetherFirst.state.triangleIntersectionMaxDelta);
    cloth_solver::ApplyCollisionSprings(tetherFirst.state, tetherFirst.Springs());
    CHECK(IntersectionTestSameSpan(advanced.state.x.View(), manual.state.p.View()));
    CHECK(!IntersectionTestSameSpan(advanced.state.x.View(), reversed.state.p.View()));
    CHECK(!IntersectionTestSameSpan(advanced.state.x.View(), tetherFirst.state.p.View()));
}

// 12.5.15절 진행: 처음부터 서로 뚫은 두 층에서 켠 천은 몇 step 뒤 교차 수가 줄고, 끈 천은 줄지
// 않는다. 같은 입력 두 solver는 같은 bit다.
TEST(ClothSelfIntersection_Progress) {
    SystemAllocator allocator;
    constexpr uint32 stepCount = 20;
    IntersectionTestLayers layers;
    const Span<const Vec3> positions(layers.positions, IntersectionTestLayers::VertexCount);
    const Span<const uint32> indices(layers.indices, IntersectionTestLayers::IndexCount);
    const Span<const float> maxDistances(layers.maxDistances, IntersectionTestLayers::VertexCount);
    const usize initial = IntersectionTestCount(positions, indices);
    REQUIRE(initial > 0);

    ClothingData data(allocator);
    REQUIRE(IntersectionTestClothData(data, allocator, positions, indices, maxDistances, 0.0f));
    Array<Vec3> enabled(allocator);
    REQUIRE(IntersectionTestRun(allocator, data, stepCount, enabled));
    Array<Vec3> again(allocator);
    REQUIRE(IntersectionTestRun(allocator, data, stepCount, again));
    CHECK(IntersectionTestSameSpan(enabled.View(), again.View()));

    ClothingData offData(allocator);
    REQUIRE(IntersectionTestClothData(offData, allocator, positions, indices, maxDistances, 0.0f));
    offData.config.useSelfIntersections = false;
    Array<Vec3> off(allocator);
    REQUIRE(IntersectionTestRun(allocator, offData, stepCount, off));
    CHECK(IntersectionTestCount(enabled.View(), indices) < initial);
    CHECK(IntersectionTestCount(off.View(), indices) >= initial);
}

// 12.5.12절: AddCloth의 n번째 할당 실패는 OutOfMemory이고 solver는 그대로다.
TEST(ClothSelfIntersection_AddClothAllocation) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    IntersectionTestLayers layers;
    ClothingData data(allocator);
    REQUIRE(IntersectionTestClothData(
        data, allocator, Span<const Vec3>(layers.positions, IntersectionTestLayers::VertexCount),
        Span<const uint32>(layers.indices, IntersectionTestLayers::IndexCount),
        Span<const float>(layers.maxDistances, IntersectionTestLayers::VertexCount), 0.0f));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = IntersectionTestFrame(bones);
    bool added = false;
    for (uint64 attempt = 1; attempt < 4000 && !added; ++attempt) {
        failing.FailOnAttempt(attempt);
        ClothSolver solver(failing);
        auto result = solver.AddCloth(data, frame);
        if (result) {
            added = true;
            CHECK(solver.ClothCount() == 1);
        } else {
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(solver.ClothCount() == 0);
        }
    }

    CHECK(added);
}

// 12.5.12절: 교차가 용량 이하면 Step은 할당하지 않는다(첫 할당이 실패하는 allocator로도 성공하고
// 같은 bit다).
TEST(ClothSelfIntersection_StepAllocation) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    IntersectionTestLayers layers;
    ClothingData data(allocator);
    REQUIRE(IntersectionTestClothData(
        data, allocator, Span<const Vec3>(layers.positions, IntersectionTestLayers::VertexCount),
        Span<const uint32>(layers.indices, IntersectionTestLayers::IndexCount),
        Span<const float>(layers.maxDistances, IntersectionTestLayers::VertexCount), 0.0f));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = IntersectionTestFrame(bones);
    ClothSolver solver(failing);
    failing.DisableFailure();
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    for (uint32 step = 0; step < 3; ++step) {
        failing.FailOnAttempt(1);
        REQUIRE(solver.Step(frame));
    }

    Array<Vec3> expected(allocator);
    REQUIRE(IntersectionTestRun(allocator, data, 3, expected));
    CHECK(IntersectionTestSameSpan(solver.Positions(0), expected.View()));
}

// 12.5.12절·CXD29: 교차가 용량을 넘을 때 늘리기가 실패하면 Step은 끝까지 진행한 뒤
// OutOfMemory이고, 그 substep은 엉킴 풀기를 끈 solver와 같은 bit다.
TEST(ClothSelfIntersection_GrowthFailure) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    IntersectionTestStack stack;
    const Span<const Vec3> positions(stack.positions, IntersectionTestStack::VertexCount);
    const Span<const uint32> indices(stack.indices, IntersectionTestStack::VertexCount);
    const Span<const float> maxDistances(stack.maxDistances, IntersectionTestStack::VertexCount);
    REQUIRE(IntersectionTestCount(positions, indices) > IntersectionTestStack::VertexCount * 3);
    ClothingData data(allocator);
    REQUIRE(IntersectionTestClothData(data, allocator, positions, indices, maxDistances,
                                      IntersectionTestThickness));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = IntersectionTestFrame(bones);
    ClothSolver solver(failing);
    failing.DisableFailure();
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    failing.FailOnAttempt(1);
    auto result = solver.Step(frame);
    REQUIRE(!result);
    CHECK(result.Error() == ErrorCode::OutOfMemory);

    ClothingData offData(allocator);
    REQUIRE(IntersectionTestClothData(offData, allocator, positions, indices, maxDistances,
                                      IntersectionTestThickness));
    offData.config.useSelfIntersections = false;
    Array<Vec3> off(allocator);
    REQUIRE(IntersectionTestRun(allocator, offData, 1, off));
    CHECK(IntersectionTestSameSpan(solver.Positions(0), off.View()));

    // 다음 Step은 늘리기에 성공해 정상으로 진행한다.
    failing.DisableFailure();
    CHECK(solver.Step(frame));
}

// 12.5.12절·CXD29: 늘리기 도중(앞 배열은 커진 뒤) 실패해도 같다 — Step은 끝까지 진행한 뒤
// OutOfMemory이고 엉킴 풀기를 끈 solver와 같은 bit다. 다음 Step은 다시 늘려 정상으로 돌고, 첫
// 할당에서 실패한 solver의 다음 Step과 같은 bit다.
TEST(ClothSelfIntersection_PartialGrowthFailure) {
    SystemAllocator allocator;
    IntersectionTestStack stack;
    const Span<const Vec3> positions(stack.positions, IntersectionTestStack::VertexCount);
    const Span<const uint32> indices(stack.indices, IntersectionTestStack::VertexCount);
    const Span<const float> maxDistances(stack.maxDistances, IntersectionTestStack::VertexCount);
    ClothingData data(allocator);
    REQUIRE(IntersectionTestClothData(data, allocator, positions, indices, maxDistances,
                                      IntersectionTestThickness));
    ClothingData offData(allocator);
    REQUIRE(IntersectionTestClothData(offData, allocator, positions, indices, maxDistances,
                                      IntersectionTestThickness));
    offData.config.useSelfIntersections = false;
    Array<Vec3> off(allocator);
    REQUIRE(IntersectionTestRun(allocator, offData, 1, off));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = IntersectionTestFrame(bones);

    // attempt번째 할당이 실패하는 solver로 Step 둘을 돈다. 실패가 없으면 거짓이다.
    const auto run = [&](uint64 attempt, Array<Vec3>& second) noexcept {
        test::NFailAllocator failing(allocator);
        ClothSolver solver(failing);
        failing.DisableFailure();
        const bool added = solver.AddCloth(data, frame) && solver.SetActiveLod(0, 0);
        CHECK(added);
        bool failed = false;
        if (added) {
            failing.FailOnAttempt(attempt);
            auto result = solver.Step(frame);
            failing.DisableFailure();
            failed = !result;
            if (failed) {
                CHECK(result.Error() == ErrorCode::OutOfMemory);
                CHECK(IntersectionTestSameSpan(solver.Positions(0), off.View()));
                CHECK(solver.Step(frame));
                second.Clear();
                CHECK(second.TryAppend(solver.Positions(0)));
            }
        }

        return failed;
    };

    Array<Vec3> first(allocator);
    REQUIRE(run(1, first));
    uint32 partial = 0;
    bool failed = true;
    for (uint64 attempt = 2; attempt < 64 && failed; ++attempt) {
        Array<Vec3> second(allocator);
        failed = run(attempt, second);
        if (failed) {
            ++partial;
            CHECK(IntersectionTestSameSpan(second.View(), first.View()));
        }
    }

    CHECK(!failed);
    CHECK(partial > 0);
}

// 12.5.1절·12.5.13절: frame triangleIntersectionMaxDelta가 NaN·±무한이면 delta 0·> 0 모든 Step이
// InvalidArgument이고 상태가 그대로다.
TEST(ClothSelfIntersection_InvalidMaxDelta) {
    SystemAllocator allocator;
    IntersectionTestLayers layers;
    ClothingData data(allocator);
    REQUIRE(IntersectionTestClothData(
        data, allocator, Span<const Vec3>(layers.positions, IntersectionTestLayers::VertexCount),
        Span<const uint32>(layers.indices, IntersectionTestLayers::IndexCount),
        Span<const float>(layers.maxDistances, IntersectionTestLayers::VertexCount), 0.0f));
    const Mat4 bones[] = {Mat4::Identity()};
    const ClothSolverFrame frame = IntersectionTestFrame(bones);
    ClothSolver solver(allocator);
    REQUIRE(solver.AddCloth(data, frame));
    REQUIRE(solver.SetActiveLod(0, 0));
    REQUIRE(solver.Step(frame));
    Array<Vec3> before(allocator);
    REQUIRE(before.TryAppend(solver.Positions(0)));

    const float values[] = {platform::PlatformMath::QuietNaN<float>(),
                            platform::PlatformMath::Infinity<float>(),
                            -platform::PlatformMath::Infinity<float>()};
    const float deltas[] = {0.0f, IntersectionTestDelta};
    for (const float delta : deltas) {
        for (const float value : values) {
            ClothSolverFrame bad = frame;
            bad.deltaTime = delta;
            bad.triangleIntersectionMaxDelta = value;
            CHECK(solver.Step(bad).Error() == ErrorCode::InvalidArgument);
        }
    }

    CHECK(IntersectionTestSameSpan(solver.Positions(0), before.View()));
}

} // namespace cloth_self_intersection_tests_file
