#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <Cloth/ClothRenderDeform.h>

// 천 결과를 렌더 정점에 얹는 CPU 참조 시험이다(Docs/Design/ClothSimulation 14.2절 CX8a). 손 계산
// golden: 영향 하나(무게중심·법선 방향 거리·천 공간 → 컴포넌트·섞기·정적 비율·weight 무시), skin만
// 정점, 영향 다섯(가중 평균·W로 나눔·비율 합·고정 영향도 분모·가중치 합 하한), 저장된 셋째
// 무게중심(법선·tangent만)·꼭짓점별 법선·scale, 기저(끝점 → 정규화 → TransformVector·부호·섞기),
// 길이 0 기저, mirrored scale, 제자리, 오류.
using namespace rocks;

namespace cloth_render_deform_tests_file {

namespace {

constexpr double DeformTolerance = 1.0e-9;
// 시험 천 삼각형(꼭짓점 0–2, 법선 +z)과 범위 밖 번호다.
constexpr uint16 DeformOutOfRange = 3;
// 정적 비율 칸 가운데 값이다(simul = 1 − 32768/65535).
constexpr uint16 DeformHalfRatio = 0x8000;

bool DeformNear(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) <= DeformTolerance && math::Abs(a.y - b.y) <= DeformTolerance &&
           math::Abs(a.z - b.z) <= DeformTolerance;
}

bool DeformSame(const ClothRenderVertex& a, const ClothRenderVertex& b) noexcept {
    return DeformNear(a.position, b.position) && DeformNear(a.tangentX, b.tangentX) &&
           DeformNear(a.tangentY, b.tangentY) && DeformNear(a.tangentZ, b.tangentZ) &&
           a.basisSign == b.basisSign;
}

// 천 결과: A(0, 0, 0)·B(10, 0, 0)·C(0, 10, 0), 법선 모두 +z다.
struct DeformCloth {
    Vec3 positions[3] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f)};
    Vec3 normals[3] = {Vec3(0.0f, 0.0f, 1.0f), Vec3(0.0f, 0.0f, 1.0f), Vec3(0.0f, 0.0f, 1.0f)};
};

ClothRenderMapping DeformMapping(const Vec4& position, const Vec4& normal, const Vec4& tangent,
                                 uint16 ratio = 0, float weight = 1.0f) noexcept {
    ClothRenderMapping mapping;
    mapping.positionBaryCoordsAndDist = position;
    mapping.normalBaryCoordsAndDist = normal;
    mapping.tangentBaryCoordsAndDist = tangent;
    mapping.sourceIndices[0] = 0;
    mapping.sourceIndices[1] = 1;
    mapping.sourceIndices[2] = 2;
    mapping.sourceIndices[3] = ratio;
    mapping.weight = weight;
    return mapping;
}

// 고정(skin만) 영향이다. 앞 세 번호는 범위 밖이어도 보지 않는다.
ClothRenderMapping DeformSkinOnly(float weight = 0.0f) noexcept {
    ClothRenderMapping mapping;
    mapping.sourceIndices[0] = DeformOutOfRange;
    mapping.sourceIndices[1] = DeformOutOfRange;
    mapping.sourceIndices[2] = DeformOutOfRange;
    mapping.sourceIndices[3] = ClothRenderMappingSkinOnly;
    mapping.weight = weight;
    return mapping;
}

ClothRenderVertex DeformSkinned() noexcept {
    ClothRenderVertex vertex;
    vertex.position = Vec3d(1.0, 2.0, 3.0);
    vertex.tangentX = Vec3d(1.0, 0.0, 0.0);
    vertex.tangentY = Vec3d(0.0, 1.0, 0.0);
    vertex.tangentZ = Vec3d(0.0, 0.0, 1.0);
    return vertex;
}

ClothRenderDeformInput DeformInput(const DeformCloth& cloth,
                                   Span<const ClothRenderMapping> mappings,
                                   Span<const ClothRenderVertex> skinned) noexcept {
    ClothRenderDeformInput input;
    input.mappings = mappings;
    input.simPositions = Span<const Vec3>(cloth.positions, 3);
    input.simNormals = Span<const Vec3>(cloth.normals, 3);
    input.skinned = skinned;
    return input;
}

// 회전(z축 90°)·이동·scale 2인 천 공간 → 컴포넌트다.
Transform DeformClothToLocal() noexcept {
    return Transform(Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>),
                     Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0));
}

} // namespace

// 영향 하나(무게중심은 2진 소수라 계산이 정확하다): 위치 (0.25, 0.25, ·, 2) → P = (2.5, 5, 2), 법선
// 끝점 (0.25, 0.25, 0.5, 3) → (2.5, 5, 3), tangent 끝점 (0.5, 0.25, 0.25, 2) → (2.5, 2.5, 2). 천
// 기저 X = T((0, −1, 0)), Z = T((0, 0, 1)), Y = Z × X × 부호. 섞기 1이면 천 값, 0.25면 선형 섞기,
// 정적 비율 0x8000이면 무게가 1 − 32768/65535 배다.
TEST(ClothRenderDeform_SingleInfluence) {
    const DeformCloth cloth;
    const ClothRenderMapping mappings[] = {DeformMapping(Vec4(0.25f, 0.25f, 0.5f, 2.0f),
                                                         Vec4(0.25f, 0.25f, 0.5f, 3.0f),
                                                         Vec4(0.5f, 0.25f, 0.25f, 2.0f))};
    ClothRenderVertex skinned[] = {DeformSkinned()};
    skinned[0].basisSign = -1.0f;
    ClothRenderDeformInput input = DeformInput(cloth, mappings, skinned);
    input.clothToLocal = DeformClothToLocal();
    ClothRenderVertex out[1];
    REQUIRE(ApplyClothToRenderVertices(input, out));
    const Vec3d clothX = input.clothToLocal.TransformVector(Vec3d(0.0, -1.0, 0.0));
    const Vec3d clothZ = input.clothToLocal.TransformVector(Vec3d(0.0, 0.0, 1.0));
    ClothRenderVertex expected;
    expected.position = input.clothToLocal.TransformPoint(Vec3d(2.5, 5.0, 2.0));
    expected.tangentX = clothX;
    expected.tangentZ = clothZ;
    expected.tangentY = Cross(clothZ, clothX) * -1.0;
    expected.basisSign = -1.0f;
    CHECK(DeformSame(out[0], expected));
    // 다시 정규화하지 않는다: scale 2가 길이에 남는다.
    CHECK(math::Abs(Dot(out[0].tangentZ, out[0].tangentZ) - 4.0) <= DeformTolerance);
    // 영향 하나면 weight는 보지 않는다(W = 1).
    ClothRenderMapping weightless[] = {mappings[0]};
    weightless[0].weight = 0.0f;
    input.mappings = weightless;
    REQUIRE(ApplyClothToRenderVertices(input, out));
    CHECK(DeformSame(out[0], expected));
    input.mappings = mappings;

    input.blendWeight = 0.25f;
    REQUIRE(ApplyClothToRenderVertices(input, out));
    const ClothRenderVertex& skin = skinned[0];
    CHECK(DeformNear(out[0].position, skin.position + (expected.position - skin.position) * 0.25));
    CHECK(DeformNear(out[0].tangentX, expected.tangentX * 0.25 + skin.tangentX * 0.75));
    CHECK(DeformNear(out[0].tangentY, expected.tangentY * 0.25 + skin.tangentY * 0.75));

    ClothRenderMapping half[] = {mappings[0]};
    half[0].sourceIndices[3] = DeformHalfRatio;
    input.mappings = half;
    input.blendWeight = 1.0f;
    REQUIRE(ApplyClothToRenderVertices(input, out));
    const double simul = 1.0 - 32768.0 / 65535.0;
    CHECK(DeformNear(out[0].position, skin.position + (expected.position - skin.position) * simul));
    CHECK(DeformNear(out[0].tangentZ, expected.tangentZ * simul + skin.tangentZ * (1.0 - simul)));
}

// 영향 0이 skin만이면 위치·기저·부호가 skin 그대로다(다른 번호는 범위 밖이어도 보지 않는다).
TEST(ClothRenderDeform_SkinOnlyVertex) {
    const DeformCloth cloth;
    const ClothRenderMapping mappings[] = {DeformSkinOnly()};
    ClothRenderVertex skinned[] = {DeformSkinned()};
    skinned[0].basisSign = -1.0f;
    const ClothRenderDeformInput input = DeformInput(cloth, mappings, skinned);
    ClothRenderVertex out[1];
    REQUIRE(ApplyClothToRenderVertices(input, out));
    CHECK(DeformSame(out[0], skinned[0]));
}

// 영향 다섯: 천 영향 둘(가중 0.25·0.75 — P0 = (2.5, 5, 0)·P1 = (5, 0, 0)), 고정 셋. P = (4.375,
// 1.25, 0), simul = 2 / 5(고정 영향도 분모). 법선 끝점 = P + (0, 0, 1), tangent 끝점 = 0.25 × (2.5,
// 2.5, 0) + 0.75 × (2.5, 0, 0) = (2.5, 0.625, 0). 가중치 합이 1e-4 이하면 skin 그대로다.
TEST(ClothRenderDeform_MultipleInfluences) {
    const DeformCloth cloth;
    const ClothRenderMapping mappings[] = {
        DeformMapping(Vec4(0.25f, 0.25f, 0.5f, 0.0f), Vec4(0.25f, 0.25f, 0.5f, 1.0f),
                      Vec4(0.5f, 0.25f, 0.25f, 0.0f), 0, 0.25f),
        DeformMapping(Vec4(0.5f, 0.5f, 0.0f, 0.0f), Vec4(0.5f, 0.5f, 0.0f, 1.0f),
                      Vec4(0.75f, 0.25f, 0.0f, 0.0f), 0, 0.75f),
        DeformSkinOnly(0.5f), DeformSkinOnly(0.5f), DeformSkinOnly(0.5f)};
    const ClothRenderVertex skinned[] = {DeformSkinned()};
    ClothRenderDeformInput input = DeformInput(cloth, mappings, skinned);
    input.influenceCount = ClothRenderInfluencesMultiple;
    ClothRenderVertex out[1];
    REQUIRE(ApplyClothToRenderVertices(input, out));
    const Vec3d point(4.375, 1.25, 0.0);
    const Vec3d x = Vec3d(2.5, 0.625, 0.0) - point;
    const Vec3d clothX = x / math::Sqrt(Dot(x, x));
    const Vec3d clothZ(0.0, 0.0, 1.0);
    const double simul = 2.0 / 5.0;
    const ClothRenderVertex& skin = skinned[0];
    CHECK(DeformNear(out[0].position, skin.position + (point - skin.position) * simul));
    CHECK(DeformNear(out[0].tangentX, clothX * simul + skin.tangentX * (1.0 - simul)));
    CHECK(DeformNear(out[0].tangentZ, clothZ * simul + skin.tangentZ * (1.0 - simul)));
    CHECK(
        DeformNear(out[0].tangentY, Cross(clothZ, clothX) * simul + skin.tangentY * (1.0 - simul)));

    // 가중치를 두 배로(0.5·1.5 — 합 2) 해도 W로 나누므로 같다.
    ClothRenderMapping doubled[] = {mappings[0], mappings[1], mappings[2], mappings[3],
                                    mappings[4]};
    doubled[0].weight = 0.5f;
    doubled[1].weight = 1.5f;
    input.mappings = doubled;
    ClothRenderVertex doubledOut[1];
    REQUIRE(ApplyClothToRenderVertices(input, doubledOut));
    CHECK(DeformSame(doubledOut[0], out[0]));

    // 영향마다 정적 비율이 다르면 simul = (1 + (1 − 32768/65535)) / 5다.
    ClothRenderMapping mixed[] = {mappings[0], mappings[1], mappings[2], mappings[3], mappings[4]};
    mixed[1].sourceIndices[3] = DeformHalfRatio;
    input.mappings = mixed;
    REQUIRE(ApplyClothToRenderVertices(input, out));
    const double mixedSimul = (1.0 + (1.0 - 32768.0 / 65535.0)) / 5.0;
    CHECK(DeformNear(out[0].position, skin.position + (point - skin.position) * mixedSimul));

    ClothRenderMapping light[] = {mappings[0], mappings[1], mappings[2], mappings[3], mappings[4]};
    light[0].weight = 0.00004f;
    light[1].weight = 0.00004f;
    input.mappings = light;
    REQUIRE(ApplyClothToRenderVertices(input, out));
    CHECK(DeformSame(out[0], skin));
}

// 셋째 무게중심: 위치는 1 − x − y, 법선·tangent 끝점은 저장된 z다. 천 A(0, 0, 0)·B(8, 0, 0)·
// C(0, 8, 0), 법선은 꼭짓점마다 다르다(NA = +z, NB = +x, NC = +y), |s| = (1, 2, 4)는 꼭짓점마다
// 쓴다(A에 s.x, B에 s.y, C에 s.z).
// - 위치 (0.25, 0.5, z 0.875 — 쓰지 않음, d 2): A + 2·NA = (0, 0, 2), B + 4·NB = (12, 0, 0),
//   C + 8·NC = (0, 16, 0) → P = 0.25·(0, 0, 2) + 0.5·(12, 0, 0) + 0.25·(0, 16, 0) = (6, 4, 0.5).
// - 법선 (0.25, 0.5, z 0.5, d 1): (0, 0, 1)·(10, 0, 0)·(0, 12, 0) → N = (5, 6, 0.25).
// - tangent (0.5, 0.25, z 0.5, d 0): T = 0.25·(8, 0, 0) + 0.5·(0, 8, 0) = (2, 4, 0).
TEST(ClothRenderDeform_StoredThirdBarycentric) {
    DeformCloth cloth;
    cloth.positions[1] = Vec3(8.0f, 0.0f, 0.0f);
    cloth.positions[2] = Vec3(0.0f, 8.0f, 0.0f);
    cloth.normals[1] = Vec3(1.0f, 0.0f, 0.0f);
    cloth.normals[2] = Vec3(0.0f, 1.0f, 0.0f);
    const ClothRenderMapping mappings[] = {DeformMapping(Vec4(0.25f, 0.5f, 0.875f, 2.0f),
                                                         Vec4(0.25f, 0.5f, 0.5f, 1.0f),
                                                         Vec4(0.5f, 0.25f, 0.5f, 0.0f))};
    const ClothRenderVertex skinned[] = {DeformSkinned()};
    ClothRenderDeformInput input = DeformInput(cloth, mappings, skinned);
    input.worldScale = Vec3d(1.0, 2.0, 4.0);
    ClothRenderVertex out[1];
    REQUIRE(ApplyClothToRenderVertices(input, out));
    const Vec3d point(6.0, 4.0, 0.5);
    const Vec3d x = Vec3d(2.0, 4.0, 0.0) - point;
    const Vec3d z = Vec3d(5.0, 6.0, 0.25) - point;
    const Vec3d clothX = x / math::Sqrt(Dot(x, x));
    const Vec3d clothZ = z / math::Sqrt(Dot(z, z));
    CHECK(DeformNear(out[0].position, point));
    CHECK(DeformNear(out[0].tangentX, clothX));
    CHECK(DeformNear(out[0].tangentZ, clothZ));
    CHECK(DeformNear(out[0].tangentY, Cross(clothZ, clothX)));
}

// 끝점이 위치 점과 같으면(길이 0) 그 축은 0 벡터다: 섞기 1이면 0, 0.5면 skin 축의 절반이다.
TEST(ClothRenderDeform_ZeroLengthBasis) {
    const DeformCloth cloth;
    const ClothRenderMapping mappings[] = {DeformMapping(Vec4(0.25f, 0.25f, 0.5f, 2.0f),
                                                         Vec4(0.25f, 0.25f, 0.5f, 3.0f),
                                                         Vec4(0.25f, 0.25f, 0.5f, 2.0f))};
    const ClothRenderVertex skinned[] = {DeformSkinned()};
    ClothRenderDeformInput input = DeformInput(cloth, mappings, skinned);
    ClothRenderVertex out[1];
    REQUIRE(ApplyClothToRenderVertices(input, out));
    CHECK(DeformNear(out[0].tangentX, Vec3d::Zero()));
    CHECK(DeformNear(out[0].tangentY, Vec3d::Zero()));
    CHECK(DeformNear(out[0].tangentZ, Vec3d(0.0, 0.0, 1.0)));
    input.blendWeight = 0.5f;
    REQUIRE(ApplyClothToRenderVertices(input, out));
    CHECK(DeformNear(out[0].tangentX, skinned[0].tangentX * 0.5));
}

// mirrored(음수 scale 성분)도 법선 방향 거리에 절댓값을 쓴다: 거리 2, |s| = (1, 2, 3)이면
// P = (2.5, 5, 2 × (0.25·1 + 0.25·2 + 0.5·3)) = (2.5, 5, 4.5).
TEST(ClothRenderDeform_MirroredWorldScale) {
    const DeformCloth cloth;
    const ClothRenderMapping mappings[] = {DeformMapping(Vec4(0.25f, 0.25f, 0.5f, 2.0f),
                                                         Vec4(0.25f, 0.25f, 0.5f, 3.0f),
                                                         Vec4(0.5f, 0.25f, 0.25f, 2.0f))};
    const ClothRenderVertex skinned[] = {DeformSkinned()};
    ClothRenderDeformInput input = DeformInput(cloth, mappings, skinned);
    input.worldScale = Vec3d(-1.0, -2.0, 3.0);
    ClothRenderVertex out[1];
    REQUIRE(ApplyClothToRenderVertices(input, out));
    CHECK(DeformNear(out[0].position, Vec3d(2.5, 5.0, 4.5)));
}

// out이 skinned와 같은 배열이어도 결과가 같다.
TEST(ClothRenderDeform_InPlace) {
    const DeformCloth cloth;
    const ClothRenderMapping mappings[] = {DeformMapping(Vec4(0.25f, 0.25f, 0.5f, 2.0f),
                                                         Vec4(0.25f, 0.25f, 0.5f, 3.0f),
                                                         Vec4(0.5f, 0.25f, 0.25f, 2.0f)),
                                           DeformSkinOnly()};
    ClothRenderVertex vertices[] = {DeformSkinned(), DeformSkinned()};
    ClothRenderDeformInput input = DeformInput(cloth, mappings, vertices);
    input.clothToLocal = DeformClothToLocal();
    ClothRenderVertex separate[2];
    REQUIRE(ApplyClothToRenderVertices(input, separate));
    REQUIRE(ApplyClothToRenderVertices(input, vertices));
    CHECK(DeformSame(vertices[0], separate[0]) && DeformSame(vertices[1], separate[1]));
}

// 오류는 InvalidArgument이고 out을 건드리지 않는다: 영향 수 3, 매핑·out·법선 길이 불일치, 쓰는
// 영향의 범위 밖 번호(고정 영향과 영향 0이 고정인 정점의 번호는 보지 않는다).
TEST(ClothRenderDeform_Errors) {
    const DeformCloth cloth;
    const ClothRenderMapping single[] = {DeformMapping(
        Vec4(0.2f, 0.3f, 0.5f, 0.0f), Vec4(0.2f, 0.3f, 0.5f, 1.0f), Vec4(0.3f, 0.3f, 0.4f, 0.0f))};
    const ClothRenderVertex skinned[] = {DeformSkinned()};
    const ClothRenderVertex marker = DeformSkinned();
    ClothRenderVertex out[1];
    out[0].position = Vec3d(-7.0, -7.0, -7.0);
    const Vec3d untouched = out[0].position;
    const auto fails = [&](const ClothRenderDeformInput& input,
                           Span<ClothRenderVertex> target) noexcept {
        auto applied = ApplyClothToRenderVertices(input, target);
        return !applied && applied.Error() == ErrorCode::InvalidArgument;
    };

    ClothRenderDeformInput input = DeformInput(cloth, single, skinned);
    // 영향 수 3은 길이가 맞아도(정점 하나 × 3) 거른다.
    const ClothRenderMapping three[] = {single[0], single[0], single[0]};
    input.mappings = three;
    input.influenceCount = 3;
    CHECK(fails(input, out));
    input.mappings = single;
    input.influenceCount = ClothRenderInfluencesMultiple;
    CHECK(fails(input, out));
    input.influenceCount = ClothRenderInfluencesSingle;
    CHECK(fails(input, Span<ClothRenderVertex>()));
    input.simNormals = Span<const Vec3>(cloth.normals, 2);
    CHECK(fails(input, out));

    ClothRenderMapping outOfRange[] = {single[0]};
    outOfRange[0].sourceIndices[2] = DeformOutOfRange;
    input = DeformInput(cloth, outOfRange, skinned);
    CHECK(fails(input, out));
    CHECK(DeformNear(out[0].position, untouched));

    // 정점 0은 맞고 정점 1만 범위 밖이어도 아무것도 쓰지 않는다(계산 전에 모두 검사).
    const ClothRenderMapping firstGood[] = {single[0], outOfRange[0]};
    const ClothRenderVertex pair[] = {DeformSkinned(), DeformSkinned()};
    ClothRenderVertex pairOut[2];
    pairOut[0].position = untouched;
    pairOut[1].position = untouched;
    input = DeformInput(cloth, firstGood, pair);
    CHECK(fails(input, pairOut));
    CHECK(DeformNear(pairOut[0].position, untouched) && DeformNear(pairOut[1].position, untouched));

    // 영향 다섯에서 고정 영향의 범위 밖 번호, 영향 0이 고정인 정점의 천 영향 번호는 보지 않는다.
    const ClothRenderMapping five[] = {
        single[0],        DeformSkinOnly(), DeformSkinOnly(), DeformSkinOnly(), DeformSkinOnly(),
        DeformSkinOnly(), outOfRange[0],    outOfRange[0],    outOfRange[0],    outOfRange[0]};
    const ClothRenderVertex two[] = {DeformSkinned(), DeformSkinned()};
    ClothRenderVertex twoOut[2];
    input = DeformInput(cloth, five, two);
    input.influenceCount = ClothRenderInfluencesMultiple;
    CHECK(ApplyClothToRenderVertices(input, twoOut));
    CHECK(DeformSame(twoOut[1], marker));
}

} // namespace cloth_render_deform_tests_file
