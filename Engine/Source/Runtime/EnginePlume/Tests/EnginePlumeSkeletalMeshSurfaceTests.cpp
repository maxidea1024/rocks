#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <TestSupport/Test.h>

#include "EnginePlumePortVmReference.h"
#include "EnginePlumeSkeletalMeshSurfaceScene.h"

// PU8g4c SkeletalMesh 삼각형·정점 함수 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "함수 golden" — 기준 식은 9.21.6절 뜻을
// double로 옮긴 것, PUD358): 수·유효·index, bind 데이터(Normal = Z), Skinned 넷(bind·SkinOnTheFly·
// PreSkin 소스, 범위 밖 삼각형 (0, (1, 0, 0)), 이전 기저는 이전 변환, 속도는 Lerp 안 함),
// 삼각형 정점 데이터(clamp·Normal = Z), 정점 데이터·Skinned 넷(dt 0 속도 0), 색(sRGB 풀기
// 없음)·UV(채널 clamp·채널 0), 필터 삼각형·정점(UE 섹션 BaseIndex 값과 다름), 정점 창 없음 기본값,
// 빈 영역 방어 값. 고친 UE 자리(PUD368)는 UE 식 값과 다름도 단언한다. 난수 함수는
// EnginePlumeSkeletalMeshRandomTests.cpp가 본다.
namespace engine_plume_skeletal_mesh_surface_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_port_vm_test;
using namespace rocks::engine_plume_skeletal_mesh_test;
namespace names = rocks::skeletal_mesh_port;

// 비교 허용(경우 크기의 ulp 배수)과 크기다: 위치는 장면 크기 256, 속도는 512(dt 0.5), 방향은 1.
constexpr uint32 SurfaceUlps = 16;
constexpr double PositionScale = 256.0;
constexpr double VelocityScale = 512.0;
constexpr double UnitScale = 1.0;
// 출력 칸: Position 0, Velocity 3, Normal 6, Binormal 9, Tangent 12(Skinned). bind 데이터는
// Position 0, Normal 3, Binormal 6, Tangent 9.
constexpr uint32 SurfaceStride = 15;
constexpr float Interp = 0.25f;
constexpr float BaryX = 0.2f;
constexpr float BaryY = 0.3f;
constexpr float BaryZ = 0.5f;

constexpr int32 OnlyA[] = {RegionA};
constexpr int32 OnlyB[] = {RegionB};
constexpr int32 BothRegions[] = {RegionA, RegionB};
constexpr int32 OnlyEmpty[] = {RegionEmpty};

uint32 I(int32 value) noexcept {
    return static_cast<uint32>(value);
}

uint32 F(float value) noexcept {
    return FloatBits(value);
}

Transform PreviousTransform() noexcept {
    return Transform(Quatd::Identity(), Vec3d(4.0, 5.0, 6.0), Vec3d(1.0, 1.0, 1.0));
}

Transform CurrentTransform() noexcept {
    return Transform(SceneTurn(), Vec3d(10.0, 20.0, 30.0), Vec3d(2.0, 1.0, 1.0));
}

Vec3d Bary() noexcept {
    return Vec3d(BaryX, BaryY, BaryZ);
}

Vec3d Scaled(const Vec3d& value, double scale) noexcept {
    return Vec3d(value.x * scale, value.y * scale, value.z * scale);
}

Vec3d CrossD(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

Vec3d Unit(const Vec3d& value) noexcept {
    const double length = math::Sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
    return length > 0.0 ? Scaled(value, 1.0 / length) : value;
}

Vec3d Velocity(const Vec3d& current, const Vec3d& previous) noexcept {
    return Scaled(current - previous, 1.0 / SceneDeltaSeconds);
}

// 행 row의 float 성분 [first, first + count)가 expected와 크기 scale의 16 ulp 안에서 같은가.
bool NearN(const PortVmResult& result, int32 row, uint32 first, const double* expected,
           uint32 count, double scale) noexcept {
    if (!result.ran || first + count > result.outputs) {
        return false;
    }

    const double tolerance = static_cast<double>(UlpAt(scale)) * SurfaceUlps;
    for (uint32 index = 0; index < count; ++index) {
        if (!(math::Abs(static_cast<double>(result.Float(row, first + index)) - expected[index]) <=
              tolerance)) {
            return false;
        }
    }

    return true;
}

bool Near3(const PortVmResult& result, int32 row, uint32 first, const Vec3d& expected,
           double scale) noexcept {
    const double values[] = {expected.x, expected.y, expected.z};
    return NearN(result, row, first, values, 3, scale);
}

// 정점 위치·기저 소스다(9.21.6절 공통 "skinning 모드").
enum class Source {
    Bind,
    Skinned,
    PreSkin,
};

// 행 벡터 행렬 m으로 점(point 참)·방향을 바꾼다(무게 255 하나 — 행렬 그대로).
Vec3d SkinD(const SkinningMatrix& m, const Vec3d& value, bool point) noexcept {
    double out[3] = {};
    for (int column = 0; column < SkinningMatrixColumns; ++column) {
        out[column] = value.x * m.columns[column][0] + value.y * m.columns[column][1] +
                      value.z * m.columns[column][2] + (point ? m.columns[column][3] : 0.0);
    }

    return Vec3d(out[0], out[1], out[2]);
}

struct RefVertexValue {
    Vec3d position;
    RefBasis basis;
};

// 정점 vertex의 위치·기저(로컬)다. bind 기저: X = 접선, Z = 법선, Y = sign × (Z × X).
RefVertexValue RefVertex(const SkinnedMeshLodVertices& lod, uint32 vertex, Source source,
                         bool previous) noexcept {
    const Vec3d position = ToDouble(lod.Position(vertex));
    const Vec3d x = ToDouble(lod.Tangent(vertex));
    const Vec3d z = ToDouble(lod.Normal(vertex));
    const Vec3d y = Scaled(CrossD(z, x), lod.BinormalSign(vertex));
    if (source == Source::Bind) {
        return RefVertexValue{position, RefBasis{x, y, z}};
    }

    const SkinningMatrix m = SurfaceMatrix(SurfaceBones[vertex], previous);
    RefVertexValue value{SkinD(m, position, true),
                         RefBasis{SkinD(m, x, false), SkinD(m, y, false), SkinD(m, z, false)}};
    if (source == Source::PreSkin) {
        value.position.z += PreSkinMarker;
    }

    return value;
}

Vec3d Place(const Vec3d& value, bool world, bool previous) noexcept {
    return world ? RefPoint(previous ? PreviousTransform() : CurrentTransform(), value) : value;
}

Vec3d Direct(const Vec3d& value, bool world, bool previous) noexcept {
    return world ? RefUnit(previous ? PreviousTransform() : CurrentTransform(), value) : value;
}

RefBasis LerpBasis(const RefBasis& a, const RefBasis& b, double t) noexcept {
    return RefBasis{RefLerp(a.x, b.x, t), RefLerp(a.y, b.y, t), RefLerp(a.z, b.z, t)};
}

struct RefSurface {
    Vec3d position;
    Vec3d velocity;
    Vec3d normal;
    Vec3d binormal;
    Vec3d tangent;
};

bool SurfaceNear(const PortVmResult& result, int32 row, uint32 first,
                 const RefSurface& expected) noexcept {
    return Near3(result, row, first, expected.position, PositionScale) &&
           Near3(result, row, first + 3, expected.velocity, VelocityScale) &&
           Near3(result, row, first + 6, expected.normal, UnitScale) &&
           Near3(result, row, first + 9, expected.binormal, UnitScale) &&
           Near3(result, row, first + 12, expected.tangent, UnitScale);
}

// 삼각형 triangle·무게중심 bary의 세 정점 값 합(로컬)이다.
RefVertexValue TriangleValue(const SkinnedMeshLodVertices& lod, int32 triangle, const Vec3d& bary,
                             Source source, bool previous) noexcept {
    RefVertexValue corners[3];
    for (uint32 k = 0; k < 3; ++k) {
        corners[k] =
            RefVertex(lod, SurfaceIndices[static_cast<uint32>(triangle) * 3 + k], source, previous);
    }

    return RefVertexValue{
        RefBary(corners[0].position, corners[1].position, corners[2].position, bary),
        RefBasis{RefBary(corners[0].basis.x, corners[1].basis.x, corners[2].basis.x, bary),
                 RefBary(corners[0].basis.y, corners[1].basis.y, corners[2].basis.y, bary),
                 RefBary(corners[0].basis.z, corners[1].basis.z, corners[2].basis.z, bary)}};
}

RefBasis DirectBasis(const RefBasis& basis, bool world, bool previous) noexcept {
    return RefBasis{Direct(basis.x, world, previous), Direct(basis.y, world, previous),
                    Direct(basis.z, world, previous)};
}

// GetSkinnedTriangleData 기준(9.21.6절): 범위 밖 삼각형은 (0, (1, 0, 0)), 속도는 Lerp하지 않은
// 지금·이전 위치, 보간 기저는 이전 기저(이전 변환)와 지금 기저의 Lerp, 기저는 정규화.
RefSurface ExpectedTriangle(const SkinnedMeshLodVertices& lod, int32 triangle, Vec3d bary,
                            Source source, bool world, const float* interp) noexcept {
    if (triangle < 0 || triangle >= SurfaceTriangleCount) {
        triangle = 0;
        bary = Vec3d(1.0, 0.0, 0.0);
    }

    const RefVertexValue now = TriangleValue(lod, triangle, bary, source, false);
    const RefVertexValue before = TriangleValue(lod, triangle, bary, source, true);
    const Vec3d nowPosition = Place(now.position, world, false);
    const Vec3d beforePosition = Place(before.position, world, true);
    RefSurface surface;
    surface.position = nowPosition;
    surface.velocity = Velocity(nowPosition, beforePosition);
    RefBasis basis = DirectBasis(now.basis, world, false);
    if (interp != nullptr) {
        surface.position = RefLerp(beforePosition, nowPosition, *interp);
        basis = LerpBasis(DirectBasis(before.basis, world, true), basis, *interp);
    }

    surface.normal = Unit(basis.z);
    surface.binormal = Unit(basis.y);
    surface.tangent = Unit(basis.x);
    return surface;
}

// 정점 하나의 Skinned 기준(GetSkinnedTriangleVertexData 꼭짓점·GetSkinnedVertexData): 기저는
// 지금 기저의 단위 벡터 변환(로컬은 정규화 없음).
RefSurface ExpectedVertex(const SkinnedMeshLodVertices& lod, uint32 vertex, Source source,
                          bool world, const float* interp) noexcept {
    const RefVertexValue now = RefVertex(lod, vertex, source, false);
    const RefVertexValue before = RefVertex(lod, vertex, source, true);
    const Vec3d nowPosition = Place(now.position, world, false);
    const Vec3d beforePosition = Place(before.position, world, true);
    RefSurface surface;
    surface.position =
        interp != nullptr ? RefLerp(beforePosition, nowPosition, *interp) : nowPosition;
    surface.velocity = Velocity(nowPosition, beforePosition);
    surface.normal = Direct(now.basis.z, world, false);
    surface.binormal = Direct(now.basis.y, world, false);
    surface.tangent = Direct(now.basis.x, world, false);
    return surface;
}

int32 ClampTo(int32 value, int32 count) noexcept {
    return value < 0 ? 0 : value >= count ? count - 1 : value;
}

// 장면 소스를 둔다(Bind는 공유 skinning 없음).
bool UseSource(SkeletalMeshSurface& surface, Source source) noexcept {
    if (source == Source::Bind) {
        return true;
    }

    return surface.UseSkinning(source == Source::PreSkin
                                   ? PlumeSkeletalMeshSkinningMode::PreSkin
                                   : PlumeSkeletalMeshSkinningMode::SkinOnTheFly);
}

SurfaceOptions WithRegions(Span<const int32> regions, bool areaWeighted = false,
                           bool lodTable = true) noexcept {
    SurfaceOptions options;
    options.regions = regions;
    options.areaWeighted = areaWeighted;
    options.lodTable = lodTable;
    return options;
}

// 수: 삼각형 4·정점 8, 필터 수는 모드마다(영역 없음 = 섹션 합 또는 LOD 표 원소 수, 영역 = 영역 합).
TEST(EnginePlumeSkeletalMeshSurface_Counts) {
    const struct {
        SurfaceOptions options;
        int32 triangles;
        int32 vertices;
    } cases[] = {
        {WithRegions({}, false, false), 4, 8},
        {WithRegions({}, false, true), 4, 8},
        {WithRegions(Span<const int32>(OnlyA)), 1, 3},
        {WithRegions(Span<const int32>(OnlyB), true), 3, 5},
        {WithRegions(Span<const int32>(BothRegions), true), 4, 8},
        {WithRegions(Span<const int32>(BothRegions)), 4, 8},
        {WithRegions(Span<const int32>(OnlyEmpty)), 0, 0},
    };
    for (const auto& item : cases) {
        SkeletalMeshSurface surface(item.options);
        REQUIRE(surface.ready);
        const PortVmResult triangles = surface.Run(names::GetTriangleCount, {});
        const PortVmResult vertices = surface.Run(names::GetVertexCount, {});
        const PortVmResult filtered = surface.Run(names::GetFilteredTriangleCount, {});
        const PortVmResult filteredVertices = surface.Run(names::GetFilteredVertexCount, {});
        REQUIRE((triangles.ran && vertices.ran && filtered.ran && filteredVertices.ran));
        CHECK(triangles.Int(0, 0) == SurfaceTriangleCount);
        CHECK(vertices.Int(0, 0) == static_cast<int32>(SurfaceVertexCount));
        CHECK(filtered.Int(0, 0) == item.triangles);
        CHECK(filteredVertices.Int(0, 0) == item.vertices);
    }
}

// index(clamp)·유효(−1 거짓 — UE는 tri ≥ 0을 보지 않음, PUD368 (l)).
TEST(EnginePlumeSkeletalMeshSurface_IndicesAndValidity) {
    SkeletalMeshSurface surface;
    REQUIRE(surface.ready);
    const uint32 triangles[] = {I(-1), I(2), I(9)};
    const uint32 expected[3][3] = {{0, 1, 2}, {3, 5, 6}, {3, 6, 7}};
    for (const StringView function : {names::GetTriangleIndices, names::GetTriCoordVertices}) {
        const PortVmResult result = surface.Run(function, Span<const uint32>(triangles), 3);
        REQUIRE(result.ran);
        for (int32 row = 0; row < 3; ++row) {
            for (uint32 k = 0; k < 3; ++k) {
                CHECK(result.Int(row, k) == static_cast<int32>(expected[row][k]));
            }
        }
    }

    const uint32 coords[] = {F(0.0f), F(0.0f), F(0.0f), I(-1), F(0.0f), F(0.0f), F(0.0f), I(0),
                             F(0.0f), F(0.0f), F(0.0f), I(3),  F(0.0f), F(0.0f), F(0.0f), I(4)};
    const PortVmResult valid = surface.Run(names::IsValidTriCoord, Span<const uint32>(coords), 4);
    REQUIRE(valid.ran);
    CHECK(valid.Int(0, 0) == 0);
    CHECK(valid.Int(1, 0) == PortVmTrue);
    CHECK(valid.Int(2, 0) == PortVmTrue);
    CHECK(valid.Int(3, 0) == 0);
}

// bind 데이터: 무게중심 위치와 Normal = Z·Binormal = Y·Tangent = X(UE는 Normal에 X — PUD368 (o)).
// 삼각형은 clamp다.
TEST(EnginePlumeSkeletalMeshSurface_TriangleData) {
    SkeletalMeshSurface surface;
    REQUIRE(surface.ready);
    const SkinnedMeshLodVertices& lod = surface.Window();
    const int32 triangles[] = {-1, 0, 2, 9};
    uint32 inputs[4 * 4] = {};
    for (int32 row = 0; row < 4; ++row) {
        inputs[row * 4] = F(BaryX);
        inputs[row * 4 + 1] = F(BaryY);
        inputs[row * 4 + 2] = F(BaryZ);
        inputs[row * 4 + 3] = I(triangles[row]);
    }

    const PortVmResult result = surface.Run(names::GetTriangleData, Span<const uint32>(inputs), 4);
    REQUIRE(result.ran);
    for (int32 row = 0; row < 4; ++row) {
        const RefVertexValue value = TriangleValue(
            lod, ClampTo(triangles[row], SurfaceTriangleCount), Bary(), Source::Bind, false);
        CHECK(Near3(result, row, 0, value.position, PositionScale));
        CHECK(Near3(result, row, 3, value.basis.z, UnitScale));
        CHECK(Near3(result, row, 6, value.basis.y, UnitScale));
        CHECK(Near3(result, row, 9, value.basis.x, UnitScale));
    }

    const RefVertexValue first = TriangleValue(lod, 0, Bary(), Source::Bind, false);
    CHECK(!Near3(result, 1, 3, first.basis.x, UnitScale));
}

// Skinned 넷 × 소스 셋(bind·SkinOnTheFly·PreSkin, 공유 항목이 있어도 None 모드면 bind): 범위 밖
// 삼각형은 (0, (1, 0, 0)). 보간 속도는 Lerp 안 한 위치(UE Lerp 위치 — PUD368 (j)), 이전 기저는 이전
// 변환(UE 지금 변환 — PUD368 (q)).
TEST(EnginePlumeSkeletalMeshSurface_SkinnedTriangle) {
    const Source sources[] = {Source::Bind, Source::Skinned, Source::PreSkin};
    const int32 triangles[] = {0, 2, -1, 7};
    constexpr int32 Rows = 4;
    uint32 plain[Rows * 4] = {};
    uint32 lerped[Rows * 5] = {};
    for (int32 row = 0; row < Rows; ++row) {
        const uint32 values[] = {F(BaryX), F(BaryY), F(BaryZ), I(triangles[row])};
        for (int32 index = 0; index < 4; ++index) {
            plain[row * 4 + index] = values[index];
            lerped[row * 5 + index] = values[index];
        }

        lerped[row * 5 + 4] = F(Interp);
    }

    const float interp = Interp;
    for (const Source source : sources) {
        SkeletalMeshSurface surface;
        REQUIRE((surface.ready && UseSource(surface, source)));
        surface.scene.SetTransforms(PreviousTransform(), CurrentTransform());
        const SkinnedMeshLodVertices& lod = surface.Window();
        const struct {
            StringView function;
            bool world;
            bool interpolated;
        } cases[] = {{names::GetSkinnedTriangleData, false, false},
                     {names::GetSkinnedTriangleDataWS, true, false},
                     {names::GetSkinnedTriangleDataInterpolated, false, true},
                     {names::GetSkinnedTriangleDataWSInterpolated, true, true}};
        for (const auto& item : cases) {
            const PortVmResult result =
                item.interpolated ? surface.Run(item.function, Span<const uint32>(lerped), Rows)
                                  : surface.Run(item.function, Span<const uint32>(plain), Rows);
            REQUIRE(result.ran);
            for (int32 row = 0; row < Rows; ++row) {
                CHECK(SurfaceNear(result, row, 0,
                                  ExpectedTriangle(lod, triangles[row], Bary(), source, item.world,
                                                   item.interpolated ? &interp : nullptr)));
            }
        }

        if (source != Source::Skinned) {
            continue;
        }

        // UE 식: 보간 속도 = (Lerp 위치 − 이전) / dt, 이전 기저 = 지금 변환.
        const PortVmResult world = surface.Run(names::GetSkinnedTriangleDataWSInterpolated,
                                               Span<const uint32>(lerped), Rows);
        REQUIRE(world.ran);
        const RefSurface expected = ExpectedTriangle(lod, 2, Bary(), source, true, &interp);
        const RefVertexValue now = TriangleValue(lod, 2, Bary(), source, false);
        const RefVertexValue before = TriangleValue(lod, 2, Bary(), source, true);
        const Vec3d beforePosition = Place(before.position, true, true);
        CHECK(!Near3(world, 1, 3, Velocity(expected.position, beforePosition), VelocityScale));
        const Vec3d currentFrame = Unit(
            RefLerp(Direct(before.basis.z, true, false), Direct(now.basis.z, true, false), interp));
        CHECK(!Near3(world, 1, 6, currentFrame, UnitScale));
    }

    // 공유 항목이 있어도 None 모드면 bind 값이다.
    SkeletalMeshSurface none;
    REQUIRE((none.ready && none.UseSkinning(PlumeSkeletalMeshSkinningMode::SkinOnTheFly)));
    none.scene.state.skinningMode = PlumeSkeletalMeshSkinningMode::None;
    none.scene.SetTransforms(PreviousTransform(), CurrentTransform());
    const PortVmResult result =
        none.Run(names::GetSkinnedTriangleDataWS, Span<const uint32>(plain), Rows);
    REQUIRE(result.ran);
    for (int32 row = 0; row < Rows; ++row) {
        CHECK(SurfaceNear(
            result, row, 0,
            ExpectedTriangle(none.Window(), triangles[row], Bary(), Source::Bind, true, nullptr)));
    }
}

// 삼각형 정점 데이터 넷: 삼각형 clamp(UE는 자르지 않음 — PUD368 (r)), 꼭짓점마다 위치·속도·
// Normal = Z(UE Normal·Tangent 바뀜 — PUD368 (s)), 기저는 정규화 없는 단위 벡터 변환.
TEST(EnginePlumeSkeletalMeshSurface_SkinnedTriangleVertex) {
    const int32 triangles[] = {2, -1, 9};
    constexpr int32 Rows = 3;
    const uint32 plain[] = {I(2), I(-1), I(9)};
    const uint32 lerped[] = {I(2), F(Interp), I(-1), F(Interp), I(9), F(Interp)};
    const float interp = Interp;
    for (const Source source : {Source::Bind, Source::Skinned, Source::PreSkin}) {
        SkeletalMeshSurface surface;
        REQUIRE((surface.ready && UseSource(surface, source)));
        surface.scene.SetTransforms(PreviousTransform(), CurrentTransform());
        const SkinnedMeshLodVertices& lod = surface.Window();
        const struct {
            StringView function;
            bool world;
            bool interpolated;
        } cases[] = {{names::GetSkinnedTriangleVertexData, false, false},
                     {names::GetSkinnedTriangleVertexDataWS, true, false},
                     {names::GetSkinnedTriangleVertexDataInterpolated, false, true},
                     {names::GetSkinnedTriangleVertexDataWSInterpolated, true, true}};
        for (const auto& item : cases) {
            const PortVmResult result =
                item.interpolated ? surface.Run(item.function, Span<const uint32>(lerped), Rows)
                                  : surface.Run(item.function, Span<const uint32>(plain), Rows);
            REQUIRE(result.ran);
            REQUIRE(result.outputs == 3 * SurfaceStride);
            for (int32 row = 0; row < Rows; ++row) {
                const int32 triangle = ClampTo(triangles[row], SurfaceTriangleCount);
                for (uint32 k = 0; k < 3; ++k) {
                    const uint32 vertex = SurfaceIndices[static_cast<uint32>(triangle) * 3 + k];
                    CHECK(SurfaceNear(result, row, k * SurfaceStride,
                                      ExpectedVertex(lod, vertex, source, item.world,
                                                     item.interpolated ? &interp : nullptr)));
                }
            }

            // 정점 3(접선 Z축·법선 X축)의 Normal은 X 값이 아니다.
            const RefVertexValue corner = RefVertex(lod, 3, source, false);
            CHECK(!Near3(result, 0, 6, Direct(corner.basis.x, item.world, false), UnitScale));
        }
    }
}

// bind 정점 데이터: 위치와 Z·Y·X(clamp).
TEST(EnginePlumeSkeletalMeshSurface_VertexData) {
    SkeletalMeshSurface surface;
    REQUIRE(surface.ready);
    const SkinnedMeshLodVertices& lod = surface.Window();
    const int32 vertices[] = {-1, 3, 99};
    const uint32 inputs[] = {I(-1), I(3), I(99)};
    const PortVmResult result = surface.Run(names::GetVertexData, Span<const uint32>(inputs), 3);
    REQUIRE(result.ran);
    for (int32 row = 0; row < 3; ++row) {
        const uint32 vertex =
            static_cast<uint32>(ClampTo(vertices[row], static_cast<int32>(SurfaceVertexCount)));
        const RefVertexValue value = RefVertex(lod, vertex, Source::Bind, false);
        CHECK(Near3(result, row, 0, value.position, PositionScale));
        CHECK(Near3(result, row, 3, value.basis.z, UnitScale));
        CHECK(Near3(result, row, 6, value.basis.y, UnitScale));
        CHECK(Near3(result, row, 9, value.basis.x, UnitScale));
    }
}

// Skinned 정점 넷 × 소스 셋(clamp), dt 0이면 속도 0(UE inf — PUD368 (i)).
TEST(EnginePlumeSkeletalMeshSurface_SkinnedVertex) {
    const int32 vertices[] = {5, -2, 50};
    constexpr int32 Rows = 3;
    const uint32 plain[] = {I(5), I(-2), I(50)};
    const uint32 lerped[] = {I(5), F(Interp), I(-2), F(Interp), I(50), F(Interp)};
    const float interp = Interp;
    for (const Source source : {Source::Bind, Source::Skinned, Source::PreSkin}) {
        SkeletalMeshSurface surface;
        REQUIRE((surface.ready && UseSource(surface, source)));
        surface.scene.SetTransforms(PreviousTransform(), CurrentTransform());
        const SkinnedMeshLodVertices& lod = surface.Window();
        const struct {
            StringView function;
            bool world;
            bool interpolated;
        } cases[] = {{names::GetSkinnedVertexData, false, false},
                     {names::GetSkinnedVertexDataWS, true, false},
                     {names::GetSkinnedVertexDataInterpolated, false, true},
                     {names::GetSkinnedVertexDataInterpolatedWS, true, true}};
        for (const auto& item : cases) {
            const PortVmResult result =
                item.interpolated ? surface.Run(item.function, Span<const uint32>(lerped), Rows)
                                  : surface.Run(item.function, Span<const uint32>(plain), Rows);
            REQUIRE(result.ran);
            for (int32 row = 0; row < Rows; ++row) {
                const uint32 vertex = static_cast<uint32>(
                    ClampTo(vertices[row], static_cast<int32>(SurfaceVertexCount)));
                CHECK(SurfaceNear(result, row, 0,
                                  ExpectedVertex(lod, vertex, source, item.world,
                                                 item.interpolated ? &interp : nullptr)));
            }
        }

        surface.scene.state.frameDeltaSeconds = 0.0f;
        const PortVmResult still = surface.Run(names::GetSkinnedVertexDataInterpolatedWS,
                                               Span<const uint32>(lerped), Rows);
        REQUIRE(still.ran);
        for (int32 row = 0; row < Rows; ++row) {
            CHECK(Near3(still, row, 3, Vec3d::Zero(), VelocityScale));
        }
    }
}

// 정점 색은 sRGB를 풀지 않는다(UE ReinterpretAsLinear — StaticMesh 포트의 sRGB 풀기와 다름).
// 정점은 clamp(UE Clamp 인자 바뀜 — PUD368 (w)), 색이 없으면 흰색이다.
TEST(EnginePlumeSkeletalMeshSurface_Colors) {
    SkeletalMeshSurface surface;
    REQUIRE(surface.ready);
    const auto color = [](uint32 vertex, uint32 channel) noexcept {
        return static_cast<double>(SurfaceColors[vertex][channel]) / 255.0;
    };
    const int32 vertices[] = {-3, 6, 50};
    const uint32 inputs[] = {I(-3), I(6), I(50)};
    const PortVmResult result = surface.Run(names::GetVertexColor, Span<const uint32>(inputs), 3);
    REQUIRE(result.ran);
    for (int32 row = 0; row < 3; ++row) {
        const uint32 vertex =
            static_cast<uint32>(ClampTo(vertices[row], static_cast<int32>(SurfaceVertexCount)));
        const double expected[] = {color(vertex, 0), color(vertex, 1), color(vertex, 2),
                                   color(vertex, 3)};
        CHECK(NearN(result, row, 0, expected, 4, UnitScale));
    }

    // 정점 0의 파랑 128: 128 / 255(sRGB 풀면 약 0.216).
    CHECK(!(math::Abs(static_cast<double>(result.Float(0, 2)) - RefSrgb(128)) < 0.01));

    const uint32 coord[] = {F(BaryX), F(BaryY), F(BaryZ), I(2)};
    const PortVmResult triangle = surface.Run(names::GetTriColor, Span<const uint32>(coord));
    REQUIRE(triangle.ran);
    const uint32 corners[] = {3, 5, 6};
    const float bary[] = {BaryX, BaryY, BaryZ};
    double mixed[4] = {};
    for (uint32 channel = 0; channel < 4; ++channel) {
        for (uint32 k = 0; k < 3; ++k) {
            mixed[channel] += color(corners[k], channel) * bary[k];
        }
    }

    CHECK(NearN(triangle, 0, 0, mixed, 4, UnitScale));

    SurfaceOptions plain;
    plain.colors = false;
    SkeletalMeshSurface white(plain);
    REQUIRE(white.ready);
    const double one[] = {1.0, 1.0, 1.0, 1.0};
    const PortVmResult vertexWhite =
        white.Run(names::GetVertexColor, Span<const uint32>(inputs), 3);
    const PortVmResult triangleWhite = white.Run(names::GetTriColor, Span<const uint32>(coord));
    REQUIRE((vertexWhite.ran && triangleWhite.ran));
    CHECK(NearN(vertexWhite, 2, 0, one, 4, UnitScale));
    CHECK(NearN(triangleWhite, 0, 0, one, 4, UnitScale));
}

// UV: 정점·UV set 모두 clamp(정점 UV는 UE가 set을 자르지 않음 — PUD368 (x)), 채널 0 LOD는 0이다.
TEST(EnginePlumeSkeletalMeshSurface_Uvs) {
    SkeletalMeshSurface surface;
    REQUIRE(surface.ready);
    const auto uv = [](uint32 vertex, int32 set) noexcept {
        const float* value = SurfaceUv(static_cast<uint32>(set), vertex);
        return Vec3d(value[0], value[1], 0.0);
    };
    const int32 rows[4][2] = {{1, 0}, {5, 1}, {6, 7}, {-1, -2}};
    const uint32 inputs[] = {I(1), I(0), I(5), I(1), I(6), I(7), I(-1), I(-2)};
    const PortVmResult vertex = surface.Run(names::GetVertexUV, Span<const uint32>(inputs), 4);
    REQUIRE(vertex.ran);
    for (int32 row = 0; row < 4; ++row) {
        const Vec3d expected =
            uv(static_cast<uint32>(ClampTo(rows[row][0], static_cast<int32>(SurfaceVertexCount))),
               ClampTo(rows[row][1], 2));
        const double values[] = {expected.x, expected.y};
        CHECK(NearN(vertex, row, 0, values, 2, UnitScale));
    }

    const int32 sets[] = {1, 9, -1};
    const uint32 coords[] = {F(BaryX), F(BaryY), F(BaryZ), I(0), I(1),
                             F(BaryX), F(BaryY), F(BaryZ), I(0), I(9),
                             F(BaryX), F(BaryY), F(BaryZ), I(0), I(-1)};
    const PortVmResult triangle = surface.Run(names::GetTriUV, Span<const uint32>(coords), 3);
    REQUIRE(triangle.ran);
    for (int32 row = 0; row < 3; ++row) {
        const int32 set = ClampTo(sets[row], 2);
        const Vec3d mixed = RefBary(uv(0, set), uv(1, set), uv(2, set), Bary());
        const double values[] = {mixed.x, mixed.y};
        CHECK(NearN(triangle, row, 0, values, 2, UnitScale));
    }

    SurfaceOptions bare;
    bare.uvChannels = 0;
    SkeletalMeshSurface none(bare);
    REQUIRE(none.ready);
    const PortVmResult vertexZero = none.Run(names::GetVertexUV, Span<const uint32>(inputs), 4);
    const PortVmResult triangleZero = none.Run(names::GetTriUV, Span<const uint32>(coords), 3);
    REQUIRE((vertexZero.ran && triangleZero.ran));
    for (int32 row = 0; row < 3; ++row) {
        CHECK((vertexZero.Float(row, 0) == 0.0f && vertexZero.Float(row, 1) == 0.0f));
        CHECK((triangleZero.Float(row, 0) == 0.0f && triangleZero.Float(row, 1) == 0.0f));
    }
}

// 정점 유효는 0 ≤ v < 정점 수(UE는 음수가 참 — PUD368 (t)), 필터 정점 유효도 필터를 보지 않는다.
// 필터 정점 At: 영역 없음 = 번호 그대로, 영역 하나 = clamp, 여럿 = 차례로 넘음(끝 넘으면 0).
TEST(EnginePlumeSkeletalMeshSurface_VertexQueries) {
    const uint32 checks[] = {I(-1), I(0), I(7), I(8)};
    const int32 valid[] = {0, PortVmTrue, PortVmTrue, 0};
    SkeletalMeshSurface plain;
    SkeletalMeshSurface single(WithRegions(Span<const int32>(OnlyA)));
    REQUIRE((plain.ready && single.ready));
    for (SkeletalMeshSurface* surface : {&plain, &single}) {
        for (const StringView function : {names::IsValidVertex, names::IsValidFilteredVertex}) {
            const PortVmResult result = surface->Run(function, Span<const uint32>(checks), 4);
            REQUIRE(result.ran);
            for (int32 row = 0; row < 4; ++row) {
                CHECK(result.Int(row, 0) == valid[row]);
            }
        }
    }

    SkeletalMeshSurface onlyB(WithRegions(Span<const int32>(OnlyB)));
    SkeletalMeshSurface both(WithRegions(Span<const int32>(BothRegions)));
    REQUIRE((onlyB.ready && both.ready));
    const struct {
        SkeletalMeshSurface* surface;
        int32 inputs[5];
        int32 expected[5];
    } cases[] = {
        {&plain, {12, -2, 3, 0, 7}, {12, -2, 3, 0, 7}},
        {&single, {-1, 1, 9, 0, 2}, {0, 1, 2, 0, 2}},
        {&onlyB, {2, -5, 99, 0, 4}, {5, 3, 7, 3, 7}},
        {&both, {0, 3, 7, 8, -4}, {0, 3, 7, 0, 0}},
    };
    for (const auto& item : cases) {
        uint32 inputs[5] = {};
        for (int32 row = 0; row < 5; ++row) {
            inputs[row] = I(item.inputs[row]);
        }

        const PortVmResult result =
            item.surface->Run(names::GetFilteredVertex, Span<const uint32>(inputs), 5);
        REQUIRE(result.ran);
        for (int32 row = 0; row < 5; ++row) {
            CHECK(result.Int(row, 0) == item.expected[row]);
        }
    }
}

// 필터 삼각형 At: 영역 없음·면적 끔은 섹션을 차례로 넘어 그 섹션 첫 삼각형 + 나머지(UE는 섹션
// BaseIndex + 나머지 — PUD368 (m)), 면적 켬은 번호 그대로, 영역은 목록 차례, 음수는 0, 결과는
// clamp(끝을 넘으면 0). 무게중심은 입력 그대로다.
TEST(EnginePlumeSkeletalMeshSurface_FilteredTriangle) {
    SkeletalMeshSurface sections(WithRegions({}, false, false));
    SkeletalMeshSurface table;
    SkeletalMeshSurface onlyB(WithRegions(Span<const int32>(OnlyB)));
    SkeletalMeshSurface both(WithRegions(Span<const int32>(BothRegions), true));
    REQUIRE((sections.ready && table.ready && onlyB.ready && both.ready));
    const struct {
        SkeletalMeshSurface* surface;
        int32 inputs[5];
        int32 expected[5];
    } cases[] = {
        {&sections, {0, 1, 2, 4, -1}, {0, 1, 2, 0, 0}},
        {&table, {0, 2, 7, -3, 3}, {0, 2, 3, 0, 3}},
        {&onlyB, {0, 1, 9, -1, 2}, {1, 2, 3, 1, 3}},
        {&both, {0, 1, 3, 4, -2}, {0, 1, 3, 0, 0}},
    };
    for (const auto& item : cases) {
        uint32 inputs[5 * 4] = {};
        for (int32 row = 0; row < 5; ++row) {
            inputs[row * 4] = I(item.inputs[row]);
            inputs[row * 4 + 1] = F(BaryX);
            inputs[row * 4 + 2] = F(BaryY);
            inputs[row * 4 + 3] = F(BaryZ);
        }

        const PortVmResult result =
            item.surface->Run(names::GetFilteredTriangle, Span<const uint32>(inputs), 5);
        REQUIRE(result.ran);
        for (int32 row = 0; row < 5; ++row) {
            CHECK(result.Int(row, 3) == item.expected[row]);
            CHECK((result.Float(row, 0) == BaryX && result.Float(row, 1) == BaryY &&
                   result.Float(row, 2) == BaryZ));
        }
    }

    // UE 식(섹션 S2 BaseIndex 3 + 나머지): 번호 1 → 3, 번호 2 → 4(clamp 3).
    const uint32 ue[] = {I(1), F(BaryX), F(BaryY), F(BaryZ), I(2), F(BaryX), F(BaryY), F(BaryZ)};
    const PortVmResult result = sections.Run(names::GetFilteredTriangle, Span<const uint32>(ue), 2);
    REQUIRE(result.ran);
    CHECK(result.Int(0, 3) != 3);
    CHECK(result.Int(1, 3) != 3);
}

// 정점 창이 없으면(서버 쿠킹 메시와 같은 결합) 수 0, bind 데이터 0·Z·Y·X축(삼각형)·모두 0(정점),
// Skinned는 위치 = handler(0)·단위축(삼각형은 변환 속도, 정점은 속도 0), 색 흰색, UV 0, 유효 거짓,
// 필터 At −1(삼각형은 무게중심 그대로), index 0.
TEST(EnginePlumeSkeletalMeshSurface_WithoutVertices) {
    SurfaceOptions options;
    options.vertices = false;
    SkeletalMeshSurface surface(options);
    REQUIRE(surface.ready);
    surface.scene.SetTransforms(PreviousTransform(), CurrentTransform());
    for (const StringView function :
         {names::GetTriangleCount, names::GetVertexCount, names::GetFilteredTriangleCount,
          names::GetFilteredVertexCount}) {
        const PortVmResult count = surface.Run(function, {});
        REQUIRE(count.ran);
        CHECK(count.Int(0, 0) == 0);
    }

    const uint32 coord[] = {F(BaryX), F(BaryY), F(BaryZ), I(1)};
    const PortVmResult data = surface.Run(names::GetTriangleData, Span<const uint32>(coord));
    REQUIRE(data.ran);
    CHECK(Near3(data, 0, 0, Vec3d::Zero(), PositionScale));
    CHECK(Near3(data, 0, 3, Vec3d(0.0, 0.0, 1.0), UnitScale));
    CHECK(Near3(data, 0, 6, Vec3d(0.0, 1.0, 0.0), UnitScale));
    CHECK(Near3(data, 0, 9, Vec3d(1.0, 0.0, 0.0), UnitScale));

    const Vec3d now = RefPoint(CurrentTransform(), Vec3d::Zero());
    const Vec3d before = RefPoint(PreviousTransform(), Vec3d::Zero());
    RefSurface triangle{now, Velocity(now, before), Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 1.0, 0.0),
                        Vec3d(1.0, 0.0, 0.0)};
    const PortVmResult skinned =
        surface.Run(names::GetSkinnedTriangleDataWS, Span<const uint32>(coord));
    REQUIRE(skinned.ran);
    CHECK(SurfaceNear(skinned, 0, 0, triangle));
    const uint32 lerpedCoord[] = {F(BaryX), F(BaryY), F(BaryZ), I(1), F(Interp)};
    const PortVmResult lerped =
        surface.Run(names::GetSkinnedTriangleDataWSInterpolated, Span<const uint32>(lerpedCoord));
    REQUIRE(lerped.ran);
    RefSurface lerpedTriangle = triangle;
    lerpedTriangle.position = RefLerp(before, now, Interp);
    CHECK(SurfaceNear(lerped, 0, 0, lerpedTriangle));

    const uint32 vertexLerp[] = {I(1), F(Interp)};
    const PortVmResult corners = surface.Run(names::GetSkinnedTriangleVertexDataWSInterpolated,
                                             Span<const uint32>(vertexLerp));
    REQUIRE(corners.ran);
    for (uint32 k = 0; k < 3; ++k) {
        CHECK(SurfaceNear(corners, 0, k * SurfaceStride, lerpedTriangle));
    }

    const uint32 vertexIn[] = {I(2)};
    RefSurface vertex = triangle;
    vertex.velocity = Vec3d::Zero();
    const PortVmResult skinnedVertex =
        surface.Run(names::GetSkinnedVertexDataWS, Span<const uint32>(vertexIn));
    const PortVmResult vertexData = surface.Run(names::GetVertexData, Span<const uint32>(vertexIn));
    REQUIRE((skinnedVertex.ran && vertexData.ran));
    CHECK(SurfaceNear(skinnedVertex, 0, 0, vertex));
    for (uint32 output = 0; output < 12; output += 3) {
        CHECK(Near3(vertexData, 0, output, Vec3d::Zero(), UnitScale));
    }

    const double one[] = {1.0, 1.0, 1.0, 1.0};
    const PortVmResult triColor = surface.Run(names::GetTriColor, Span<const uint32>(coord));
    const PortVmResult vertexColor =
        surface.Run(names::GetVertexColor, Span<const uint32>(vertexIn));
    REQUIRE((triColor.ran && vertexColor.ran));
    CHECK(NearN(triColor, 0, 0, one, 4, UnitScale));
    CHECK(NearN(vertexColor, 0, 0, one, 4, UnitScale));

    const uint32 uvCoord[] = {F(BaryX), F(BaryY), F(BaryZ), I(1), I(0)};
    const uint32 uvVertex[] = {I(2), I(0)};
    const PortVmResult triUv = surface.Run(names::GetTriUV, Span<const uint32>(uvCoord));
    const PortVmResult vertexUv = surface.Run(names::GetVertexUV, Span<const uint32>(uvVertex));
    REQUIRE((triUv.ran && vertexUv.ran));
    CHECK((triUv.Float(0, 0) == 0.0f && triUv.Float(0, 1) == 0.0f));
    CHECK((vertexUv.Float(0, 0) == 0.0f && vertexUv.Float(0, 1) == 0.0f));

    for (const StringView function :
         {names::IsValidVertex, names::IsValidFilteredVertex, names::IsValidTriCoord}) {
        const PortVmResult result = function == names::IsValidTriCoord
                                        ? surface.Run(function, Span<const uint32>(coord))
                                        : surface.Run(function, Span<const uint32>(vertexIn));
        REQUIRE(result.ran);
        CHECK(result.Int(0, 0) == 0);
    }

    const PortVmResult filteredVertex =
        surface.Run(names::GetFilteredVertex, Span<const uint32>(vertexIn));
    const uint32 filteredIn[] = {I(1), F(BaryX), F(BaryY), F(BaryZ)};
    const PortVmResult filtered =
        surface.Run(names::GetFilteredTriangle, Span<const uint32>(filteredIn));
    const PortVmResult indices =
        surface.Run(names::GetTriangleIndices, Span<const uint32>(vertexIn));
    REQUIRE((filteredVertex.ran && filtered.ran && indices.ran));
    CHECK(filteredVertex.Int(0, 0) == -1);
    CHECK(filtered.Int(0, 3) == -1);
    CHECK(filtered.Float(0, 1) == BaryY);
    for (uint32 k = 0; k < 3; ++k) {
        CHECK(indices.Int(0, k) == 0);
    }
}

// 빈 영역(초기화가 막는 길 — 방어 값): 필터 삼각형·정점 At은 −1이다.
TEST(EnginePlumeSkeletalMeshSurface_EmptyRegion) {
    for (const bool areaWeighted : {false, true}) {
        SkeletalMeshSurface surface(WithRegions(Span<const int32>(OnlyEmpty), areaWeighted));
        REQUIRE(surface.ready);
        const uint32 filteredIn[] = {I(0), F(BaryX), F(BaryY), F(BaryZ)};
        const uint32 vertexIn[] = {I(0)};
        const PortVmResult triangle =
            surface.Run(names::GetFilteredTriangle, Span<const uint32>(filteredIn));
        const PortVmResult vertex =
            surface.Run(names::GetFilteredVertex, Span<const uint32>(vertexIn));
        REQUIRE((triangle.ran && vertex.ran));
        CHECK(triangle.Int(0, 3) == -1);
        CHECK(vertex.Int(0, 0) == -1);
    }
}

} // namespace engine_plume_skeletal_mesh_surface_tests_file
