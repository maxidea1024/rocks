#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Math/Vector2.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeRibbonShape.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PlumeRibbonTestParticles.h"

// PU7b Ribbon 단면 시험이다(Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md
// 10.15.3·10.15.11절 — UE InitializeShape를 손으로 푼 값): 네 모양의 정점·쌍·삼각형 수·두 플래그,
// 범위 밖이면 Plane, 너비 나눔 고르기, MultiPlane 앞뒤 면과 512 쌍, Custom 법선·V 규칙과 512개
// 상한, 할당 실패.
namespace plume_ribbon_shape_tests_file {

using namespace rocks;
using plume_ribbon_test::Near;

namespace {

constexpr int32 TubeSubdivisions = 4;
constexpr int32 MaxSegments = PlumeRibbonRendererProperties::MaxWidthSegmentationCount;
constexpr int32 PlaneWidth = 2;
constexpr uint32 MaxCustomVertices = PlumeRibbonMaxSlicePairs;
// 정점 하나에 쌍 원소 둘이다.
constexpr usize PairComponents = 2;

PlumeRibbonRendererProperties Ribbon() noexcept {
    return PlumeRibbonRendererProperties(plume_hand_test::TestAllocator());
}

bool VertexIs(const PlumeRibbonShape& shape, usize index, Vec2 position, Vec2 normal,
              float textureV) noexcept {
    if (index >= shape.sliceVertices.Size()) {
        return false;
    }

    const PlumeRibbonShapeVertex& vertex = shape.sliceVertices[index];
    return Near(vertex.position.x, position.x) && Near(vertex.position.y, position.y) &&
           Near(vertex.normal.x, normal.x) && Near(vertex.normal.y, normal.y) &&
           Near(vertex.textureV, textureV);
}

bool PairsAre(const PlumeRibbonShape& shape, std::initializer_list<uint32> expected) noexcept {
    if (shape.slicePairs.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const uint32 value : expected) {
        if (shape.slicePairs[index++] != value) {
            return false;
        }
    }

    return true;
}

bool Build(const PlumeRibbonRendererProperties& ribbon, PlumeRibbonShape& shape,
           bool expectedPlane = false) noexcept {
    auto built = PlumeBuildRibbonShape(ribbon, shape);
    return built && built.Value() == expectedPlane;
}

} // namespace

// Plane: 너비 나눔 수 + 1개 정점이 x −0.5…0.5, 법선 위, V 0…1이고 쌍이 이어진다. 재질 컬링을 쓰지
// 않으면 뒷면 컬링을 끈다.
TEST(Plume_RibbonShapePlane) {
    PlumeRibbonRendererProperties ribbon = Ribbon();
    PlumeRibbonShape shape(plume_hand_test::TestAllocator());
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.shape == PlumeRibbonShapeMode::Plane);
    REQUIRE(shape.sliceVertices.Size() == 2);
    CHECK(VertexIs(shape, 0, Vec2(-0.5f, 0.0f), Vec2(0.0f, 1.0f), 0.0f));
    CHECK(VertexIs(shape, 1, Vec2(0.5f, 0.0f), Vec2(0.0f, 1.0f), 1.0f));
    CHECK(PairsAre(shape, {0, 1}));
    CHECK(shape.trianglesPerSegment == 2);
    CHECK(shape.disableBackfaceCulling && !shape.flipNormalToView);

    ribbon.widthSegmentationCount = PlaneWidth;
    ribbon.useMaterialBackfaceCulling = true;
    REQUIRE(Build(ribbon, shape));
    REQUIRE(shape.sliceVertices.Size() == 3);
    CHECK(VertexIs(shape, 1, Vec2(0.0f, 0.0f), Vec2(0.0f, 1.0f), 0.5f));
    CHECK(PairsAre(shape, {0, 1, 1, 2}));
    CHECK(shape.trianglesPerSegment == 4);
    CHECK(!shape.disableBackfaceCulling);
}

// Tube: (−0.5, 0)을 V × −360도 돌린 고리이고 마지막 정점이 첫 정점과 겹친다.
TEST(Plume_RibbonShapeTube) {
    PlumeRibbonRendererProperties ribbon = Ribbon();
    ribbon.shape = PlumeRibbonShapeMode::Tube;
    ribbon.tubeSubdivisions = TubeSubdivisions;
    PlumeRibbonShape shape(plume_hand_test::TestAllocator());
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.shape == PlumeRibbonShapeMode::Tube);
    REQUIRE(shape.sliceVertices.Size() == 5);
    CHECK(VertexIs(shape, 0, Vec2(-0.5f, 0.0f), Vec2(-1.0f, 0.0f), 0.0f));
    CHECK(VertexIs(shape, 1, Vec2(0.0f, 0.5f), Vec2(0.0f, 1.0f), 0.25f));
    CHECK(VertexIs(shape, 2, Vec2(0.5f, 0.0f), Vec2(1.0f, 0.0f), 0.5f));
    CHECK(VertexIs(shape, 3, Vec2(0.0f, -0.5f), Vec2(0.0f, -1.0f), 0.75f));
    CHECK(VertexIs(shape, 4, Vec2(-0.5f, 0.0f), Vec2(-1.0f, 0.0f), 1.0f));
    CHECK(PairsAre(shape, {0, 1, 1, 2, 2, 3, 3, 4}));
    CHECK(shape.trianglesPerSegment == 8);
    CHECK(shape.disableBackfaceCulling && !shape.flipNormalToView);

    ribbon.useMaterialBackfaceCulling = true;
    REQUIRE(Build(ribbon, shape));
    CHECK(!shape.disableBackfaceCulling);
}

// MultiPlane: 판 i는 i / n × 180도 돌린 Plane이다. 정밀 기하가 아니면 앞면만 두고 법선을 시선으로
// 뒤집으며 컬링을 끈다. 정밀이면 아래 방향 법선의 뒷면 정점을 뒤에 두고 판마다 앞 쌍 다음 뒤집은
// 뒷면 쌍이 온다.
TEST(Plume_RibbonShapeMultiPlane) {
    PlumeRibbonRendererProperties ribbon = Ribbon();
    ribbon.shape = PlumeRibbonShapeMode::MultiPlane;
    PlumeRibbonShape shape(plume_hand_test::TestAllocator());
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.shape == PlumeRibbonShapeMode::MultiPlane);
    REQUIRE(shape.sliceVertices.Size() == 4);
    CHECK(VertexIs(shape, 0, Vec2(-0.5f, 0.0f), Vec2(0.0f, 1.0f), 0.0f));
    CHECK(VertexIs(shape, 1, Vec2(0.5f, 0.0f), Vec2(0.0f, 1.0f), 1.0f));
    CHECK(VertexIs(shape, 2, Vec2(0.0f, -0.5f), Vec2(-1.0f, 0.0f), 0.0f));
    CHECK(VertexIs(shape, 3, Vec2(0.0f, 0.5f), Vec2(-1.0f, 0.0f), 1.0f));
    CHECK(PairsAre(shape, {0, 1, 2, 3}));
    CHECK(shape.trianglesPerSegment == 4);
    CHECK(shape.disableBackfaceCulling && shape.flipNormalToView);
    // 정밀이 아니어도 재질 컬링을 쓰면 컬링을 끄지 않는다(법선 뒤집기는 그대로).
    ribbon.useMaterialBackfaceCulling = true;
    REQUIRE(Build(ribbon, shape));
    CHECK(!shape.disableBackfaceCulling && shape.flipNormalToView);
    ribbon.useMaterialBackfaceCulling = false;

    ribbon.enableAccurateGeometry = true;
    REQUIRE(Build(ribbon, shape));
    REQUIRE(shape.sliceVertices.Size() == 8);
    CHECK(VertexIs(shape, 4, Vec2(-0.5f, 0.0f), Vec2(0.0f, -1.0f), 0.0f));
    CHECK(VertexIs(shape, 7, Vec2(0.0f, 0.5f), Vec2(1.0f, 0.0f), 1.0f));
    CHECK(PairsAre(shape, {0, 1, 5, 4, 2, 3, 7, 6}));
    CHECK(shape.trianglesPerSegment == 8);
    CHECK(!shape.disableBackfaceCulling && !shape.flipNormalToView);

    // 판 16개 × 너비 16 × 양면이 FU13b 상한 512 쌍이다.
    ribbon.multiPlaneCount = MaxSegments;
    ribbon.widthSegmentationCount = MaxSegments;
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.slicePairs.Size() == MaxCustomVertices * PairComponents);
    CHECK(shape.trianglesPerSegment == 2 * MaxSegments * MaxSegments * 2);
}

// 범위 밖 Tube·MultiPlane·Custom은 Plane이다(Custom 정점 수 부족은 경고 대상이 아니다).
TEST(Plume_RibbonShapeOutOfRange) {
    PlumeRibbonShape shape(plume_hand_test::TestAllocator());
    for (const int32 subdivisions : {2, 17}) {
        PlumeRibbonRendererProperties ribbon = Ribbon();
        ribbon.shape = PlumeRibbonShapeMode::Tube;
        ribbon.tubeSubdivisions = subdivisions;
        REQUIRE(Build(ribbon, shape));
        CHECK(shape.shape == PlumeRibbonShapeMode::Plane);
    }

    for (const int32 subdivisions : {3, 16}) {
        PlumeRibbonRendererProperties ribbon = Ribbon();
        ribbon.shape = PlumeRibbonShapeMode::Tube;
        ribbon.tubeSubdivisions = subdivisions;
        REQUIRE(Build(ribbon, shape));
        CHECK(shape.shape == PlumeRibbonShapeMode::Tube);
        CHECK(shape.sliceVertices.Size() == static_cast<usize>(subdivisions) + 1);
    }

    for (const int32 planes : {1, 17}) {
        PlumeRibbonRendererProperties ribbon = Ribbon();
        ribbon.shape = PlumeRibbonShapeMode::MultiPlane;
        ribbon.multiPlaneCount = planes;
        REQUIRE(Build(ribbon, shape));
        CHECK(shape.shape == PlumeRibbonShapeMode::Plane);
    }

    PlumeRibbonRendererProperties custom = Ribbon();
    custom.shape = PlumeRibbonShapeMode::Custom;
    REQUIRE(custom.customVertices.TryResize(2));
    REQUIRE(Build(custom, shape));
    CHECK(shape.shape == PlumeRibbonShapeMode::Plane);
}

// 너비 나눔 0·17은 1·16이다(Plane·MultiPlane 둘 다 — WidthSegmentationCountClamped).
TEST(Plume_RibbonShapeWidthClamp) {
    PlumeRibbonShape shape(plume_hand_test::TestAllocator());
    PlumeRibbonRendererProperties ribbon = Ribbon();
    ribbon.widthSegmentationCount = 0;
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.sliceVertices.Size() == 2);
    ribbon.widthSegmentationCount = MaxSegments + 1;
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.sliceVertices.Size() == static_cast<usize>(MaxSegments) + 1);

    ribbon.shape = PlumeRibbonShapeMode::MultiPlane;
    ribbon.widthSegmentationCount = 0;
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.sliceVertices.Size() == 4);
    ribbon.widthSegmentationCount = MaxSegments + 1;
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.sliceVertices.Size() == 2 * (static_cast<usize>(MaxSegments) + 1));
}

// Custom: 정점 k개 + 첫 정점을 되풀이한 마지막 정점이다. 법선이 0이면 위치 방향(위치도 0이면 0),
// V가 모두 0이면 v / k, 하나라도 있으면 그 값이다.
TEST(Plume_RibbonShapeCustom) {
    PlumeRibbonRendererProperties ribbon = Ribbon();
    ribbon.shape = PlumeRibbonShapeMode::Custom;
    REQUIRE(ribbon.customVertices.TryResize(3));
    ribbon.customVertices[0].position = Vec2(3.0f, 4.0f);
    ribbon.customVertices[1].position = Vec2(0.0f, 0.0f);
    ribbon.customVertices[2].position = Vec2(-1.0f, 0.0f);
    ribbon.customVertices[2].normal = Vec2(0.0f, 2.0f);
    PlumeRibbonShape shape(plume_hand_test::TestAllocator());
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.shape == PlumeRibbonShapeMode::Custom);
    REQUIRE(shape.sliceVertices.Size() == 4);
    CHECK(VertexIs(shape, 0, Vec2(3.0f, 4.0f), Vec2(0.6f, 0.8f), 0.0f));
    CHECK(VertexIs(shape, 1, Vec2(0.0f, 0.0f), Vec2(0.0f, 0.0f), 1.0f / 3.0f));
    CHECK(VertexIs(shape, 2, Vec2(-1.0f, 0.0f), Vec2(0.0f, 2.0f), 2.0f / 3.0f));
    CHECK(VertexIs(shape, 3, Vec2(3.0f, 4.0f), Vec2(0.6f, 0.8f), 1.0f));
    CHECK(PairsAre(shape, {0, 1, 1, 2, 2, 3}));
    CHECK(shape.trianglesPerSegment == 6);
    CHECK(shape.disableBackfaceCulling && !shape.flipNormalToView);

    ribbon.customVertices[1].textureV = 0.5f;
    ribbon.customVertices[2].textureV = 0.25f;
    REQUIRE(Build(ribbon, shape));
    CHECK(Near(shape.sliceVertices[0].textureV, 0.0f));
    CHECK(Near(shape.sliceVertices[1].textureV, 0.5f));
    CHECK(Near(shape.sliceVertices[2].textureV, 0.25f));
    CHECK(Near(shape.sliceVertices[3].textureV, 0.0f));

    ribbon.useMaterialBackfaceCulling = true;
    REQUIRE(Build(ribbon, shape));
    CHECK(!shape.disableBackfaceCulling);
}

// Custom 512개는 그대로, 513개는 Plane과 참이다(PUD228 — 부르는 쪽이 경고).
TEST(Plume_RibbonShapeCustomLimit) {
    PlumeRibbonRendererProperties ribbon = Ribbon();
    ribbon.shape = PlumeRibbonShapeMode::Custom;
    REQUIRE(ribbon.customVertices.TryResize(MaxCustomVertices));
    PlumeRibbonShape shape(plume_hand_test::TestAllocator());
    REQUIRE(Build(ribbon, shape));
    CHECK(shape.shape == PlumeRibbonShapeMode::Custom);
    CHECK(shape.slicePairs.Size() == MaxCustomVertices * PairComponents);

    REQUIRE(ribbon.customVertices.TryResize(MaxCustomVertices + 1));
    REQUIRE(Build(ribbon, shape, true));
    CHECK(shape.shape == PlumeRibbonShapeMode::Plane);
    CHECK(shape.sliceVertices.Size() == 2);
}

// 할당 실패는 OutOfMemory이고 out은 빈 Plane이다.
TEST(Plume_RibbonShapeOutOfMemory) {
    PlumeRibbonRendererProperties ribbon = Ribbon();
    ribbon.shape = PlumeRibbonShapeMode::Tube;
    test::NFailAllocator failing(plume_hand_test::TestAllocator());
    PlumeRibbonShape shape(failing);
    failing.FailFromAttempt(1);
    auto built = PlumeBuildRibbonShape(ribbon, shape);
    failing.DisableFailure();
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::OutOfMemory);
    CHECK(shape.shape == PlumeRibbonShapeMode::Plane);
    CHECK(shape.sliceVertices.IsEmpty() && shape.slicePairs.IsEmpty());
    CHECK(shape.trianglesPerSegment == 0);
}

} // namespace plume_ribbon_shape_tests_file
