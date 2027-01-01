#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshReduction/MeshSimplify.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include "MeshReductionTestMeshes.h"

// 축소기 시험이다(Docs/Design/Polyte 7.2절).
using namespace rocks;
using mesh_reduction_tests::AppendGrid;
using mesh_reduction_tests::AppendSphere;
using mesh_reduction_tests::FlatHeight;
using mesh_reduction_tests::TestMesh;

namespace mesh_simplify_tests_file {
namespace {

MeshSimplifyInput InputOf(TestMesh& mesh, uint32 targetTriangles) noexcept {
    MeshSimplifyInput input;
    input.positions = Span<Vec3>(mesh.positions.Data(), mesh.positions.Size());
    input.indices = Span<uint32>(mesh.indices.Data(), mesh.indices.Size());
    input.targetTriangles = targetTriangles;
    return input;
}

bool SameBits(const Vec3& left, const Vec3& right) noexcept {
    return platform::MemoryCompare(&left, &right, sizeof(Vec3)) == 0;
}

constexpr uint32 CardColumns = 64;
constexpr float CardSize = 5.0f;

// 한 변이 5 cm인 똑같은 카드를 spacing(cm)마다 정사각형으로 놓는다.
bool AppendCards(float spacing, TestMesh& mesh) noexcept {
    for (uint32 card = 0; card < CardColumns * CardColumns; ++card) {
        const Vec3 corner(static_cast<float>(card % CardColumns) * spacing,
                          static_cast<float>(card / CardColumns) * spacing,
                          static_cast<float>(card * 37 % 100));
        const auto first = static_cast<uint32>(mesh.positions.Size());
        const Vec3 corners[] = {corner, corner + Vec3(CardSize, 0.0f, 0.0f),
                                corner + Vec3(0.0f, CardSize, 0.0f),
                                corner + Vec3(CardSize, CardSize, 0.0f)};
        const uint32 indices[] = {first, first + 1, first + 2, first + 2, first + 1, first + 3};
        if (!mesh.positions.TryAppend(Span<const Vec3>(corners, 4)) ||
            !mesh.indices.TryAppend(Span<const uint32>(indices, 6))) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(MeshSimplify_PlaneBecomesTwoTriangles) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendGrid(16, Vec3(), FlatHeight, mesh));
    auto reduced = SimplifyMesh(InputOf(mesh, 2));
    REQUIRE(reduced);
    CHECK(reduced.Value().triangleCount == 2);
    // 라이브러리는 평면에서도 옮긴 거리의 0.0003배쯤을 오차로 센다.
    CHECK(reduced.Value().error < 0.01f);
    // 남은 정점은 네 귀퉁이다.
    for (uint32 corner = 0; corner < reduced.Value().triangleCount * 3; ++corner) {
        const Vec3& position = mesh.positions[mesh.indices[corner]];
        CHECK(math::Min(math::Abs(position.x), math::Abs(position.x - 16.0f)) < 1.0e-3f);
        CHECK(math::Min(math::Abs(position.y), math::Abs(position.y - 16.0f)) < 1.0e-3f);
        CHECK(math::Abs(position.z) < 1.0e-3f);
    }
}

TEST(MeshSimplify_ErrorGrowsAsTrianglesShrink) {
    SystemAllocator allocator;
    float previous = 0.0f;
    const uint32 targets[] = {1000, 500, 250, 125, 60};
    for (const uint32 target : targets) {
        TestMesh mesh(allocator);
        REQUIRE(AppendSphere(32, 32, 100.0f, mesh));
        auto reduced = SimplifyMesh(InputOf(mesh, target));
        REQUIRE(reduced);
        const MeshSimplifyResult& result = reduced.Value();
        CHECK(result.triangleCount <= target);
        CHECK(result.triangleCount > target / 2);
        CHECK(result.error >= previous);
        previous = result.error;
        // 구에서 벗어난 거리는 반지름의 절반보다 훨씬 작다.
        for (uint32 corner = 0; corner < result.triangleCount * 3; ++corner) {
            const float length = mesh.positions[mesh.indices[corner]].Length();
            CHECK(math::Abs(length - 100.0f) < 20.0f);
        }
    }

    CHECK(previous > 0.0f);
}

TEST(MeshSimplify_StopsAtTheErrorLimit) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendSphere(32, 32, 100.0f, mesh));
    MeshSimplifyInput input = InputOf(mesh, 4);
    input.maxError = 0.5f;
    auto reduced = SimplifyMesh(input);
    REQUIRE(reduced);
    CHECK(reduced.Value().error <= 0.5f);
    CHECK(reduced.Value().triangleCount > 60);
    CHECK(reduced.Value().triangleCount < 1984);
}

TEST(MeshSimplify_LockedVerticesKeepTheirBits) {
    SystemAllocator allocator;
    const MeshSimplifyMode modes[] = {MeshSimplifyMode::KeepSeams, MeshSimplifyMode::CrossSeams,
                                      MeshSimplifyMode::IgnoreTopology};
    for (const MeshSimplifyMode mode : modes) {
        TestMesh mesh(allocator);
        const auto bumpy = [](uint32 x, uint32 y) noexcept {
            return static_cast<float>((x * 7 + y * 5) % 3) * 0.2f;
        };
        REQUIRE(AppendGrid(24, Vec3(), bumpy, mesh));
        const usize vertexCount = mesh.positions.Size();
        Array<Vec3> original(allocator);
        Array<uint8> flags(allocator);
        Array<float> attributes(allocator);
        REQUIRE(original.TryAppend(mesh.positions.View()));
        REQUIRE(flags.TryResize(vertexCount));
        REQUIRE(attributes.TryResize(vertexCount));
        for (usize vertex = 0; vertex < vertexCount; ++vertex) {
            const bool border =
                vertex % 25 == 0 || vertex % 25 == 24 || vertex < 25 || vertex >= vertexCount - 25;
            flags[vertex] = border ? MeshSimplifyVertexLocked : uint8{0};
            attributes[vertex] = static_cast<float>(vertex % 11);
        }

        const float weights[] = {0.01f};
        MeshSimplifyInput input = InputOf(mesh, 200);
        input.mode = mode;
        input.vertexFlags = flags.View();
        input.attributes = Span<float>(attributes.Data(), attributes.Size());
        input.attributeWeights = weights;
        auto reduced = SimplifyMesh(input);
        REQUIRE(reduced);
        CHECK(reduced.Value().triangleCount < 1152);
        Array<uint8> used(allocator);
        REQUIRE(used.TryResize(vertexCount));
        for (uint32 corner = 0; corner < reduced.Value().triangleCount * 3; ++corner) {
            used[mesh.indices[corner]] = 1;
        }

        for (usize vertex = 0; vertex < vertexCount; ++vertex) {
            if (flags[vertex] != 0) {
                CHECK(used[vertex] == 1);
                CHECK(SameBits(mesh.positions[vertex], original[vertex]));
                CHECK(attributes[vertex] == static_cast<float>(vertex % 11));
            }
        }
    }
}

// 위치가 같은 정점 가운데 하나만 잠가도 그 자리의 정점이 모두 남는다.
TEST(MeshSimplify_LocksEveryVertexAtThePosition) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendGrid(8, Vec3(), FlatHeight, mesh));
    REQUIRE(AppendGrid(8, Vec3(8.0f, 0.0f, 0.0f), FlatHeight, mesh));
    Array<uint8> flags(allocator);
    REQUIRE(flags.TryResize(mesh.positions.Size()));
    // 앞 격자의 오른쪽 변 가운데 정점이다. 뒤 격자의 왼쪽 변에 같은 위치의 정점이 있다.
    const uint32 left = 4 * 9 + 8;
    const uint32 right = 81 + 4 * 9;
    flags[left] = MeshSimplifyVertexLocked;
    MeshSimplifyInput input = InputOf(mesh, 4);
    input.vertexFlags = flags.View();
    auto reduced = SimplifyMesh(input);
    REQUIRE(reduced);
    bool usedLeft = false;
    bool usedRight = false;
    for (uint32 corner = 0; corner < reduced.Value().triangleCount * 3; ++corner) {
        usedLeft = usedLeft || mesh.indices[corner] == left;
        usedRight = usedRight || mesh.indices[corner] == right;
    }

    CHECK(usedLeft);
    CHECK(usedRight);
    CHECK(SameBits(mesh.positions[left], Vec3(8.0f, 4.0f, 0.0f)));
    CHECK(SameBits(mesh.positions[right], Vec3(8.0f, 4.0f, 0.0f)));
}

// 정점을 나눠 가진 두 면은 경계를 넘지 않고 줄고, 경계에 틈이 생기지 않는다.
TEST(MeshSimplify_KeepsMaterialSeams) {
    SystemAllocator allocator;
    const MeshSimplifyMode modes[] = {MeshSimplifyMode::KeepSeams, MeshSimplifyMode::CrossSeams};
    for (const MeshSimplifyMode mode : modes) {
        TestMesh mesh(allocator);
        REQUIRE(AppendGrid(16, Vec3(), FlatHeight, mesh));
        const auto first = static_cast<uint32>(mesh.positions.Size());
        REQUIRE(AppendGrid(16, Vec3(16.0f, 0.0f, 0.0f), FlatHeight, mesh));
        Array<uint8> flags(allocator);
        REQUIRE(flags.TryResize(mesh.positions.Size()));
        for (uint8& value : flags) {
            value = MeshSimplifyVertexKeepSeam;
        }

        MeshSimplifyInput input = InputOf(mesh, 4);
        input.mode = mode;
        input.vertexFlags = flags.View();
        auto reduced = SimplifyMesh(input);
        REQUIRE(reduced);
        CHECK(reduced.Value().triangleCount == 4);
        double area[2] = {};
        for (uint32 triangle = 0; triangle < reduced.Value().triangleCount; ++triangle) {
            const uint32* const corners = mesh.indices.Data() + triangle * 3;
            const uint32 side = corners[0] >= first ? 1 : 0;
            for (uint32 corner = 0; corner < 3; ++corner) {
                const Vec3& position = mesh.positions[corners[corner]];
                CHECK((corners[corner] >= first) == (side == 1));
                CHECK(side == 1 ? position.x > 15.999f : position.x < 16.001f);
            }

            const Vec3 a = mesh.positions[corners[0]];
            const Vec3 cross =
                Cross(mesh.positions[corners[1]] - a, mesh.positions[corners[2]] - a);
            area[side] += 0.5 * static_cast<double>(cross.Length());
        }

        CHECK(math::Abs(area[0] - 256.0) < 0.01);
        CHECK(math::Abs(area[1] - 256.0) < 0.01);
    }
}

// 가중치가 큰 속성은 모양이 평면이어도 삼각형을 남긴다. 가중치가 0이면 값도 결과도 바뀌지 않는다.
TEST(MeshSimplify_AttributeWeightsKeepTriangles) {
    SystemAllocator allocator;
    uint32 counts[2] = {};
    const float cases[] = {0.0f, 10.0f};
    for (uint32 index = 0; index < 2; ++index) {
        TestMesh mesh(allocator);
        REQUIRE(AppendGrid(16, Vec3(), FlatHeight, mesh));
        Array<float> attributes(allocator);
        REQUIRE(attributes.TryResize(mesh.positions.Size()));
        for (usize vertex = 0; vertex < attributes.Size(); ++vertex) {
            const float x = mesh.positions[vertex].x - 8.0f;
            const float y = mesh.positions[vertex].y - 8.0f;
            attributes[vertex] = x * x + y * y < 20.0f ? 1.0f : 0.0f;
        }

        const float weights[] = {cases[index]};
        MeshSimplifyInput input = InputOf(mesh, 2);
        input.maxError = 0.5f;
        input.attributes = Span<float>(attributes.Data(), attributes.Size());
        input.attributeWeights = weights;
        auto reduced = SimplifyMesh(input);
        REQUIRE(reduced);
        counts[index] = reduced.Value().triangleCount;
        CHECK(reduced.Value().error <= 0.5f);
        if (index == 0) {
            for (const float value : attributes) {
                CHECK(value == 0.0f || value == 1.0f);
            }
        }
    }

    CHECK(counts[0] == 2);
    CHECK(counts[1] > 20);
}

// 간격이 가중치 수보다 크면 남는 값은 보지 않고 바꾸지도 않는다. 그 값이 있어도 결과는 같다.
TEST(MeshSimplify_LeavesTrailingValuesAlone) {
    SystemAllocator allocator;
    TestMesh packed(allocator);
    TestMesh spaced(allocator);
    REQUIRE(AppendSphere(20, 40, 10.0f, packed));
    REQUIRE(AppendSphere(20, 40, 10.0f, spaced));
    constexpr usize Stride = 4;
    Array<float> tight(allocator);
    Array<float> loose(allocator);
    REQUIRE(tight.TryResize(packed.positions.Size()));
    REQUIRE(loose.TryResize(packed.positions.Size() * Stride));
    for (usize vertex = 0; vertex < tight.Size(); ++vertex) {
        tight[vertex] = packed.positions[vertex].z * 0.1f;
        loose[vertex * Stride] = tight[vertex];
        for (usize extra = 1; extra < Stride; ++extra) {
            loose[vertex * Stride + extra] = static_cast<float>(vertex * Stride + extra);
        }
    }

    const float weights[] = {1.0f};
    MeshSimplifyInput input = InputOf(packed, 200);
    input.attributes = Span<float>(tight.Data(), tight.Size());
    input.attributeWeights = weights;
    auto first = SimplifyMesh(input);
    REQUIRE(first);
    input = InputOf(spaced, 200);
    input.attributes = Span<float>(loose.Data(), loose.Size());
    input.attributeWeights = weights;
    input.attributeStride = Stride;
    auto second = SimplifyMesh(input);
    REQUIRE(second);
    REQUIRE(first.Value().triangleCount == second.Value().triangleCount);
    CHECK(first.Value().error == second.Value().error);
    for (usize index = 0; index < usize{first.Value().triangleCount} * 3; ++index) {
        CHECK(packed.indices[index] == spaced.indices[index]);
    }

    for (usize vertex = 0; vertex < tight.Size(); ++vertex) {
        CHECK(SameBits(packed.positions[vertex], spaced.positions[vertex]));
        CHECK(loose[vertex * Stride] == tight[vertex]);
        for (usize extra = 1; extra < Stride; ++extra) {
            CHECK(loose[vertex * Stride + extra] == static_cast<float>(vertex * Stride + extra));
        }
    }
}

// 메시를 키워도 같은 가중치면 같은 모양으로 줄고 오차는 크기만큼 커진다.
TEST(MeshSimplify_AttributeWeightsFollowTheSize) {
    SystemAllocator allocator;
    constexpr float Scales[] = {1.0f, 64.0f};
    uint32 counts[2] = {};
    float errors[2] = {};
    for (uint32 index = 0; index < 2; ++index) {
        TestMesh mesh(allocator);
        REQUIRE(AppendGrid(16, Vec3(), FlatHeight, mesh));
        Array<float> attributes(allocator);
        REQUIRE(attributes.TryResize(mesh.positions.Size()));
        for (usize vertex = 0; vertex < attributes.Size(); ++vertex) {
            const float x = mesh.positions[vertex].x - 8.0f;
            attributes[vertex] = x * x * 0.2f;
            mesh.positions[vertex] *= Scales[index];
        }

        const float weights[] = {1.0f};
        MeshSimplifyInput input = InputOf(mesh, 60);
        input.attributes = Span<float>(attributes.Data(), attributes.Size());
        input.attributeWeights = weights;
        auto reduced = SimplifyMesh(input);
        REQUIRE(reduced);
        counts[index] = reduced.Value().triangleCount;
        errors[index] = reduced.Value().error;
    }

    CHECK(counts[0] == counts[1]);
    CHECK(errors[0] > 0.01f);
    CHECK(math::Abs(errors[1] / errors[0] - 64.0f) < 0.1f);
}

TEST(MeshSimplify_LockBordersKeepsTheOutline) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendGrid(16, Vec3(), FlatHeight, mesh));
    MeshSimplifyInput input = InputOf(mesh, 2);
    input.lockBorders = true;
    auto reduced = SimplifyMesh(input);
    REQUIRE(reduced);
    // 둘레 정점 64개를 모두 쓰는 삼각형 분할은 62개보다 적을 수 없다.
    CHECK(reduced.Value().triangleCount >= 62);
    CHECK(reduced.Value().triangleCount < 512);
}

TEST(MeshSimplify_SameInputSameBits) {
    SystemAllocator allocator;
    TestMesh left(allocator);
    TestMesh right(allocator);
    REQUIRE(AppendSphere(24, 40, 50.0f, left));
    REQUIRE(AppendSphere(24, 40, 50.0f, right));
    auto first = SimplifyMesh(InputOf(left, 300));
    auto second = SimplifyMesh(InputOf(right, 300));
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.Value().triangleCount == second.Value().triangleCount);
    CHECK(first.Value().error == second.Value().error);
    CHECK(platform::MemoryCompare(left.positions.Data(), right.positions.Data(),
                                  left.positions.Size() * sizeof(Vec3)) == 0);
    CHECK(platform::MemoryCompare(left.indices.Data(), right.indices.Data(),
                                  first.Value().triangleCount * 3 * sizeof(uint32)) == 0);
}

TEST(MeshSimplify_DegenerateInputs) {
    SystemAllocator allocator;
    auto empty = SimplifyMesh(MeshSimplifyInput{});
    REQUIRE(empty);
    CHECK(empty.Value().triangleCount == 0);

    // 모든 정점이 한 점이면 줄이지 않는다.
    Vec3 points[3] = {Vec3(1.0f, 2.0f, 3.0f), Vec3(1.0f, 2.0f, 3.0f), Vec3(1.0f, 2.0f, 3.0f)};
    uint32 indices[3] = {0, 1, 2};
    MeshSimplifyInput input;
    input.positions = points;
    input.indices = indices;
    auto collapsed = SimplifyMesh(input);
    REQUIRE(collapsed);
    CHECK(collapsed.Value().triangleCount == 1);
    CHECK(collapsed.Value().error == 0.0f);
}

TEST(MeshSimplify_RejectsBadInput) {
    Vec3 points[3] = {Vec3(), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)};
    uint32 indices[3] = {0, 1, 2};
    float attributes[3] = {};
    const float weights[] = {1.0f};
    const uint8 flags[2] = {};
    MeshSimplifyInput good;
    good.positions = points;
    good.indices = indices;
    good.attributes = attributes;
    good.attributeWeights = weights;
    REQUIRE(SimplifyMesh(good));

    const auto rejected = [](const MeshSimplifyInput& input) noexcept {
        auto result = SimplifyMesh(input);
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    MeshSimplifyInput input = good;
    input.indices = Span<uint32>(indices, 2);
    CHECK(rejected(input));
    input = good;
    input.positions = Span<Vec3>(points, 2);
    CHECK(rejected(input));
    input = good;
    input.attributes = Span<float>(attributes, 2);
    CHECK(rejected(input));
    input = good;
    input.vertexFlags = flags;
    CHECK(rejected(input));
    float wide[6] = {};
    input = good;
    input.attributes = wide;
    CHECK(rejected(input));
    input.attributeStride = 2;
    CHECK(SimplifyMesh(input));
    input.attributes = attributes;
    input.attributeStride = 0;
    CHECK(SimplifyMesh(input));
    const float two[] = {1.0f, 1.0f};
    input.attributes = wide;
    input.attributeWeights = two;
    input.attributeStride = 1;
    CHECK(rejected(input));
    input = good;
    input.maxError = -1.0f;
    CHECK(rejected(input));
    const float negative[] = {-1.0f};
    input = good;
    input.attributeWeights = negative;
    CHECK(rejected(input));
    attributes[1] = platform::PlatformMath::QuietNaN<float>();
    CHECK(rejected(good));
    attributes[1] = 0.0f;
    points[2].z = platform::PlatformMath::Infinity<float>();
    CHECK(rejected(good));
    points[2].z = 0.0f;
    indices[1] = 3;
    CHECK(rejected(good));
}

// 떨어진 사각형 카드 100개다. 경계를 잠그면 접을 모서리가 없어 모두 남는다. removeSmallParts가
// 참이면 작은 카드부터 통째로 없어진다.
TEST(MeshSimplify_RemovesSmallParts) {
    constexpr uint32 Parts = 100;
    constexpr uint32 Target = 80;
    constexpr uint32 Corners[6] = {0, 1, 2, 2, 1, 3};
    Vec3 positions[Parts * 4];
    uint32 indices[Parts * 6] = {};
    const auto run = [&](bool removes) noexcept {
        for (uint32 part = 0; part < Parts; ++part) {
            const float at = static_cast<float>(part) * 200.0f;
            const float size = 1.0f + static_cast<float>(part);
            const uint32 first = part * 4;
            positions[first] = Vec3(at, 0.0f, 0.0f);
            positions[first + 1] = Vec3(at + size, 0.0f, 0.0f);
            positions[first + 2] = Vec3(at, size, 0.0f);
            positions[first + 3] = Vec3(at + size, size, 0.0f);
            for (uint32 corner = 0; corner < 6; ++corner) {
                indices[part * 6 + corner] = first + Corners[corner];
            }
        }

        MeshSimplifyInput input;
        input.positions = Span<Vec3>(positions, Parts * 4);
        input.indices = Span<uint32>(indices, Parts * 6);
        input.targetTriangles = Target;
        input.lockBorders = true;
        input.removeSmallParts = removes;
        auto reduced = SimplifyMesh(input);
        CHECK(reduced);
        return reduced ? reduced.Value().triangleCount : 0u;
    };
    CHECK(run(false) == Parts * 2);
    const uint32 kept = run(true);
    CHECK(kept <= Target && kept > 0 && kept % 2 == 0);
    // 남은 것은 가장 큰 카드들이다.
    for (uint32 index = 0; index < kept * 3; ++index) {
        CHECK(indices[index] / 4 >= Parts - kept / 2);
    }
}

// 크기가 같은 카드는 앞 번호나 좌표가 작은 쪽부터 없어지지 않고 메시 전체에서 고르게 남는다. 카드가
// 메시에 견줘 아주 작아도(1/5000) 그렇다.
TEST(MeshSimplify_EqualPartsStaySpreadEvenly) {
    constexpr uint32 Bands = 8;
    SystemAllocator allocator;
    const float spacings[] = {40.0f, 400.0f};
    const uint32 targets[] = {2048, 512};
    for (const float spacing : spacings) {
        for (const uint32 target : targets) {
            TestMesh mesh(allocator);
            REQUIRE(AppendCards(spacing, mesh));
            MeshSimplifyInput input = InputOf(mesh, target);
            input.mode = MeshSimplifyMode::CrossSeams;
            auto reduced = SimplifyMesh(input);
            REQUIRE(reduced);
            const uint32 kept = reduced.Value().triangleCount;
            CHECK(kept <= target && kept + 8 >= target);
            uint32 rows[Bands] = {};
            uint32 columns[Bands] = {};
            for (uint32 triangle = 0; triangle < kept; ++triangle) {
                const uint32 card = mesh.indices[static_cast<usize>(triangle) * 3] / 4;
                ++rows[card / CardColumns / (CardColumns / Bands)];
                ++columns[card % CardColumns / (CardColumns / Bands)];
            }

            const uint32 even = target / Bands;
            for (uint32 band = 0; band < Bands; ++band) {
                CHECK(rows[band] * 2 >= even && rows[band] * 2 <= even * 3);
                CHECK(columns[band] * 2 >= even && columns[band] * 2 <= even * 3);
            }
        }
    }
}

// 줄이는 동안 조각의 차례와 자리를 바꾸지만 결과에는 드러나지 않는다.
TEST(MeshSimplify_PartsReturnToTheirPlaces) {
    constexpr uint32 Target = 1024;
    SystemAllocator allocator;
    TestMesh source(allocator);
    REQUIRE(AppendCards(400.0f, source));
    // 어느 삼각형에도 쓰이지 않는 정점이다.
    REQUIRE(source.positions.TryPushBack(Vec3(-3.0f, 7.0f, 11.0f)));
    Array<uint8> flags(allocator);
    REQUIRE(flags.TryResize(source.positions.Size()));
    // 100장마다 한 장을 잠근다.
    for (usize vertex = 0; vertex < flags.Size(); ++vertex) {
        flags[vertex] = vertex / 4 % 100 == 0 ? MeshSimplifyVertexLocked : uint8{0};
    }

    for (const MeshSimplifyMode mode :
         {MeshSimplifyMode::KeepSeams, MeshSimplifyMode::CrossSeams}) {
        TestMesh mesh(allocator);
        REQUIRE(mesh.positions.TryAppend(source.positions.View()));
        REQUIRE(mesh.indices.TryAppend(source.indices.View()));
        MeshSimplifyInput input = InputOf(mesh, Target);
        input.mode = mode;
        input.vertexFlags = flags.View();
        auto reduced = SimplifyMesh(input);
        REQUIRE(reduced);
        const uint32 kept = reduced.Value().triangleCount;
        CHECK(kept <= Target && kept > Target / 2);
        uint32 previous = 0;
        uint32 locked = 0;
        for (uint32 triangle = 0; triangle < kept; ++triangle) {
            const uint32* const corners = &mesh.indices[static_cast<usize>(triangle) * 3];
            const uint32 card = corners[0] / 4;
            // 조각의 차례는 입력과 같고, 삼각형은 한 조각의 정점만 쓴다.
            CHECK(card >= previous && corners[1] / 4 == card && corners[2] / 4 == card);
            previous = card;
            locked += card % 100 == 0 ? 1 : 0;
            for (uint32 corner = 0; corner < 3; ++corner) {
                const Vec3 inside = mesh.positions[corners[corner]] - source.positions[card * 4];
                CHECK(inside.x > -0.1f && inside.x < CardSize + 0.1f);
                CHECK(inside.y > -0.1f && inside.y < CardSize + 0.1f);
                CHECK(math::Abs(inside.z) < 0.1f);
            }
        }

        // 잠근 카드는 41장 모두 그대로 남는다.
        CHECK(locked == 41 * 2);
        for (usize vertex = 0; vertex < flags.Size(); ++vertex) {
            if (flags[vertex] != 0) {
                CHECK(SameBits(mesh.positions[vertex], source.positions[vertex]));
            }
        }

        CHECK(SameBits(mesh.positions.Last(), source.positions.Last()));
    }
}

// 접을 모서리가 없는 카드 셋을 삼각형 하나까지 줄이라고 하면 조각을 없애다 모두 없어진다.
// keepLargestPart는 가장 큰 카드를 처음 그대로 남긴다.
TEST(MeshSimplify_KeepsLargestPart) {
    constexpr uint32 Parts = 3;
    constexpr float Sizes[Parts] = {4.0f, 64.0f, 8.0f};
    constexpr uint32 Corners[6] = {0, 1, 2, 2, 1, 3};
    Vec3 positions[Parts * 4];
    float attributes[Parts * 4] = {};
    uint32 indices[Parts * 6] = {};
    constexpr float Weights[1] = {1.0f};
    const auto run = [&](bool keeps, uint32 target, MeshSimplifyMode mode) noexcept {
        for (uint32 part = 0; part < Parts; ++part) {
            const float at = static_cast<float>(part) * 100.0f;
            for (uint32 corner = 0; corner < 4; ++corner) {
                const float across = (corner & 1) != 0 ? Sizes[part] : 0.0f;
                const float up = (corner & 2) != 0 ? Sizes[part] : 0.0f;
                positions[part * 4 + corner] = Vec3(at + across, up, 0.0f);
                attributes[part * 4 + corner] = static_cast<float>(corner);
            }

            for (uint32 corner = 0; corner < 6; ++corner) {
                indices[part * 6 + corner] = part * 4 + Corners[corner];
            }
        }

        MeshSimplifyInput input;
        input.positions = Span<Vec3>(positions, Parts * 4);
        input.attributes = Span<float>(attributes, Parts * 4);
        input.attributeWeights = Weights;
        input.indices = Span<uint32>(indices, Parts * 6);
        input.targetTriangles = target;
        input.lockBorders = true;
        input.mode = mode;
        input.removeSmallParts = true;
        input.keepLargestPart = keeps;
        auto reduced = SimplifyMesh(input);
        CHECK(reduced);
        return reduced ? reduced.Value() : MeshSimplifyResult{};
    };
    for (const MeshSimplifyMode mode :
         {MeshSimplifyMode::KeepSeams, MeshSimplifyMode::CrossSeams}) {
        CHECK(run(false, 1, mode).triangleCount == 0);
        const MeshSimplifyResult kept = run(true, 1, mode);
        REQUIRE(kept.triangleCount == 2);
        // 없앤 조각의 크기가 오차에 든다.
        CHECK(kept.error > 0.0f && kept.error < 64.0f);
        for (uint32 corner = 0; corner < 6; ++corner) {
            CHECK(indices[corner] == 4 + Corners[corner]);
        }

        CHECK(SameBits(positions[7], Vec3(164.0f, 64.0f, 0.0f)) && attributes[7] == 3.0f);
        // 모두 없어지지 않는 목표와 0에서는 켜도 같다.
        CHECK(run(true, 2, mode).triangleCount == run(false, 2, mode).triangleCount);
        CHECK(run(true, 0, mode).triangleCount == 0);
    }
}

} // namespace mesh_simplify_tests_file
