#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>

#include "EnginePlumeStaticMeshReference.h"
#include "EnginePlumeStaticMeshScene.h"

// PU8g3b StaticMesh VM 함수
// 시험이다(Docs/Design/Plume/09-DataPorts/09.20.10-Pu8g3EditorTestsDecisions.ko.md "함수 golden" —
// PUD358 기준 식): 정점·삼각형·소켓·섹션·기타·옛 함수를 시험 메시(섹션 다섯·정점 18·소켓 셋)와 이전
// 변환(이동만)·지금 변환(Z 90°·scale (2, 1, 1)·이동)으로 부른다. 고친 UE 자리 (PUD349)는 UE 식 값과
// 다름도 단언한다. 렌더 LOD는 접선 stream이 늘 있어(쿠킹 검증) "접선 수 ≠ 위치 수" 경우는 만들 수
// 없다. 같은 실행 안 두 함수의 카운터 차례는 PlumeVm 외부 함수 카운터 시험이 본다. 난수 함수는
// EnginePlumeStaticMeshRandomTests.cpp가 본다.
namespace engine_plume_static_mesh_function_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_static_mesh_test;
namespace names = rocks::static_mesh_port;

constexpr double HalfPi = 1.5707963267948966;

Transform PreviousTransform() noexcept {
    return Transform(Quatd::Identity(), Vec3d(4.0, 5.0, 6.0), Vec3d(1.0, 1.0, 1.0));
}

Transform CurrentTransform() noexcept {
    return Transform(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), HalfPi),
                     Vec3d(10.0, 20.0, 30.0), Vec3d(2.0, 1.0, 1.0));
}

uint32 I(int32 value) noexcept {
    return static_cast<uint32>(value);
}

uint32 F(float value) noexcept {
    return FloatBits(value);
}

Vec3d Velocity(const Vec3d& current, const Vec3d& previous) noexcept {
    const double inverse = 1.0 / SceneDeltaSeconds;
    return Vec3d((current.x - previous.x) * inverse, (current.y - previous.y) * inverse,
                 (current.z - previous.z) * inverse);
}

RefBasis LocalEnsureValid(RefBasis basis) noexcept {
    const double length = basis.y.x * basis.y.x + basis.y.y * basis.y.y + basis.y.z * basis.y.z;
    if (length <= 0.001) {
        return RefBasis{Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    }

    return basis;
}

RefBasis LerpBasis(const RefBasis& a, const RefBasis& b, double t) noexcept {
    return RefBasis{RefLerp(a.x, b.x, t), RefLerp(a.y, b.y, t), RefLerp(a.z, b.z, t)};
}

RefBasis UnitBasis(const Transform& transform, const RefBasis& basis) noexcept {
    return RefBasis{RefUnit(transform, basis.x), RefUnit(transform, basis.y),
                    RefUnit(transform, basis.z)};
}

RefBasis AxesBasis() noexcept {
    return RefBasis{Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
}

// 삼각형 t 세 정점 기저의 무게중심 합이다(9.20.7절 삼각형 기저 — 단위 변환 전).
RefBasis TriangleBasis(const StaticMeshLodVertices& lod, uint32 triangle,
                       const Vec3d& bary) noexcept {
    const RefBasis a = RefVertexBasis(lod, triangle * 3);
    const RefBasis b = RefVertexBasis(lod, triangle * 3 + 1);
    const RefBasis c = RefVertexBasis(lod, triangle * 3 + 2);
    return RefBasis{RefBary(a.x, b.x, c.x, bary), RefBary(a.y, b.y, c.y, bary),
                    RefBary(a.z, b.z, c.z, bary)};
}

Vec3d TrianglePosition(const StaticMeshLodVertices& lod, uint32 triangle,
                       const Vec3d& bary) noexcept {
    return RefBary(ToDouble(lod.Position(triangle * 3)), ToDouble(lod.Position(triangle * 3 + 1)),
                   ToDouble(lod.Position(triangle * 3 + 2)), bary);
}

double Distance(const Vec3d& a, const Vec3d& b) noexcept {
    const Vec3d d(a.x - b.x, a.y - b.y, a.z - b.z);
    return math::Sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

// VM 결과(float)와 기준(double)의 거리.
double Distance(const Vec3& a, const Vec3d& b) noexcept {
    return Distance(ToDouble(a), b);
}

// 장면과 두 변환을 채운 상태다.
struct Scene {
    explicit Scene(Span<const int32> slots = {}, Span<const String> filters = {},
                   bool withLod = true, bool areaWeighted = false) noexcept
        : mesh(areaWeighted), state(mesh, slots, filters, withLod) {
        state.SetTransforms(PreviousTransform(), CurrentTransform());
    }

    SceneVmResult Run(StringView function, std::initializer_list<uint32> inputs) noexcept {
        return RunSceneFunction(state, function, Span<const uint32>(inputs.begin(), inputs.size()));
    }

    SceneVmResult RunRows(StringView function, Span<const uint32> inputs, int32 rows) noexcept {
        return RunSceneFunction(state, function, inputs, rows);
    }

    const StaticMeshLodVertices& Lod() const noexcept {
        return state.state.lod.Value();
    }

    StaticMeshScene mesh;
    StaticMeshSceneState state;
};

constexpr int32 FilterSlot0[] = {0};

// 정점: 유효·수, 로컬·WS·Interpolated(기저는 한 번 변환 — UE 두 번 변환과 다름), 단위축 길, clamp,
// 색(sRGB → 선형), UV(채널 clamp).
TEST(EnginePlumeStaticMeshFunctions_Vertex) {
    Scene scene;
    REQUIRE((scene.mesh.ready && scene.state.ready));
    const StaticMeshLodVertices& lod = scene.Lod();
    const Transform previous = PreviousTransform();
    const Transform current = CurrentTransform();

    const uint32 validInputs[] = {I(-1), I(0), I(17), I(18)};
    const SceneVmResult valid =
        scene.RunRows(names::IsValidVertex, Span<const uint32>(validInputs), 4);
    REQUIRE(valid.ran);
    CHECK(valid.Int(0, 0) == 0);
    CHECK(valid.Int(1, 0) == -1);
    CHECK(valid.Int(2, 0) == -1);
    CHECK(valid.Int(3, 0) == 0);
    const SceneVmResult count = scene.Run(names::GetVertexCount, {});
    REQUIRE(count.ran);
    CHECK(count.Int(0, 0) == static_cast<int32>(SceneVertexCount));

    // 로컬: 위치 그대로, 속도 0, 기저 그대로(정규화 없음). 범위 밖은 clamp, 마지막 정점은 단위축.
    const struct {
        int32 input;
        uint32 vertex;
    } locals[] = {{4, 4}, {99, SceneDegenerateVertex}, {-3, 0}};
    for (const auto& local : locals) {
        const SceneVmResult result = scene.Run(names::GetVertex, {I(local.input)});
        const RefSurface expected{ToDouble(lod.Position(local.vertex)), Vec3d(),
                                  LocalEnsureValid(RefVertexBasis(lod, local.vertex))};
        CHECK(SurfaceNear(result, 0, 0, expected));
    }

    // WS: 위치 = 점 변환, 속도 = (지금 − 이전) / dt, 기저 = 역전치 단위 변환.
    const uint32 vertex = 4;
    const Vec3d local = ToDouble(lod.Position(vertex));
    const Vec3d now = RefPoint(current, local);
    const Vec3d before = RefPoint(previous, local);
    const RefBasis basis = RefVertexBasis(lod, vertex);
    const RefSurface world{now, Velocity(now, before), RefEnsureValid(current, basis)};
    CHECK(SurfaceNear(scene.Run(names::GetVertexWS, {I(vertex)}), 0, 0, world));
    // 단위축 정점의 WS 기저는 단위축의 단위 변환이다.
    const Vec3d degenerate = ToDouble(lod.Position(SceneDegenerateVertex));
    const RefSurface axes{RefPoint(current, degenerate),
                          Velocity(RefPoint(current, degenerate), RefPoint(previous, degenerate)),
                          UnitBasis(current, AxesBasis())};
    CHECK(SurfaceNear(scene.Run(names::GetVertexWS, {I(SceneDegenerateVertex)}), 0, 0, axes));

    // Interpolated: 위치 Lerp, 기저는 로컬 기저를 이전·지금 역전치로 한 번씩 변환해 Lerp.
    for (const float t : {0.0f, 0.5f, 1.0f}) {
        const RefSurface expected{
            RefLerp(before, now, t), Velocity(now, before),
            LerpBasis(RefEnsureValid(previous, basis), RefEnsureValid(current, basis), t)};
        const SceneVmResult result = scene.Run(names::GetVertexWSInterpolated, {I(vertex), F(t)});
        CHECK(SurfaceNear(result, 0, 0, expected));
        if (t == 1.0f) {
            // UE는 이미 변환한 기저를 한 번 더 변환한다(PUD349) — 회전·비균등 scale에서 다르다.
            const RefBasis twice = RefEnsureValid(current, RefEnsureValid(current, basis));
            CHECK(Distance(result.Vec(0, 12), twice.x) > 1e-3);
        }
    }

    // 색: sRGB → 선형, 알파는 / 255. 범위 밖은 clamp.
    for (const int32 input : {5, 99}) {
        const uint32 index = input > 17 ? 17u : static_cast<uint32>(input);
        const Color color = lod.VertexColor(index);
        const double expected[] = {RefSrgb(color.r), RefSrgb(color.g), RefSrgb(color.b),
                                   static_cast<double>(color.a) / 255.0};
        CHECK(RowNear(scene.Run(names::GetVertexColor, {I(input)}), 0, 0, expected, 4));
    }

    // UV: 채널은 [0, 채널 수 − 1]로 자른다.
    const struct {
        int32 set;
        uint32 channel;
    } uvs[] = {{1, 1}, {7, 1}, {-1, 0}};
    for (const auto& uv : uvs) {
        const Vec2 value = lod.TexCoord(uv.channel, vertex);
        const double expected[] = {value.x, value.y};
        CHECK(RowNear(scene.Run(names::GetVertexUV, {I(vertex), I(uv.set)}), 0, 0, expected, 2));
    }
}

// 정점 창이 없는 메시(정점 없이 쿠킹): 수 0, 유효 거짓, 위치 = 변환(0), 속도 0, 축 = 단위축 변환,
// 색 흰색, UV 0.
TEST(EnginePlumeStaticMeshFunctions_VertexWithoutVertices) {
    Scene scene({}, {}, false);
    REQUIRE((scene.mesh.ready && scene.state.ready));
    const Transform current = CurrentTransform();
    CHECK(scene.Run(names::GetVertexCount, {}).Int(0, 0) == 0);
    CHECK(scene.Run(names::IsValidVertex, {I(0)}).Int(0, 0) == 0);
    const RefSurface expected{current.translation, Vec3d(), UnitBasis(current, AxesBasis())};
    CHECK(SurfaceNear(scene.Run(names::GetVertexWS, {I(0)}), 0, 0, expected));
    const double white[] = {1.0, 1.0, 1.0, 1.0};
    CHECK(RowNear(scene.Run(names::GetVertexColor, {I(0)}), 0, 0, white, 4));
    const double zero[] = {0.0, 0.0};
    CHECK(RowNear(scene.Run(names::GetVertexUV, {I(0), I(0)}), 0, 0, zero, 2));
}

// 삼각형: 셋 무리의 유효·수·At(누적 찾기, 삼각형 하나 무리는 그 번호 — UE 0과 다름, 빈 무리 0),
// 위치·속도·기저(역전치 — UE transform 값과 다름), Interpolated, 색·UV 합, Indices, clamp.
TEST(EnginePlumeStaticMeshFunctions_Triangle) {
    Scene scene{Span<const int32>(FilterSlot0)};
    REQUIRE((scene.mesh.ready && scene.state.ready));
    const StaticMeshLodVertices& lod = scene.Lod();
    const Transform previous = PreviousTransform();
    const Transform current = CurrentTransform();
    CHECK(scene.Run(names::GetTriangleCount, {}).Int(0, 0) == 6);
    CHECK(scene.Run(names::GetFilteredTriangleCount, {}).Int(0, 0) == 3);
    CHECK(scene.Run(names::GetUnfilteredTriangleCount, {}).Int(0, 0) == 3);

    const uint32 validInputs[] = {I(-1), I(0), I(2), I(3)};
    for (const StringView function : {names::IsValidTriangle, names::IsValidFilteredTriangle,
                                      names::IsValidUnfilteredTriangle}) {
        const SceneVmResult result = scene.RunRows(function, Span<const uint32>(validInputs), 4);
        REQUIRE(result.ran);
        CHECK(result.Int(0, 0) == 0);
        CHECK(result.Int(1, 0) == -1);
        CHECK(result.Int(2, 0) == -1);
        CHECK(result.Int(3, 0) == (function == names::IsValidTriangle ? -1 : 0));
    }

    // 걸러진 무리 [S0(0–1), S4(5)], 나머지 [S1(2), S3(3–4)]. 범위 밖은 clamp.
    const uint32 atInputs[] = {I(-1), I(0), I(1), I(2), I(5)};
    const SceneVmResult filtered =
        scene.RunRows(names::GetFilteredTriangleAt, Span<const uint32>(atInputs), 5);
    const SceneVmResult unfiltered =
        scene.RunRows(names::GetUnfilteredTriangleAt, Span<const uint32>(atInputs), 5);
    REQUIRE((filtered.ran && unfiltered.ran));
    const int32 filteredAt[] = {0, 0, 1, 5, 5};
    const int32 unfilteredAt[] = {2, 2, 3, 4, 4};
    for (int32 row = 0; row < 5; ++row) {
        CHECK(filtered.Int(row, 0) == filteredAt[row]);
        CHECK(unfiltered.Int(row, 0) == unfilteredAt[row]);
    }

    // 표면: 삼각형 1, 무게중심 (0.2, 0.3, 0.5).
    const uint32 triangle = 1;
    const Vec3d bary(0.2, 0.3, 0.5);
    const float bx = 0.2f;
    const float by = 0.3f;
    const float bz = 0.5f;
    const Vec3d local = TrianglePosition(lod, triangle, bary);
    const RefBasis blend = TriangleBasis(lod, triangle, bary);
    CHECK(SurfaceNear(scene.Run(names::GetTriangle, {I(triangle), F(bx), F(by), F(bz)}), 0, 0,
                      RefSurface{local, Vec3d(), blend}));
    const Vec3d now = RefPoint(current, local);
    const Vec3d before = RefPoint(previous, local);
    const SceneVmResult world = scene.Run(names::GetTriangleWS, {I(triangle), F(bx), F(by), F(bz)});
    CHECK(SurfaceNear(world, 0, 0,
                      RefSurface{now, Velocity(now, before), UnitBasis(current, blend)}));
    // UE는 삼각형 기저만 transform으로 변환한다(PUD349): 비균등 scale·회전에서 다른 축이다.
    const Vec3d ueAxis =
        current.rotation.RotateVector(Vec3d(blend.x.x * 2.0, blend.x.y, blend.x.z));
    const double ueLength =
        math::Sqrt(ueAxis.x * ueAxis.x + ueAxis.y * ueAxis.y + ueAxis.z * ueAxis.z);
    CHECK(Distance(world.Vec(0, 12),
                   Vec3d(ueAxis.x / ueLength, ueAxis.y / ueLength, ueAxis.z / ueLength)) > 1e-3);
    const float t = 0.25f;
    CHECK(SurfaceNear(
        scene.Run(names::GetTriangleWSInterpolated, {I(triangle), F(bx), F(by), F(bz), F(t)}), 0, 0,
        RefSurface{RefLerp(before, now, t), Velocity(now, before),
                   LerpBasis(UnitBasis(previous, blend), UnitBasis(current, blend), t)}));

    // 색: 선형 색의 무게중심 합. UV: 채널 1의 합.
    double color[4] = {};
    for (uint32 corner = 0; corner < 3; ++corner) {
        const Color value = lod.VertexColor(triangle * 3 + corner);
        const double weight = corner == 0 ? bary.x : (corner == 1 ? bary.y : bary.z);
        color[0] += RefSrgb(value.r) * weight;
        color[1] += RefSrgb(value.g) * weight;
        color[2] += RefSrgb(value.b) * weight;
        color[3] += static_cast<double>(value.a) / 255.0 * weight;
    }

    CHECK(RowNear(scene.Run(names::GetTriangleColor, {I(triangle), F(bx), F(by), F(bz)}), 0, 0,
                  color, 4));
    double uv[2] = {};
    for (uint32 corner = 0; corner < 3; ++corner) {
        const Vec2 value = lod.TexCoord(1, triangle * 3 + corner);
        const double weight = corner == 0 ? bary.x : (corner == 1 ? bary.y : bary.z);
        uv[0] += value.x * weight;
        uv[1] += value.y * weight;
    }

    CHECK(RowNear(scene.Run(names::GetTriangleUV, {I(triangle), F(bx), F(by), F(bz), I(4)}), 0, 0,
                  uv, 2));

    // Indices: 삼각형 5, 범위 밖 9 → 5.
    for (const int32 input : {5, 9}) {
        const SceneVmResult indices = scene.Run(names::GetTriangleIndices, {I(input)});
        REQUIRE(indices.ran);
        CHECK(indices.Int(0, 0) == 15);
        CHECK(indices.Int(0, 1) == 16);
        CHECK(indices.Int(0, 2) == 17);
    }

    // 범위 밖 삼각형 99는 5다.
    const Vec3d last = TrianglePosition(lod, 5, bary);
    CHECK(SurfaceNear(scene.Run(names::GetTriangle, {I(99), F(bx), F(by), F(bz)}), 0, 0,
                      RefSurface{last, Vec3d(), TriangleBasis(lod, 5, bary)}));
}

// 삼각형 무리 모양: 삼각형 하나 무리의 At은 그 번호(UE 0 — PUD349), 빈 무리는 0·수 0.
TEST(EnginePlumeStaticMeshFunctions_TriangleGroups) {
    constexpr int32 SingleSlot[] = {1};
    Scene single{Span<const int32>(SingleSlot)};
    REQUIRE((single.mesh.ready && single.state.ready));
    CHECK(single.Run(names::GetFilteredTriangleCount, {}).Int(0, 0) == 1);
    CHECK(single.Run(names::GetFilteredTriangleAt, {I(0)}).Int(0, 0) == 2);

    constexpr int32 NoSlot[] = {7};
    Scene empty{Span<const int32>(NoSlot)};
    REQUIRE((empty.mesh.ready && empty.state.ready));
    CHECK(empty.Run(names::GetFilteredTriangleCount, {}).Int(0, 0) == 0);
    CHECK(empty.Run(names::GetFilteredTriangleAt, {I(0)}).Int(0, 0) == 0);
    CHECK(empty.Run(names::GetUnfilteredTriangleCount, {}).Int(0, 0) == 6);
    CHECK(empty.Run(names::GetUnfilteredTriangleAt, {I(5)}).Int(0, 0) == 5);
}

// 정점 창이 없는 삼각형 함수: 위치 = 변환(0), 속도 0, 단위축 변환, 흰색, UV 0, index 0.
TEST(EnginePlumeStaticMeshFunctions_TriangleWithoutVertices) {
    Scene scene({}, {}, false);
    REQUIRE((scene.mesh.ready && scene.state.ready));
    const Transform current = CurrentTransform();
    CHECK(scene.Run(names::GetTriangleCount, {}).Int(0, 0) == 0);
    const uint32 bary = F(1.0f / 3.0f);
    CHECK(SurfaceNear(scene.Run(names::GetTriangleWS, {I(0), bary, bary, bary}), 0, 0,
                      RefSurface{current.translation, Vec3d(), UnitBasis(current, AxesBasis())}));
    const double white[] = {1.0, 1.0, 1.0, 1.0};
    CHECK(RowNear(scene.Run(names::GetTriangleColor, {I(0), bary, bary, bary}), 0, 0, white, 4));
    const double zero[] = {0.0, 0.0};
    CHECK(RowNear(scene.Run(names::GetTriangleUV, {I(0), bary, bary, bary, I(0)}), 0, 0, zero, 2));
    const SceneVmResult indices = scene.Run(names::GetTriangleIndices, {I(0)});
    REQUIRE(indices.ran);
    CHECK((indices.Int(0, 0) == 0 && indices.Int(0, 1) == 0 && indices.Int(0, 2) == 0));
}

// 소켓 하나의 기대 출력(위치·회전·크기·속도 — 13 성분)이다.
void SocketExpected(const MeshSocket& socket, bool world, double t, double* out) noexcept {
    const Transform previous = PreviousTransform();
    const Transform current = CurrentTransform();
    const Quatd rotation = socket.relativeRotation.ToQuaternion();
    const Vec3d location = socket.relativeLocation;
    const Vec3d scale = socket.relativeScale;
    Vec3d position = location;
    Vec3d velocity;
    Quatd turned = rotation;
    Vec3d scaled = scale;
    if (world) {
        const Vec3d now = RefPoint(current, location);
        const Vec3d before = RefPoint(previous, location);
        position = RefLerp(before, now, t);
        velocity = Velocity(now, before);
        // t = 1은 Interpolated가 아닌 함수다(지금 회전 그대로 — Slerp의 부호 고르기를 거치지
        // 않는다).
        turned = t == 1.0 ? current.rotation * rotation
                          : Slerp(previous.rotation * rotation, current.rotation * rotation, t);
        scaled = RefLerp(
            Vec3d(scale.x * previous.scale.x, scale.y * previous.scale.y,
                  scale.z * previous.scale.z),
            Vec3d(scale.x * current.scale.x, scale.y * current.scale.y, scale.z * current.scale.z),
            t);
    }

    const double values[] = {position.x, position.y, position.z, turned.x, turned.y,
                             turned.z,   turned.w,   scaled.x,   scaled.y, scaled.z,
                             velocity.x, velocity.y, velocity.z};
    for (uint32 index = 0; index < 13; ++index) {
        out[index] = values[index];
    }
}

// 소켓: 필터 있음(대소문자 무시·없는 이름 건너뜀)·없음(목록 = 모든 소켓 — UE −1·기본값과 다름),
// 로컬·WS·Interpolated(Slerp), 크기 = 소켓 크기 ⊙ scale(UE 역전치 값과 다름), 번호 clamp.
TEST(EnginePlumeStaticMeshFunctions_Sockets) {
    Array<String> filters(SceneAllocator());
    String grip(SceneAllocator());
    String missing(SceneAllocator());
    REQUIRE((grip.TryAssign("grip") && missing.TryAssign("Missing") &&
             filters.TryPushBack(Move(grip)) && filters.TryPushBack(Move(missing))));
    Scene scene({}, filters.View());
    REQUIRE((scene.mesh.ready && scene.state.ready));
    const Span<const MeshSocket> sockets = scene.mesh.mesh.sockets.View();
    CHECK(scene.Run(names::GetSocketCount, {}).Int(0, 0) == 3);
    CHECK(scene.Run(names::GetFilteredSocketCount, {}).Int(0, 0) == 1);
    CHECK(scene.Run(names::GetUnfilteredSocketCount, {}).Int(0, 0) == 2);
    const uint32 filteredInputs[] = {I(0), I(5), I(-1)};
    const SceneVmResult filteredIndex =
        scene.RunRows(names::GetFilteredSocket, Span<const uint32>(filteredInputs), 3);
    const uint32 unfilteredInputs[] = {I(0), I(1), I(9)};
    const SceneVmResult unfilteredIndex =
        scene.RunRows(names::GetUnfilteredSocket, Span<const uint32>(unfilteredInputs), 3);
    REQUIRE((filteredIndex.ran && unfilteredIndex.ran));
    const int32 filteredExpected[] = {1, 1, 1};
    const int32 unfilteredExpected[] = {0, 2, 2};
    for (int32 row = 0; row < 3; ++row) {
        CHECK(filteredIndex.Int(row, 0) == filteredExpected[row]);
        CHECK(unfilteredIndex.Int(row, 0) == unfilteredExpected[row]);
    }

    double expected[13] = {};
    SocketExpected(sockets[1], false, 1.0, expected);
    CHECK(RowNear(scene.Run(names::GetSocketTransform, {I(1)}), 0, 0, expected, 13));
    SocketExpected(sockets[2], true, 1.0, expected);
    const SceneVmResult world = scene.Run(names::GetSocketTransformWS, {I(2)});
    CHECK(RowNear(world, 0, 0, expected, 13));
    // UE는 크기를 역전치로 방향 변환한다(PUD349): Z 90°·scale (2, 1, 1)에서 다른 값이다.
    const Vec3d ueScale = RefNormalVector(CurrentTransform(), sockets[2].relativeScale);
    CHECK(Distance(world.Vec(0, 7), ueScale) > 1e-3);
    SocketExpected(sockets[2], true, 0.5, expected);
    CHECK(RowNear(scene.Run(names::GetSocketTransformWSInterpolated, {I(2), F(0.5f)}), 0, 0,
                  expected, 13));
    // 범위 밖 번호는 clamp다.
    SocketExpected(sockets[2], false, 1.0, expected);
    CHECK(RowNear(scene.Run(names::GetSocketTransform, {I(7)}), 0, 0, expected, 13));
    // 걸러진 0번은 소켓 1, 나머지 1번은 소켓 2다.
    SocketExpected(sockets[1], true, 1.0, expected);
    CHECK(RowNear(scene.Run(names::GetFilteredSocketTransformWS, {I(0)}), 0, 0, expected, 13));
    SocketExpected(sockets[2], true, 0.25, expected);
    CHECK(RowNear(scene.Run(names::GetUnfilteredSocketTransformWSInterpolated, {I(1), F(0.25f)}), 0,
                  0, expected, 13));

    // 필터가 없으면 걸러진 수 0, 나머지 = 모든 소켓이고 Unfiltered 함수가 소켓을 읽는다.
    Scene all;
    REQUIRE((all.mesh.ready && all.state.ready));
    CHECK(all.Run(names::GetFilteredSocketCount, {}).Int(0, 0) == 0);
    CHECK(all.Run(names::GetUnfilteredSocketCount, {}).Int(0, 0) == 3);
    CHECK(all.Run(names::GetUnfilteredSocket, {I(2)}).Int(0, 0) == 2);
    CHECK(all.Run(names::GetFilteredSocket, {I(0)}).Int(0, 0) == -1);
    SocketExpected(sockets[0], false, 1.0, expected);
    CHECK(RowNear(all.Run(names::GetUnfilteredSocketTransform, {I(0)}), 0, 0, expected, 13));
}

// 소켓 없는 메시: 수 0, 번호 −1, 변환은 변환(0)·지금 회전·크기 = scale·속도 0.
TEST(EnginePlumeStaticMeshFunctions_NoSockets) {
    StaticMeshScene mesh;
    REQUIRE(mesh.ready);
    mesh.mesh.sockets.Clear();
    StaticMeshSceneState state(mesh);
    REQUIRE(state.ready);
    state.SetTransforms(PreviousTransform(), CurrentTransform());
    const SceneVmResult count = RunSceneFunction(state, names::GetSocketCount, {});
    REQUIRE(count.ran);
    CHECK(count.Int(0, 0) == 0);
    const uint32 zero[] = {I(0)};
    CHECK(RunSceneFunction(state, names::GetFilteredSocket, Span<const uint32>(zero)).Int(0, 0) ==
          -1);
    CHECK(RunSceneFunction(state, names::GetUnfilteredSocket, Span<const uint32>(zero)).Int(0, 0) ==
          -1);
    const Transform current = CurrentTransform();
    const double expected[] = {current.translation.x,
                               current.translation.y,
                               current.translation.z,
                               current.rotation.x,
                               current.rotation.y,
                               current.rotation.z,
                               current.rotation.w,
                               current.scale.x,
                               current.scale.y,
                               current.scale.z,
                               0.0,
                               0.0,
                               0.0};
    CHECK(RowNear(RunSceneFunction(state, names::GetSocketTransformWS, Span<const uint32>(zero)), 0,
                  0, expected, 13));
}

// 섹션: 유효·삼각형 수·At(삼각형 0 섹션은 0 — UE first − 1과 다름)·걸러진·나머지 At·수 셋, 빈
// 필터는 모두 걸러진 쪽(삼각형 0 섹션 빠짐).
TEST(EnginePlumeStaticMeshFunctions_Sections) {
    Scene scene{Span<const int32>(FilterSlot0)};
    REQUIRE((scene.mesh.ready && scene.state.ready));
    CHECK(scene.Run(names::GetSectionCount, {}).Int(0, 0) == 5);
    CHECK(scene.Run(names::GetFilteredSectionCount, {}).Int(0, 0) == 2);
    CHECK(scene.Run(names::GetUnfilteredSectionCount, {}).Int(0, 0) == 2);
    const uint32 validInputs[] = {I(-1), I(0), I(4), I(5)};
    const SceneVmResult valid =
        scene.RunRows(names::IsValidSection, Span<const uint32>(validInputs), 4);
    REQUIRE(valid.ran);
    CHECK((valid.Int(0, 0) == 0 && valid.Int(1, 0) == -1 && valid.Int(2, 0) == -1 &&
           valid.Int(3, 0) == 0));
    const uint32 countInputs[] = {I(0), I(2), I(4), I(7)};
    const SceneVmResult counts =
        scene.RunRows(names::GetSectionTriangleCount, Span<const uint32>(countInputs), 4);
    REQUIRE(counts.ran);
    CHECK((counts.Int(0, 0) == 2 && counts.Int(1, 0) == 0 && counts.Int(2, 0) == 1 &&
           counts.Int(3, 0) == 0));

    const uint32 atInputs[] = {I(2), I(-1), I(2), I(0), I(2),  I(1), I(3),
                               I(1), I(3),  I(5), I(3), I(-2), I(9), I(0)};
    const SceneVmResult at =
        scene.RunRows(names::GetSectionTriangleAt, Span<const uint32>(atInputs), 7);
    REQUIRE(at.ran);
    const int32 atExpected[] = {0, 0, 0, 4, 4, 3, 0};
    for (int32 row = 0; row < 7; ++row) {
        CHECK(at.Int(row, 0) == atExpected[row]);
    }

    const uint32 listInputs[] = {I(0), I(1), I(5), I(-1)};
    const SceneVmResult filtered =
        scene.RunRows(names::GetFilteredSectionAt, Span<const uint32>(listInputs), 4);
    const SceneVmResult unfiltered =
        scene.RunRows(names::GetUnfilteredSectionAt, Span<const uint32>(listInputs), 4);
    REQUIRE((filtered.ran && unfiltered.ran));
    const int32 filteredExpected[] = {0, 4, 4, 0};
    const int32 unfilteredExpected[] = {1, 3, 3, 1};
    for (int32 row = 0; row < 4; ++row) {
        CHECK(filtered.Int(row, 0) == filteredExpected[row]);
        CHECK(unfiltered.Int(row, 0) == unfilteredExpected[row]);
    }

    Scene all;
    REQUIRE((all.mesh.ready && all.state.ready));
    CHECK(all.Run(names::GetFilteredSectionCount, {}).Int(0, 0) == 4);
    CHECK(all.Run(names::GetUnfilteredSectionCount, {}).Int(0, 0) == 0);
    CHECK(all.Run(names::GetUnfilteredSectionAt, {I(0)}).Int(0, 0) == 0);
    CHECK(all.Run(names::GetFilteredSectionAt, {I(2)}).Int(0, 0) == 3);
}

// bounds 다섯 값(C, C − H, C + H, 2H, H)이다.
void BoundsValues(const Vec3d& center, const Vec3d& half, double* out) noexcept {
    const Vec3d values[] = {center, Vec3d(center.x - half.x, center.y - half.y, center.z - half.z),
                            Vec3d(center.x + half.x, center.y + half.y, center.z + half.z),
                            Vec3d(half.x * 2.0, half.y * 2.0, half.z * 2.0), half};
    for (uint32 index = 0; index < 5; ++index) {
        out[index * 3] = values[index].x;
        out[index * 3 + 1] = values[index].y;
        out[index * 3 + 2] = values[index].z;
    }
}

// 기타: 유효, bounds(확장 bounds)·로컬·WS(성분 절댓값 합 — 8점 AABB와 다름), 행렬 둘(M·Bᵀ = I,
// 법선 예 — UE FTransform::Inverse 식과 다름, scale 0 성분), 물리 속도.
TEST(EnginePlumeStaticMeshFunctions_Misc) {
    Scene scene;
    REQUIRE((scene.mesh.ready && scene.state.ready));
    const Transform current = CurrentTransform();
    CHECK(scene.Run(names::IsValid, {}).Int(0, 0) == -1);

    // box (−1, −2, −3)–(11, 12, 13), 확장 −(1, 0, 0)·+(0, 0, 2): C (4.5, 5, 6), H (6.5, 7, 9).
    const Vec3d center(4.5, 5.0, 6.0);
    const Vec3d half(6.5, 7.0, 9.0);
    double bounds[18] = {};
    BoundsValues(center, half, bounds);
    CHECK(RowNear(scene.Run(names::GetPreSkinnedLocalBounds, {}), 0, 0, bounds, 15));
    bounds[15] = current.translation.x;
    bounds[16] = current.translation.y;
    bounds[17] = current.translation.z;
    CHECK(RowNear(scene.Run(names::GetMeshBounds, {}), 0, 0, bounds, 18));

    // WS: 중심은 점 변환, 반 크기 e'ᵢ = Σⱼ |eⱼ·Mⱼᵢ|(행 j = sⱼ·R(축 j)).
    const Vec3d rows[] = {current.rotation.RotateVector(Vec3d(current.scale.x, 0.0, 0.0)),
                          current.rotation.RotateVector(Vec3d(0.0, current.scale.y, 0.0)),
                          current.rotation.RotateVector(Vec3d(0.0, 0.0, current.scale.z))};
    const double e[] = {half.x, half.y, half.z};
    Vec3d worldHalf;
    for (uint32 j = 0; j < 3; ++j) {
        worldHalf.x += math::Abs(e[j] * rows[j].x);
        worldHalf.y += math::Abs(e[j] * rows[j].y);
        worldHalf.z += math::Abs(e[j] * rows[j].z);
    }

    BoundsValues(RefPoint(current, center), worldHalf, bounds);
    CHECK(RowNear(scene.Run(names::GetMeshBoundsWS, {}), 0, 0, bounds, 18));

    // 행렬: M = S·R·T(행 벡터 — 행 j < 3은 sⱼ·R(축 j), 행 3은 이동).
    double matrix[16] = {};
    for (uint32 j = 0; j < 3; ++j) {
        matrix[j * 4] = rows[j].x;
        matrix[j * 4 + 1] = rows[j].y;
        matrix[j * 4 + 2] = rows[j].z;
    }

    matrix[12] = current.translation.x;
    matrix[13] = current.translation.y;
    matrix[14] = current.translation.z;
    matrix[15] = 1.0;
    CHECK(RowNear(scene.Run(names::GetLocalToWorld, {}), 0, 0, matrix, 16));

    // 역전치 B: M·Bᵀ = I(Σₖ M[r][k]·B[c][k] = δ).
    const auto inverseTransposedIdentity = [](const SceneVmResult& result, const double* m,
                                              const double* diagonal) noexcept {
        if (!result.ran) {
            return false;
        }

        for (uint32 r = 0; r < 4; ++r) {
            for (uint32 c = 0; c < 4; ++c) {
                double sum = 0.0;
                for (uint32 k = 0; k < 4; ++k) {
                    sum += m[r * 4 + k] * static_cast<double>(result.Float(0, c * 4 + k));
                }

                const double expected = r == c ? diagonal[r] : 0.0;
                if (!(math::Abs(sum - expected) <= 1e-5)) {
                    return false;
                }
            }
        }

        return true;
    };
    const double identity[] = {1.0, 1.0, 1.0, 1.0};
    const SceneVmResult inverse = scene.Run(names::GetLocalToWorldInverseTransposed, {});
    CHECK(inverseTransposedIdentity(inverse, matrix, identity));
    // 법선 (1, 1, 0)/√2 → (−0.894, 0.447, 0)(UE FTransform::Inverse 식은 (−0.447, 0.894, 0)).
    const double root = 1.0 / math::Sqrt(2.0);
    Vec3d normal;
    for (uint32 k = 0; k < 3; ++k) {
        const double component = k < 2 ? root : 0.0;
        normal.x += component * inverse.Float(0, k * 4);
        normal.y += component * inverse.Float(0, k * 4 + 1);
        normal.z += component * inverse.Float(0, k * 4 + 2);
    }

    const double length =
        math::Sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    const Vec3d unit(normal.x / length, normal.y / length, normal.z / length);
    CHECK(Distance(unit, Vec3d(-2.0 / math::Sqrt(5.0), 1.0 / math::Sqrt(5.0), 0.0)) <= 1e-5);
    CHECK(Distance(unit, Vec3d(-1.0 / math::Sqrt(5.0), 2.0 / math::Sqrt(5.0), 0.0)) > 1e-3);

    // scale 성분 0 → 그 역수 0: M·Bᵀ = diag(1, 0, 1, 1).
    Transform flat = current;
    flat.scale = Vec3d(2.0, 0.0, 1.0);
    scene.state.SetTransforms(PreviousTransform(), flat);
    double flatMatrix[16] = {};
    for (uint32 j = 0; j < 3; ++j) {
        const Vec3d axis(j == 0 ? flat.scale.x : 0.0, j == 1 ? flat.scale.y : 0.0,
                         j == 2 ? flat.scale.z : 0.0);
        const Vec3d row = flat.rotation.RotateVector(axis);
        flatMatrix[j * 4] = row.x;
        flatMatrix[j * 4 + 1] = row.y;
        flatMatrix[j * 4 + 2] = row.z;
    }

    flatMatrix[12] = flat.translation.x;
    flatMatrix[13] = flat.translation.y;
    flatMatrix[14] = flat.translation.z;
    flatMatrix[15] = 1.0;
    const double flatDiagonal[] = {1.0, 0.0, 1.0, 1.0};
    CHECK(inverseTransposedIdentity(scene.Run(names::GetLocalToWorldInverseTransposed, {}),
                                    flatMatrix, flatDiagonal));

    scene.state.state.physicsVelocity = Vec3(1.0f, -2.0f, 3.5f);
    const double velocity[] = {1.0, -2.0, 3.5};
    CHECK(RowNear(scene.Run(names::GetWorldVelocity, {}), 0, 0, velocity, 3));
    scene.state.state.meshValid = false;
    CHECK(scene.Run(names::IsValid, {}).Int(0, 0) == 0);
}

bool SameMatrix(const Mat4& actual, const Transform& expected) noexcept {
    const Mat4 value(expected.ToMatrix());
    for (uint32 index = 0; index < 16; ++index) {
        if (FloatBits(actual.m[index]) != FloatBits(value.m[index])) {
            return false;
        }
    }

    return true;
}

// SetInstanceIndex: 행 차례 비교([2, 5, 2] → 갱신·최종 2, [2, 2] → 갱신 없음), 같은 실행 뒤
// 함수가 새 변환을 읽음, ISM 아닌 컴포넌트·−1은 컴포넌트 변환(UE 시스템 변환과 다름).
TEST(EnginePlumeStaticMeshFunctions_SetInstanceIndex) {
    Scene scene;
    REQUIRE((scene.mesh.ready && scene.state.ready));
    StaticMeshPortInstanceData& state = scene.state.state;
    const Transform instances[] = {
        Transform(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)),
        Transform(Quatd::Identity(), Vec3d(0.0, 100.0, 0.0), Vec3d(1.0, 2.0, 1.0)),
        Transform(Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), HalfPi), Vec3d(0.0, 0.0, 100.0),
                  Vec3d(1.0, 1.0, 3.0))};
    for (const Transform& instance : instances) {
        REQUIRE(state.ismTransforms.TryPushBack(instance));
    }

    state.instanceIndex = 2;
    state.transform = Mat4::Identity();
    const uint32 changed[] = {I(2), I(5), I(2)};
    REQUIRE(scene.RunRows(names::SetInstanceIndex, Span<const uint32>(changed), 3).ran);
    CHECK(state.instanceIndex == 2);
    CHECK(SameMatrix(state.transform, instances[2]));
    // 그 뒤 함수(GetLocalToWorld)가 바뀐 변환을 읽는다.
    const SceneVmResult read = scene.Run(names::GetLocalToWorld, {});
    REQUIRE(read.ran);
    const Mat4 readExpected(instances[2].ToMatrix());
    bool readSame = true;
    for (uint32 index = 0; index < 16; ++index) {
        readSame = readSame && FloatBits(read.Float(0, index)) == FloatBits(readExpected.m[index]);
    }

    CHECK(readSame);

    state.transform = Mat4::Identity();
    const uint32 same[] = {I(2), I(2)};
    REQUIRE(scene.RunRows(names::SetInstanceIndex, Span<const uint32>(same), 2).ran);
    CHECK(state.instanceIndex == 2);
    CHECK(state.transform == Mat4::Identity());

    // 범위 밖 번호와 −1은 컴포넌트 변환이다.
    for (const int32 index : {5, -1}) {
        state.transform = Mat4::Identity();
        REQUIRE(scene.Run(names::SetInstanceIndex, {I(index)}).ran);
        CHECK(state.instanceIndex == index);
        CHECK(SameMatrix(state.transform, CurrentTransform()));
    }

    // ISM이 아닌 컴포넌트(인스턴스 변환 없음)에서 0은 컴포넌트 변환이다.
    state.ismTransforms.Clear();
    state.transform = Mat4::Identity();
    REQUIRE(scene.Run(names::SetInstanceIndex, {I(0)}).ran);
    CHECK(state.instanceIndex == 0);
    CHECK(SameMatrix(state.transform, CurrentTransform()));
}

bool SameFloats(const SceneVmResult& a, uint32 firstA, const SceneVmResult& b, uint32 firstB,
                uint32 count) noexcept {
    if (!a.ran || !b.ran) {
        return false;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (FloatBits(a.Float(0, firstA + index)) != FloatBits(b.Float(0, firstB + index))) {
            return false;
        }
    }

    return true;
}

// 옛 함수: 새 함수와 같은 값이다(bit 같음).
TEST(EnginePlumeStaticMeshFunctions_Deprecated) {
    Scene scene;
    REQUIRE((scene.mesh.ready && scene.state.ready));
    const uint32 bx = F(0.6f);
    const uint32 by = F(0.3f);
    const uint32 bz = F(0.1f);
    const uint32 triangle = I(3);
    for (const bool world : {false, true}) {
        const SceneVmResult vertex =
            scene.Run(world ? names::GetVertexWS : names::GetVertex, {I(7)});
        const SceneVmResult oldVertex = scene.Run(world ? names::DeprecatedGetVertexPositionWS
                                                        : names::DeprecatedGetVertexPosition,
                                                  {I(7)});
        CHECK(SameFloats(oldVertex, 0, vertex, 0, 3));

        const SceneVmResult surface =
            scene.Run(world ? names::GetTriangleWS : names::GetTriangle, {triangle, bx, by, bz});
        const SceneVmResult position =
            scene.Run(world ? names::DeprecatedGetTriPositionWS : names::DeprecatedGetTriPosition,
                      {bx, by, bz, triangle});
        CHECK(SameFloats(position, 0, surface, 0, 3));
        const SceneVmResult tangents =
            scene.Run(world ? names::DeprecatedGetTriTangentsWS : names::DeprecatedGetTriTangents,
                      {bx, by, bz, triangle});
        // 옛 출력 차례: Tangent(X)·Binormal(Y)·Normal(Z). 새 출력: Normal 6·Bitangent 9·Tangent 12.
        CHECK(SameFloats(tangents, 0, surface, 12, 3));
        CHECK(SameFloats(tangents, 3, surface, 9, 3));
        CHECK(SameFloats(tangents, 6, surface, 6, 3));
        const SceneVmResult normal =
            scene.Run(world ? names::DeprecatedGetTriNormalWS : names::DeprecatedGetTriNormal,
                      {bx, by, bz, triangle});
        CHECK(SameFloats(normal, 0, surface, 6, 3));
        if (world) {
            const SceneVmResult both =
                scene.Run(names::DeprecatedGetTriPositionAndVelocityWS, {bx, by, bz, triangle});
            CHECK(SameFloats(both, 0, surface, 0, 6));
        }
    }

    CHECK(SameFloats(scene.Run(names::DeprecatedGetTriColor, {bx, by, bz, triangle}), 0,
                     scene.Run(names::GetTriangleColor, {triangle, bx, by, bz}), 0, 4));
    CHECK(SameFloats(scene.Run(names::DeprecatedGetTriUV, {bx, by, bz, triangle, I(1)}), 0,
                     scene.Run(names::GetTriangleUV, {triangle, bx, by, bz, I(1)}), 0, 2));
}

} // namespace engine_plume_static_mesh_function_tests_file
