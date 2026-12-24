#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/Memory.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonGenerationInput.h>
#include <Plume/PlumeRibbonVertexData.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PlumeRibbonTestParticles.h"

// PU7b Ribbon CPU 정점 자료
// 시험이다(Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md
// 10.15.5·10.15.6·10.15.11절 — UE GenerateVertexBufferForRibbonPart·CalculateUVScaleAndOffsets를
// 손으로 푼 값): 접선·거리·구간·리본 정보와 끝 접선 반사, 가까운 점 규칙, 거짓·오류, 잇기 순서와
// 리본 번호 차례, half 열, 통계, 결정성과 재사용, U 분포·가장자리·덮어쓰기.
namespace plume_ribbon_vertex_data_tests_file {

using namespace rocks;
using namespace rocks::plume_ribbon_test;

namespace {

constexpr float Step = 10.0f;
// Line 장면이 행 번호 잇기 순서를 쓰는 최대 행 수다.
constexpr usize MaxLineRows = 8;
// 열이 더 많은 layout을 만드는 채움 변수다.
constexpr StringView PadName = "Particles.Pad";
constexpr float HalfTension = 0.5f;
// 1 / √2와 그 절반이다.
constexpr float InverseSqrt2 = 0.70710677f;
constexpr float HalfInverseSqrt2 = 0.35355338f;
// 최소 구간 길이(1) 안의 짧은 간격이다.
constexpr float Near1 = 0.5f;
constexpr float Near2 = 0.2f;
// U 시험: 거리 0·10·30·60, 나이 0.05·0.3·0.6·0.9 → 앞 비율 0.8·뒤 비율 2/3.
constexpr float UvTiling = 25.0f;
constexpr float UniformSmoothScale = 1.9565215f;
constexpr float UniformSmoothOffset = -0.5217391f;
constexpr float UniformDistribution = 1.0f / 3.0f;
constexpr float LengthSmoothScale = 1.875f;
constexpr float LengthSmoothOffset = -0.25f;
constexpr float LengthDistribution = 1.0f / 60.0f;
constexpr float TiledScale = 2.4f;
constexpr float TiledSmoothOffset = -0.32f;
// uv1 scale.x 2·offset.x 0.25를 선분 길이 분포 값에 건다.
constexpr double ChannelScale = 2.0;
constexpr double ChannelOffset = 0.25;
constexpr float AppliedScale = 3.75f;
constexpr float AppliedOffset = -0.25f;
// 점 둘·나이 0·0.95: 앞 비율 1·뒤 비율 0.947… → 균등 분모 음수(UE 값 그대로).
constexpr float NegativeScale = -1.0555556f;
constexpr float NegativeOffset = 1.0555556f;
constexpr float LateAge = 0.95f;
constexpr float MidAge = 0.5f;

using Points = std::initializer_list<Vec3>;
using Floats = std::initializer_list<float>;
using Ints = std::initializer_list<int32>;

Span<const Vec3> View(Points points) noexcept {
    return Span<const Vec3>(points.begin(), points.size());
}

Span<const float> View(Floats values) noexcept {
    return Span<const float>(values.begin(), values.size());
}

Span<const int32> View(Ints values) noexcept {
    return Span<const int32>(values.begin(), values.size());
}

Vec3 X(float x) noexcept {
    return Vec3(x, 0.0f, 0.0f);
}

// Position·RibbonLinkOrder(float) 장면이다. linkOrder가 비면 행 번호다.
void Line(RibbonParticles& scene, Points points, Floats linkOrder = {}) noexcept {
    scene.Add(PositionName, PlumeTypes::Position);
    scene.Add(LinkOrderName, PlumeTypes::Float);
    scene.Begin(static_cast<int32>(points.size()));
    scene.Positions(View(points));
    if (linkOrder.size() == 0) {
        if (points.size() > MaxLineRows) {
            scene.ready = false;
            return;
        }

        float rows[MaxLineRows] = {};
        for (usize row = 0; row < points.size(); ++row) {
            rows[row] = static_cast<float>(row);
        }

        scene.Floats(LinkOrderName, 0, Span<const float>(rows, points.size()));
    } else {
        scene.Floats(LinkOrderName, 0, View(linkOrder));
    }
}

bool Generate(const RibbonParticles& scene, PlumeRibbonVertexData& out,
              bool expected = true) noexcept {
    auto made = PlumeGenerateRibbonVertexData(scene.Input(), out);
    return made && made.Value() == expected;
}

bool TangentIs(const PlumeRibbonVertexData& data, usize index, const Vec3& tangent,
               float distance) noexcept {
    if (index >= data.tangentsAndDistances.Size()) {
        return false;
    }

    const Vec4& value = data.tangentsAndDistances[index];
    return NearVec(Vec3(value.x, value.y, value.z), tangent) && Near(value.w, distance);
}

bool IndicesAre(const Array<uint32>& actual, std::initializer_list<uint32> expected) noexcept {
    if (actual.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const uint32 value : expected) {
        if (actual[index++] != value) {
            return false;
        }
    }

    return true;
}

bool UvIs(const PlumeRibbonUvParams& uv, float scale, float offset, float distribution) noexcept {
    return Near(uv.scale, scale) && Near(uv.offset, offset) &&
           Near(uv.distributionScaler, distribution);
}

template <class T>
bool SameBytes(const Array<T>& a, const Array<T>& b) noexcept {
    return a.Size() == b.Size() &&
           (a.IsEmpty() ||
            platform::MemoryEquals(a.View().Data(), b.View().Data(), a.Size() * sizeof(T)));
}

} // namespace

// 직선 세 점: 첫 접선은 다음 점 방향, 가운데는 두 방향 합의 정규화, 끝은 마지막 방향이다. 구간이
// 둘이라 끝 접선을 반사한다(직선이라 그대로). 리본 번호가 없으면 ribbonIndices는 빈다.
TEST(Plume_RibbonVertexDataStraight) {
    RibbonParticles scene;
    Line(scene, {X(0.0f), X(Step), X(2.0f * Step)});
    scene.Finish();
    REQUIRE(scene.ready);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    CHECK(IndicesAre(data.sortedIndices, {0, 1, 2}));
    CHECK(TangentIs(data, 0, X(1.0f), 0.0f));
    CHECK(TangentIs(data, 1, X(1.0f), Step));
    CHECK(TangentIs(data, 2, X(1.0f), 2.0f * Step));
    CHECK(IndicesAre(data.segments, {0, 1}));
    CHECK(data.ribbonIndices.IsEmpty());
    REQUIRE(data.ribbons.Size() == 1);
    const PlumeRibbonInfo& info = data.ribbons[0];
    CHECK(info.startPosition == Vec3d(0.0, 0.0, 0.0));
    CHECK(info.endPosition == Vec3d(2.0 * Step, 0.0, 0.0));
    CHECK(info.firstSegment == 0 && info.segmentCount == 2);
    CHECK(info.firstSorted == 0 && info.lastSorted == 2);
    // 기본 UV는 선분 길이 분포·Locked라 scale 1·offset 0·1 / 길이다.
    CHECK(UvIs(info.uv0, 1.0f, 0.0f, 1.0f / (2.0f * Step)));
    CHECK(UvIs(info.uv1, 1.0f, 0.0f, 1.0f / (2.0f * Step)));
    // 길이 통계는 가운데 구간만 더한다(UE 그대로).
    CHECK(data.totalSegmentLength == Step);
    CHECK(data.averageSegmentLength == Step * Step);
    CHECK(data.averageSegmentAngle == 0.0f);
}

// 점 둘은 구간 하나라 반사하지 않는다.
TEST(Plume_RibbonVertexDataTwoPoints) {
    RibbonParticles scene;
    Line(scene, {X(0.0f), Vec3(0.0f, Step, 0.0f)});
    scene.Finish();
    REQUIRE(scene.ready);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    CHECK(TangentIs(data, 0, Vec3(0.0f, 1.0f, 0.0f), 0.0f));
    CHECK(TangentIs(data, 1, Vec3(0.0f, 1.0f, 0.0f), Step));
    CHECK(IndicesAre(data.segments, {0}));
    REQUIRE(data.ribbons.Size() == 1);
    CHECK(data.ribbons[0].segmentCount == 1);
    CHECK(data.totalSegmentLength == 0.0f);
}

// 직각 꺾임: 가운데 접선은 두 단위 벡터 합의 정규화 × (1 − tension), 끝 접선은 이웃 접선으로
// 반사한 값이다(2·dot(t, n)·t − n).
TEST(Plume_RibbonVertexDataCorner) {
    for (const float tension : {0.0f, HalfTension}) {
        RibbonParticles scene;
        scene.ribbon.curveTension = tension;
        Line(scene, {X(0.0f), X(Step), Vec3(Step, Step, 0.0f)});
        scene.Finish();
        REQUIRE(scene.ready);
        PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
        REQUIRE(Generate(scene, data));
        const float middle = tension == 0.0f ? InverseSqrt2 : HalfInverseSqrt2;
        CHECK(TangentIs(data, 1, Vec3(middle, middle, 0.0f), Step));
        // 첫 접선 (1, 0, 0)을 (m, m, 0)으로 반사: (2m − m, −m, 0).
        CHECK(TangentIs(data, 0, Vec3(middle, -middle, 0.0f), 0.0f));
        // 끝 접선 (0, 1, 0)을 반사: (−m, 2m − m, 0).
        CHECK(TangentIs(data, 2, Vec3(-middle, middle, 0.0f), 2.0f * Step));
        CHECK(Near(data.averageSegmentAngle, Step * math::HalfPi<float>));
    }
}

// 최소 길이 안의 점은 건너뛰고, 마지막 점은 가까워도 넣는다(나눔 분모 max(최소, 길이) — 끝
// 접선이 정규화되지 않는다). 마지막 점이 겹치면 빠진다. 모두 가까우면 참과 빈 배열이다.
TEST(Plume_RibbonVertexDataCloseSegments) {
    RibbonParticles scene;
    Line(scene, {X(0.0f), X(Near1), X(Step), X(Step + Near1)});
    scene.Finish();
    REQUIRE(scene.ready);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    CHECK(IndicesAre(data.sortedIndices, {0, 2, 3}));
    CHECK(TangentIs(data, 0, X(1.0f), 0.0f));
    CHECK(TangentIs(data, 1, X(1.0f), Step));
    // 끝 접선 (0.5, 0, 0)을 (1, 0, 0)으로 반사: 2·0.5·0.5 − 1 = −0.5.
    CHECK(TangentIs(data, 2, X(-Near1), Step + Near1));
    CHECK(data.totalSegmentLength == Near1);

    RibbonParticles overlap;
    Line(overlap, {X(0.0f), X(Step), X(Step)});
    overlap.Finish();
    REQUIRE(overlap.ready);
    REQUIRE(Generate(overlap, data));
    CHECK(IndicesAre(data.sortedIndices, {0, 1}));
    REQUIRE(data.ribbons.Size() == 1);
    CHECK(data.ribbons[0].segmentCount == 1);
    CHECK(data.ribbons[0].endPosition == Vec3d(Step, 0.0, 0.0));

    RibbonParticles close;
    Line(close, {X(0.0f), X(Near1), X(Near2)});
    close.Finish();
    REQUIRE(close.ready);
    REQUIRE(Generate(close, data));
    CHECK(data.sortedIndices.IsEmpty() && data.segments.IsEmpty());
    REQUIRE(data.ribbons.Size() == 1);
    CHECK(data.ribbons[0].segmentCount == 0);
}

// 입자 하나·Position 없음·잇기 순서 없음은 거짓, 최소 길이 0·음수·NaN과 다른 layout의 열 번호,
// InvalidArgument, 할당 실패는 OutOfMemory·빈 out이다. 다른 layout으로 만든 설정은 layout을 따른다.
TEST(Plume_RibbonVertexDataRejects) {
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    RibbonParticles one;
    Line(one, {X(0.0f)});
    one.Finish();
    REQUIRE(one.ready);
    CHECK(Generate(one, data, false));

    RibbonParticles noPosition;
    noPosition.Add(LinkOrderName, PlumeTypes::Float);
    noPosition.Begin(2);
    noPosition.Floats(LinkOrderName, 0, View({0.0f, 1.0f}));
    noPosition.Finish();
    REQUIRE(noPosition.ready);
    CHECK(Generate(noPosition, data, false));

    RibbonParticles noOrder;
    noOrder.ribbon.linkOrderUseUniqueId = false;
    noOrder.Add(PositionName, PlumeTypes::Position);
    noOrder.Begin(2);
    noOrder.Positions(View({X(0.0f), X(Step)}));
    noOrder.Finish();
    REQUIRE(noOrder.ready);
    CHECK(Generate(noOrder, data, false));

    RibbonParticles scene;
    Line(scene, {X(0.0f), X(Step)});
    scene.Finish();
    REQUIRE(scene.ready);
    const float nan = platform::BitCast<float>(plume_hand_test::QuietNaNBits);
    for (const float minimum : {0.0f, -1.0f, nan}) {
        PlumeRibbonGenerationInput input = scene.Input();
        input.minSegmentLength = minimum;
        auto made = PlumeGenerateRibbonVertexData(input, data);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
    }

    // 열이 더 많은 layout으로 푼 열 번호를 작은 버퍼에 쓰면 InvalidArgument다.
    RibbonParticles wide;
    wide.Add(PadName, PlumeTypes::Vec4);
    Line(wide, {X(0.0f), X(Step)});
    wide.Finish();
    REQUIRE(wide.ready);
    PlumeRibbonGenerationInput mismatched(scene.Buffer(), wide.layout, wide.config,
                                          wide.ribbon.uv0Settings, wide.ribbon.uv1Settings);
    auto made = PlumeGenerateRibbonVertexData(mismatched, data);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);

    // 다른 layout으로 만든 설정(비틀림·리본 번호 있음)이 와도 이 layout에 없는 열은 읽지 않는다.
    PlumeRibbonGenerationConfig foreign = scene.config;
    foreign.hasTwist = true;
    foreign.ribbonIdKind = PlumeRibbonIdKind::Int;
    PlumeRibbonGenerationInput foreignInput(scene.Buffer(), scene.layout, foreign,
                                            scene.ribbon.uv0Settings, scene.ribbon.uv1Settings);
    REQUIRE(Generate(scene, data));
    auto foreignMade = PlumeGenerateRibbonVertexData(foreignInput, data);
    REQUIRE(foreignMade && foreignMade.Value());
    CHECK(data.ribbonIndices.IsEmpty() && data.averageTwistAngle == 0.0f);

    test::NFailAllocator failing(plume_hand_test::TestAllocator());
    PlumeRibbonVertexData failingData(failing);
    failing.FailFromAttempt(1);
    made = PlumeGenerateRibbonVertexData(scene.Input(), failingData);
    failing.DisableFailure();
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::OutOfMemory);
    CHECK(failingData.sortedIndices.IsEmpty() && failingData.ribbons.IsEmpty());
}

// float 잇기 순서는 오름차순, 같은 값은 입자 번호 순, NaN은 맨 뒤다(PUD222). UniqueID(int)는
// 내림차순이다.
TEST(Plume_RibbonVertexDataLinkOrder) {
    const float nan = platform::BitCast<float>(plume_hand_test::QuietNaNBits);
    RibbonParticles scene;
    Line(scene, {X(0.0f), X(Step), X(2.0f * Step), X(3.0f * Step), X(4.0f * Step)},
         {3.0f, 1.0f, nan, 1.0f, 2.0f});
    scene.Finish();
    REQUIRE(scene.ready);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    CHECK(IndicesAre(data.sortedIndices, {1, 3, 4, 0, 2}));

    RibbonParticles unique;
    unique.Add(PositionName, PlumeTypes::Position);
    unique.Add(UniqueIdName, PlumeTypes::Int);
    unique.Begin(5);
    unique.Positions(View({X(0.0f), X(Step), X(2.0f * Step), X(3.0f * Step), X(4.0f * Step)}));
    unique.Ints(UniqueIdName, 0, View({5, 7, 7, -1, 2}));
    unique.Finish();
    REQUIRE(unique.ready);
    REQUIRE(unique.layout.LinkOrderKind() == PlumeRibbonLinkOrderKind::Int);
    REQUIRE(Generate(unique, data));
    CHECK(IndicesAre(data.sortedIndices, {1, 2, 0, 4, 3}));
}

// Int 리본 번호는 부호 없는 차례(음수가 뒤)로 리본을 나눈다. 리본 하나만 있어도 id 열이 있으면
// ribbonIndices를 채운다.
TEST(Plume_RibbonVertexDataIntRibbons) {
    RibbonParticles scene;
    scene.Add(RibbonIdName, PlumeTypes::Int);
    Line(scene, {X(0.0f), X(Step), X(2.0f * Step), X(3.0f * Step), X(4.0f * Step), X(5.0f * Step)});
    scene.Ints(RibbonIdName, 0, View({3, -1, 3, 0, -1, 0}));
    scene.Finish();
    REQUIRE(scene.ready);
    REQUIRE(scene.config.ribbonIdKind == PlumeRibbonIdKind::Int);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    CHECK(IndicesAre(data.sortedIndices, {3, 5, 0, 2, 1, 4}));
    CHECK(IndicesAre(data.ribbonIndices, {0, 0, 1, 1, 2, 2}));
    CHECK(IndicesAre(data.segments, {0, 2, 4}));
    REQUIRE(data.ribbons.Size() == 3);
    CHECK(data.ribbons[1].firstSegment == 1 && data.ribbons[1].firstSorted == 2);
    CHECK(data.ribbons[1].startPosition == Vec3d(0.0, 0.0, 0.0));
    CHECK(TangentIs(data, 1, X(1.0f), 2.0f * Step));

    RibbonParticles single;
    single.Add(RibbonIdName, PlumeTypes::Int);
    Line(single, {X(0.0f), X(Step)});
    single.Ints(RibbonIdName, 0, View({4, 4}));
    single.Finish();
    REQUIRE(single.ready);
    REQUIRE(Generate(single, data));
    CHECK(IndicesAre(data.ribbonIndices, {0, 0}));
}

// FullId 리본 번호는 index 다음 tag의 부호 있는 차례다. 입자 하나인 리본은 0 정보이고 다음 리본의
// firstSegment·순 번호가 이어진다.
TEST(Plume_RibbonVertexDataFullIdRibbons) {
    RibbonParticles scene;
    scene.Add(RibbonIdName, PlumeTypes::Id);
    Line(scene, {X(0.0f), X(Step), X(2.0f * Step), X(3.0f * Step), X(4.0f * Step), X(5.0f * Step),
                 X(6.0f * Step)});
    scene.Ints(RibbonIdName, 0, View({1, -1, 1, 0, 1, -1, 1}));
    scene.Ints(RibbonIdName, 1, View({0, 5, 2, 0, 0, 5, 2}));
    scene.Finish();
    REQUIRE(scene.ready);
    REQUIRE(scene.config.ribbonIdKind == PlumeRibbonIdKind::FullId);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    CHECK(IndicesAre(data.sortedIndices, {1, 5, 0, 4, 2, 6}));
    CHECK(IndicesAre(data.ribbonIndices, {0, 0, 2, 2, 3, 3}));
    CHECK(IndicesAre(data.segments, {0, 2, 4}));
    REQUIRE(data.ribbons.Size() == 4);
    const PlumeRibbonInfo& lonely = data.ribbons[1];
    CHECK(lonely.segmentCount == 0 && lonely.firstSegment == 0 && lonely.firstSorted == 0);
    CHECK(data.ribbons[2].firstSegment == 1 && data.ribbons[2].firstSorted == 2);
    CHECK(data.ribbons[3].firstSegment == 2 && data.ribbons[3].firstSorted == 4);
    CHECK(data.ribbons[3].lastSorted == 5);
    CHECK(TangentIs(data, 5, X(1.0f), 4.0f * Step));
}

// half 잇기 순서·폭·나이 열을 읽는다(나이는 SmoothTransition U, 폭은 비틀림 통계).
TEST(Plume_RibbonVertexDataHalfColumns) {
    RibbonParticles scene;
    scene.Add(PositionName, PlumeTypes::Position);
    scene.Add(LinkOrderName, PlumeTypes::Half);
    scene.Add(AgeName, PlumeTypes::Half);
    scene.Add(WidthName, PlumeTypes::Half);
    scene.Add(TwistName, PlumeTypes::Half);
    scene.Begin(3);
    scene.Positions(View({X(2.0f * Step), X(0.0f), X(Step)}));
    scene.Halves(LinkOrderName, View({2.0f, 0.0f, 1.0f}));
    scene.Halves(AgeName, View({1.0f, 0.0f, MidAge}));
    scene.Halves(WidthName, View({1.0f, 2.0f, 4.0f}));
    scene.Halves(TwistName, View({2.0f, 0.0f, 0.5f}));
    scene.ribbon.uv0Settings.leadingEdgeMode = PlumeRibbonUvEdgeMode::SmoothTransition;
    scene.ribbon.uv0Settings.distributionMode = PlumeRibbonUvDistributionMode::ScaledUniformly;
    scene.Finish();
    REQUIRE(scene.ready);
    REQUIRE(scene.config.hasTwist);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    CHECK(IndicesAre(data.sortedIndices, {1, 2, 0}));
    // 첫 나이 0·둘째 0.5: 앞 비율 1, 구간 2 → scale 2 / 1, offset −(1 / 2)·2.
    REQUIRE(data.ribbons.Size() == 1);
    CHECK(UvIs(data.ribbons[0].uv0, 2.0f, -1.0f, 0.5f));
    // 가운데 구간 하나: 비틀림 |twist(행 0) − twist(행 2)| = |2 − 0.5| × 10(한 칸 밀리면 |0.5 −
    // 0|), 폭은 앞 점(행 2) 4 × 10.
    CHECK(Near(data.averageTwistAngle, Step * 1.5f));
    CHECK(Near(data.averageWidth, Step * 4.0f));
}

// 통계는 자동 tessellation일 때만, 비틀림 통계는 비틀림도 있을 때만 쌓는다. 비틀림 첫 값은 첫
// 구간을 찾은 점의 값이다(건너뛴 점 값이 아니다).
TEST(Plume_RibbonVertexDataStatistics) {
    const auto make = [](RibbonParticles& scene, bool width) noexcept {
        scene.Add(PositionName, PlumeTypes::Position);
        scene.Add(LinkOrderName, PlumeTypes::Float);
        scene.Add(TwistName, PlumeTypes::Float);
        if (width) {
            scene.Add(WidthName, PlumeTypes::Float);
        }

        scene.Begin(4);
        scene.Positions(View({X(0.0f), X(Near1), X(Step), X(2.0f * Step)}));
        scene.Floats(LinkOrderName, 0, View({0.0f, 1.0f, 2.0f, 3.0f}));
        scene.Floats(TwistName, 0, View({100.0f, 200.0f, 1.0f, 4.0f}));
        if (width) {
            scene.Floats(WidthName, 0, View({50.0f, 60.0f, 2.0f, 3.0f}));
        }
    };

    RibbonParticles scene;
    make(scene, true);
    scene.Finish();
    REQUIRE(scene.ready);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    CHECK(data.totalSegmentLength == Step);
    CHECK(data.averageSegmentLength == Step * Step);
    // 10 × |4 − 1|, 10 × 2(행 2 폭).
    CHECK(data.averageTwistAngle == Step * 3.0f);
    CHECK(data.averageWidth == Step * 2.0f);

    scene.ribbon.tessellationMode = PlumeRibbonTessellationMode::Disabled;
    scene.Finish();
    REQUIRE(Generate(scene, data));
    CHECK(data.totalSegmentLength == Step);
    CHECK(data.averageSegmentLength == 0.0f && data.averageTwistAngle == 0.0f);
    CHECK(data.averageWidth == 0.0f);

    RibbonParticles noWidth;
    make(noWidth, false);
    noWidth.Finish();
    REQUIRE(noWidth.ready);
    REQUIRE(Generate(noWidth, data));
    CHECK(data.averageSegmentLength == Step * Step);
    CHECK(data.averageTwistAngle == 0.0f && data.averageWidth == 0.0f);
}

// 같은 입력 두 번은 bit 단위로 같고, 같은 out을 다시 쓰면 앞 프레임 값이 남지 않는다.
TEST(Plume_RibbonVertexDataDeterministic) {
    RibbonParticles scene;
    scene.Add(RibbonIdName, PlumeTypes::Int);
    Line(scene, {X(0.0f), Vec3(Step, Step, 0.0f), X(2.0f * Step), X(3.0f * Step),
                 Vec3(4.0f * Step, -Step, 0.0f)});
    scene.Ints(RibbonIdName, 0, View({0, 1, 0, 1, 0}));
    scene.Finish();
    REQUIRE(scene.ready);
    PlumeRibbonVertexData first(plume_hand_test::TestAllocator());
    PlumeRibbonVertexData second(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, first));
    REQUIRE(Generate(scene, second));
    CHECK(SameBytes(first.sortedIndices, second.sortedIndices));
    CHECK(SameBytes(first.segments, second.segments));
    CHECK(SameBytes(first.ribbonIndices, second.ribbonIndices));
    CHECK(SameBytes(first.tangentsAndDistances, second.tangentsAndDistances));
    CHECK(SameBytes(first.ribbons, second.ribbons));
    CHECK(first.averageSegmentAngle == second.averageSegmentAngle);

    RibbonParticles small;
    Line(small, {X(0.0f), X(Step)});
    small.Finish();
    REQUIRE(small.ready);
    REQUIRE(Generate(small, first));
    CHECK(IndicesAre(first.sortedIndices, {0, 1}));
    CHECK(first.ribbonIndices.IsEmpty());
    CHECK(first.ribbons.Size() == 1 && first.segments.Size() == 1);
    CHECK(first.totalSegmentLength == 0.0f && first.averageSegmentAngle == 0.0f);
}

// U 분포 넷 × 가장자리 Locked·SmoothTransition, scale·offset 적용(10.15.6절).
TEST(Plume_RibbonVertexDataUvModes) {
    struct Case {
        PlumeRibbonUvDistributionMode mode;
        bool smooth;
        float scale;
        float offset;
        float distribution;
    };

    const Case cases[] = {
        {PlumeRibbonUvDistributionMode::ScaledUniformly, false, 1.0f, 0.0f, UniformDistribution},
        {PlumeRibbonUvDistributionMode::ScaledUniformly, true, UniformSmoothScale,
         UniformSmoothOffset, UniformDistribution},
        {PlumeRibbonUvDistributionMode::ScaledUsingRibbonSegmentLength, false, 1.0f, 0.0f,
         LengthDistribution},
        {PlumeRibbonUvDistributionMode::ScaledUsingRibbonSegmentLength, true, LengthSmoothScale,
         LengthSmoothOffset, LengthDistribution},
        {PlumeRibbonUvDistributionMode::TiledOverRibbonLength, false, TiledScale, 0.0f,
         LengthDistribution},
        {PlumeRibbonUvDistributionMode::TiledOverRibbonLength, true, TiledScale, TiledSmoothOffset,
         LengthDistribution},
        {PlumeRibbonUvDistributionMode::TiledFromStartOverRibbonLength, false, TiledScale, 0.0f,
         LengthDistribution},
        {PlumeRibbonUvDistributionMode::TiledFromStartOverRibbonLength, true, TiledScale, 0.0f,
         LengthDistribution},
    };

    RibbonParticles scene;
    scene.Add(PositionName, PlumeTypes::Position);
    scene.Add(LinkOrderName, PlumeTypes::Float);
    scene.Add(AgeName, PlumeTypes::Float);
    scene.Begin(4);
    scene.Positions(View({X(0.0f), X(Step), X(3.0f * Step), X(6.0f * Step)}));
    scene.Floats(LinkOrderName, 0, View({0.0f, 1.0f, 2.0f, 3.0f}));
    scene.Floats(AgeName, 0, View({0.05f, 0.3f, 0.6f, 0.9f}));
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    for (const Case& item : cases) {
        PlumeRibbonUvSettings& uv = scene.ribbon.uv0Settings;
        uv.distributionMode = item.mode;
        uv.tilingLength = UvTiling;
        const PlumeRibbonUvEdgeMode edge =
            item.smooth ? PlumeRibbonUvEdgeMode::SmoothTransition : PlumeRibbonUvEdgeMode::Locked;
        uv.leadingEdgeMode = edge;
        uv.trailingEdgeMode = edge;
        scene.Finish();
        REQUIRE(scene.ready);
        REQUIRE(Generate(scene, data));
        REQUIRE(data.ribbons.Size() == 1);
        CHECK(UvIs(data.ribbons[0].uv0, item.scale, item.offset, item.distribution));
    }

    // uv1에 scale.x 2·offset.x 0.25를 걸면 선분 길이 분포 값이 바뀐다(uv0과 따로).
    PlumeRibbonUvSettings& uv1 = scene.ribbon.uv1Settings;
    uv1.leadingEdgeMode = PlumeRibbonUvEdgeMode::SmoothTransition;
    uv1.trailingEdgeMode = PlumeRibbonUvEdgeMode::SmoothTransition;
    uv1.scale = Vec2d(ChannelScale, 1.0);
    uv1.offset = Vec2d(ChannelOffset, 0.0);
    scene.Finish();
    REQUIRE(Generate(scene, data));
    REQUIRE(data.ribbons.Size() == 1);
    CHECK(UvIs(data.ribbons[0].uv1, AppliedScale, AppliedOffset, LengthDistribution));
}

// 분모 0은 앞 비율 0으로 다시 계산하고(머리 나이 0 — PUD227), 음수 분모는 UE 값 그대로다.
// tiling 길이 0은 scale 1·offset 0이다.
TEST(Plume_RibbonVertexDataUvEdgeCases) {
    const auto make = [](RibbonParticles& scene, float lastAge) noexcept {
        scene.Add(PositionName, PlumeTypes::Position);
        scene.Add(LinkOrderName, PlumeTypes::Float);
        scene.Add(AgeName, PlumeTypes::Float);
        scene.Begin(2);
        scene.Positions(View({X(0.0f), X(Step)}));
        scene.Floats(LinkOrderName, 0, View({0.0f, 1.0f}));
        scene.Floats(AgeName, 0, View({0.0f, lastAge}));
    };

    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    RibbonParticles zero;
    make(zero, MidAge);
    zero.ribbon.uv0Settings.leadingEdgeMode = PlumeRibbonUvEdgeMode::SmoothTransition;
    zero.ribbon.uv0Settings.distributionMode = PlumeRibbonUvDistributionMode::ScaledUniformly;
    zero.ribbon.uv1Settings.leadingEdgeMode = PlumeRibbonUvEdgeMode::SmoothTransition;
    zero.Finish();
    REQUIRE(zero.ready);
    REQUIRE(Generate(zero, data));
    REQUIRE(data.ribbons.Size() == 1);
    CHECK(UvIs(data.ribbons[0].uv0, 1.0f, 0.0f, 1.0f));
    CHECK(UvIs(data.ribbons[0].uv1, 1.0f, 0.0f, 1.0f / Step));

    RibbonParticles negative;
    make(negative, LateAge);
    negative.ribbon.uv0Settings.leadingEdgeMode = PlumeRibbonUvEdgeMode::SmoothTransition;
    negative.ribbon.uv0Settings.trailingEdgeMode = PlumeRibbonUvEdgeMode::SmoothTransition;
    negative.ribbon.uv0Settings.distributionMode = PlumeRibbonUvDistributionMode::ScaledUniformly;
    negative.ribbon.uv1Settings.distributionMode =
        PlumeRibbonUvDistributionMode::TiledOverRibbonLength;
    negative.ribbon.uv1Settings.tilingLength = 0.0f;
    negative.Finish();
    REQUIRE(negative.ready);
    REQUIRE(Generate(negative, data));
    REQUIRE(data.ribbons.Size() == 1);
    CHECK(UvIs(data.ribbons[0].uv0, NegativeScale, NegativeOffset, 1.0f));
    CHECK(UvIs(data.ribbons[0].uv1, 1.0f, 0.0f, 1.0f / Step));
}

// U 덮어쓰기 열이 있는 채널은 1·0·1, 켰지만 열이 없는 채널은 계산한다.
TEST(Plume_RibbonVertexDataUvOverride) {
    RibbonParticles scene;
    scene.Add(U0OverrideName, PlumeTypes::Float);
    Line(scene, {X(0.0f), X(Step), X(3.0f * Step)});
    scene.ribbon.uv0Settings.enablePerParticleUOverride = true;
    scene.ribbon.uv0Settings.distributionMode =
        PlumeRibbonUvDistributionMode::TiledOverRibbonLength;
    scene.ribbon.uv1Settings.enablePerParticleUOverride = true;
    scene.ribbon.uv1Settings.distributionMode =
        PlumeRibbonUvDistributionMode::TiledOverRibbonLength;
    scene.Finish();
    REQUIRE(scene.ready);
    REQUIRE(scene.config.hasCustomU0 && !scene.config.hasCustomU1);
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    REQUIRE(Generate(scene, data));
    REQUIRE(data.ribbons.Size() == 1);
    CHECK(UvIs(data.ribbons[0].uv0, 1.0f, 0.0f, 1.0f));
    // 기본 tiling 100: 길이 30 / 100.
    const float tiling = scene.ribbon.uv1Settings.tilingLength;
    CHECK(UvIs(data.ribbons[0].uv1, 3.0f * Step / tiling, 0.0f, 1.0f / (3.0f * Step)));
}

} // namespace plume_ribbon_vertex_data_tests_file
