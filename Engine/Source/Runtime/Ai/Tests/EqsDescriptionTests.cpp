#include "EqsRecordTestSupport.h"

#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Ai/DataProviders/AiDataProviderRandom.generated.h>
#include <Ai/DataProviders/AiDataProviderRandom.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/EnvQueryDescribeContext.h>
#include <Ai/Eqs/EnvQueryTestDistance.generated.h>
#include <Ai/Eqs/EnvQueryTestDistance.h>
#include <Ai/Eqs/EnvQueryTestDot.generated.h>
#include <Ai/Eqs/EnvQueryTestDot.h>
#include <Ai/Eqs/EnvQueryTestOverlap.generated.h>
#include <Ai/Eqs/EnvQueryTestOverlap.h>
#include <Ai/Eqs/EnvQueryTestPathfinding.generated.h>
#include <Ai/Eqs/EnvQueryTestPathfinding.h>
#include <Ai/Eqs/EnvQueryTestPathfindingBatch.generated.h>
#include <Ai/Eqs/EnvQueryTestPathfindingBatch.h>
#include <Ai/Eqs/EnvQueryTestProject.generated.h>
#include <Ai/Eqs/EnvQueryTestProject.h>
#include <Ai/Eqs/EnvQueryTestTrace.generated.h>
#include <Ai/Eqs/EnvQueryTestTrace.h>
#include <Ai/Eqs/EnvQueryTestVolume.generated.h>
#include <Ai/Eqs/EnvQueryTestVolume.h>
#include <TestSupport/Test.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/Physics/PhysicsVolume.h>

#include <cstdio>

// 시험의 설명 글의 시험이다(Docs/Design/AiRuntime 15.7.2절).
namespace rocks::eqs_test::description_file {

namespace {

const Vec3d OnePoint[] = {Vec3d(100.0, 0.0, 0.0)};

// 시험을 더하고 그 설명을 읽는 질의다.
struct DescribedQuery {
    DescribedQuery() noexcept {
        query = s.Query(520, "Cover", Span<const Vec3d>(OnePoint));
    }

    template <class T>
    T* Add() noexcept {
        const ObjectHandle test = s.scene.Node<T>(query);
        const bool added = asset_test::WithBorrow<EnvQueryOption>(
            s.scene.registry, s.option, [&](EnvQueryOption& value) noexcept {
                return s.scene.registry.AddReference(s.scene.access, s.option, value.tests, test)
                    .IsOk();
            });
        return added ? s.scene.Get<T>(test) : nullptr;
    }

    // value를 이름 있는 매개변수에 묶는다.
    template <class Value>
    bool Bind(Value& value, StringView param) noexcept {
        if (!value.binding.template Emplace<AiDataProviderQueryParams>(s.scene.registry.Types(),
                                                                       s.scene.env.allocator)) {
            return false;
        }

        value.binding.template Get<AiDataProviderQueryParams>()->paramName = s.scene.N(param);
        return true;
    }

    bool Build() noexcept {
        built = s.Build(query);
        return static_cast<bool>(built);
    }

    // test번째(에셋의 차례) 시험의 제목에서 노드 이름 뒤가 title이고 세부가 details인지다.
    bool Says(usize test, StringView title, StringView details) noexcept {
        const EnvQueryRuntimeTest& runtime = *built->Options()[0].tests[test];
        const EnvQueryDescribeContext context{.world = s.world.Current(), .names = built->Names()};
        StringBuilder<> foundTitle(s.world.allocator);
        runtime.DescribeTo(context, foundTitle);
        StringBuilder<> foundDetails(s.world.allocator);
        runtime.DescribeDetailsTo(context, foundDetails);
        StringBuilder<> expected(s.world.allocator);
        expected.AppendFormat("{}{}", runtime.NodeName(), title);
        const bool same = foundTitle.View() == expected.View() && foundDetails.View() == details;
        if (!same) {
            printf("  test %u is\n%.*s\n%.*s\n", static_cast<unsigned>(test),
                   static_cast<int>(foundTitle.View().ByteCount()), foundTitle.View().Data(),
                   static_cast<int>(foundDetails.View().ByteCount()), foundDetails.View().Data());
        }

        return same;
    }

    RecordScene s;
    ObjectHandle query;
    SharedPtr<const EnvQueryTemplate> built;
};

} // namespace

// 거르기와 점수의 설정마다 다른 글이 나온다.
TEST(EqsDescription_FilterAndScoreRules) {
    DescribedQuery q;
    REQUIRE(q.s.ready);
    REQUIRE(q.Add<EnvQueryTestDistance>() != nullptr);

    auto* const minimum = q.Add<EnvQueryTestDistance>();
    REQUIRE(minimum != nullptr);
    minimum->testMode = EnvTestDistanceMode::Distance2D;
    minimum->filterType = EnvTestFilterType::Minimum;
    minimum->floatValueMin.defaultValue = 100.0f;
    minimum->scoringFactor.defaultValue = -2.0f;

    auto* const reference = q.Add<EnvQueryTestDistance>();
    REQUIRE(reference != nullptr);
    reference->testMode = EnvTestDistanceMode::DistanceZ;
    reference->testPurpose = EnvTestPurpose::Score;
    reference->defineReferenceValue = true;
    reference->referenceValue.defaultValue = 300.0f;

    auto* const far = q.Add<EnvQueryTestDistance>();
    REQUIRE(far != nullptr);
    far->testMode = EnvTestDistanceMode::DistanceAbsoluteZ;
    far->testPurpose = EnvTestPurpose::Score;
    far->scoringEquation = EnvTestScoreEquation::InverseLinear;
    far->defineReferenceValue = true;
    far->referenceValue.defaultValue = 300.0f;

    auto* const maximum = q.Add<EnvQueryTestDistance>();
    REQUIRE(maximum != nullptr);
    maximum->testPurpose = EnvTestPurpose::Filter;
    maximum->filterType = EnvTestFilterType::Maximum;
    REQUIRE(q.Bind(maximum->floatValueMax, "Limit"));

    auto* const constant = q.Add<EnvQueryTestDistance>();
    REQUIRE(constant != nullptr);
    constant->testPurpose = EnvTestPurpose::Score;
    constant->scoringEquation = EnvTestScoreEquation::Constant;
    constant->scoringFactor.defaultValue = 0.5f;

    auto* const factor = q.Add<EnvQueryTestDistance>();
    REQUIRE(factor != nullptr);
    factor->testPurpose = EnvTestPurpose::Score;
    REQUIRE(factor->scoringFactor.binding.Emplace<AiDataProviderRandom>(q.s.scene.registry.Types(),
                                                                        q.s.scene.env.allocator));

    REQUIRE(q.Build());
    CHECK(q.Says(0, ": to Querier", "between 0.00 and 0.00, prefer greater [x1.00]"));
    CHECK(q.Says(1, " 2D: to Querier", "at least 100.00, prefer lesser [x2.00]"));
    CHECK(q.Says(2, " Z: to Querier", "prefer near 300.00 [x1.00]"));
    CHECK(q.Says(3, " absolute Z: to Querier", "prefer far from 300.00 [x1.00]"));
    CHECK(q.Says(4, ": to Querier", "up to Limit, don't score"));
    CHECK(q.Says(5, ": to Querier", "constant score [x0.50]"));
    CHECK(q.Says(6, ": to Querier", "score factor: AiDataProviderRandom"));
}

// 참거짓 시험은 바라는 값과 점수의 방향이 글에 나온다.
TEST(EqsDescription_BooleanRules) {
    DescribedQuery q;
    REQUIRE(q.s.ready);
    const auto add = [&](EnvTestPurpose purpose, bool wanted, float factor) noexcept {
        auto* const test = q.Add<ai_fixture::TestEqsTest>();
        if (test != nullptr) {
            test->UseBoolValues();
            test->testPurpose = purpose;
            test->boolValue.defaultValue = wanted;
            test->scoringFactor.defaultValue = factor;
        }

        return test;
    };
    REQUIRE(add(EnvTestPurpose::FilterAndScore, false, 1.0f) != nullptr);
    auto* const dynamic = add(EnvTestPurpose::Filter, true, 1.0f);
    REQUIRE(dynamic != nullptr && q.Bind(dynamic->boolValue, "Wanted"));
    auto* const unwanted = add(EnvTestPurpose::Score, false, 1.0f);
    auto* const reversed = add(EnvTestPurpose::Score, false, -1.0f);
    auto* const chosen = add(EnvTestPurpose::Score, true, 1.0f);
    REQUIRE(unwanted != nullptr && reversed != nullptr && chosen != nullptr);
    unwanted->scoringEquation = EnvTestScoreEquation::Linear;
    reversed->scoringEquation = EnvTestScoreEquation::Linear;
    chosen->scoringEquation = EnvTestScoreEquation::Linear;
    REQUIRE(q.Bind(chosen->boolValue, "Wanted"));
    REQUIRE(q.Build());
    CHECK(q.Says(0, "", "require not true, constant score [x1.00]"));
    CHECK(q.Says(1, "", "require true: Wanted, don't score"));
    CHECK(q.Says(2, "", "prefer not true [x1.00]"));
    CHECK(q.Says(3, "", "prefer true [x1.00]"));
    CHECK(q.Says(4, "", "prefer true: Wanted [x1.00]"));
}

TEST(EqsDescription_Dot) {
    DescribedQuery q;
    REQUIRE(q.s.ready);
    REQUIRE(q.Add<EnvQueryTestDot>() != nullptr);
    auto* const flat = q.Add<EnvQueryTestDot>();
    REQUIRE(flat != nullptr);
    flat->testMode = EnvTestDotMode::Dot2D;
    flat->absoluteValue = true;
    flat->testPurpose = EnvTestPurpose::Score;
    flat->lineB.mode = EnvDirectionMode::Rotation;
    flat->lineB.rotation = GeneratedType<EnvQueryContextItem>::Id();
    REQUIRE(q.Build());
    CHECK(q.Says(0, ": [Querier rotation] and [Querier to Item]",
                 "between 0.00 and 0.00, prefer greater [x1.00]"));
    CHECK(q.Says(1, " 2D: [Querier rotation] and [Item rotation]",
                 "absolute, prefer greater [x1.00]"));
}

TEST(EqsDescription_Trace) {
    DescribedQuery q;
    REQUIRE(q.s.ready);
    auto* const line = q.Add<EnvQueryTestTrace>();
    REQUIRE(line != nullptr);
    line->traceFromContext.defaultValue = true;
    auto* const sphere = q.Add<EnvQueryTestTrace>();
    REQUIRE(sphere != nullptr);
    sphere->testPurpose = EnvTestPurpose::Filter;
    sphere->boolValue.defaultValue = false;
    sphere->traceData.traceShape = EnvTraceShape::Sphere;
    sphere->traceData.extentX = 20.0f;
    sphere->traceData.traceComplex = true;
    sphere->traceData.traceMode = EnvQueryTrace::GeometryByProfile;
    sphere->traceData.traceProfileName = q.s.scene.N("Pawn");
    REQUIRE(q.Bind(sphere->traceFromContext, "Side"));
    // 채널도 profile도 아닌 방식은 WorldStatic으로 돈다.
    auto* const box = q.Add<EnvQueryTestTrace>();
    REQUIRE(box != nullptr);
    box->testPurpose = EnvTestPurpose::Filter;
    box->traceFromContext.defaultValue = false;
    box->traceData.traceMode = EnvQueryTrace::Navigation;
    box->traceData.traceShape = EnvTraceShape::Box;
    REQUIRE(q.Build());
    CHECK(q.Says(0, ": from Querier on Visibility", "line, require hit, constant score [x1.00]"));
    CHECK(q.Says(1, ": from or to Querier (Side) on profile Pawn",
                 "sphere (radius 20.00), complex, require not hit, don't score"));
    CHECK(q.Says(2, ": to Querier on WorldStatic",
                 "box (half extent 10.00 10.00 10.00), require hit, don't score"));
}

TEST(EqsDescription_OverlapAndVolume) {
    DescribedQuery q;
    REQUIRE(q.s.ready);
    REQUIRE(q.Add<EnvQueryTestOverlap>() != nullptr);
    auto* const capsule = q.Add<EnvQueryTestOverlap>();
    REQUIRE(capsule != nullptr);
    capsule->testPurpose = EnvTestPurpose::Filter;
    capsule->boolValue.defaultValue = false;
    capsule->overlapData.overlapShape = EnvOverlapShape::Capsule;
    capsule->overlapData.extentX = 30.0f;
    capsule->overlapData.extentZ = 90.0f;
    capsule->overlapData.onlyBlockingHits = false;
    capsule->overlapData.overlapComplex = true;
    auto* const byClass = q.Add<EnvQueryTestVolume>();
    REQUIRE(byClass != nullptr);
    byClass->volumeClass = GeneratedType<PhysicsVolume>::Id();
    auto* const byContext = q.Add<EnvQueryTestVolume>();
    REQUIRE(byContext != nullptr);
    byContext->testPurpose = EnvTestPurpose::Filter;
    byContext->volumeContext = GeneratedType<EnvQueryContextQuerier>::Id();
    byContext->doComplexVolumeTest = true;
    REQUIRE(q.Add<EnvQueryTestVolume>() != nullptr);
    REQUIRE(q.Build());
    CHECK(q.Says(0, ": box (half extent 10.00 10.00 10.00) on WorldStatic",
                 "blocking only, require overlap, constant score [x1.00]"));
    CHECK(q.Says(1, ": capsule (radius 30.00, half height 90.00) on WorldStatic",
                 "complex, require not overlap, don't score"));
    CHECK(q.Says(2, ": PhysicsVolume", "bounds only, require inside, constant score [x1.00]"));
    CHECK(q.Says(3, ": Querier", "complex shape, require inside, don't score"));
    CHECK(q.Says(4, ": none", "bounds only, require inside, constant score [x1.00]"));
}

TEST(EqsDescription_Navigation) {
    DescribedQuery q;
    REQUIRE(q.s.ready);
    auto* const project = q.Add<EnvQueryTestProject>();
    REQUIRE(project != nullptr);
    project->projectionData.traceMode = EnvQueryTrace::Navigation;
    REQUIRE(q.Add<EnvQueryTestPathfinding>() != nullptr);
    auto* const length = q.Add<EnvQueryTestPathfinding>();
    REQUIRE(length != nullptr);
    length->testMode = EnvTestPathfinding::PathLength;
    length->testPurpose = EnvTestPurpose::Filter;
    length->filterType = EnvTestFilterType::Maximum;
    length->floatValueMax.defaultValue = 1500.0f;
    length->pathFromContext.defaultValue = false;
    auto* const cost = q.Add<EnvQueryTestPathfindingBatch>();
    REQUIRE(cost != nullptr);
    cost->testMode = EnvTestPathfinding::PathCost;
    cost->testPurpose = EnvTestPurpose::Score;
    cost->scoringEquation = EnvTestScoreEquation::Linear;
    cost->scoringFactor.defaultValue = -1.0f;
    auto* const optional = q.Add<EnvQueryTestPathfinding>();
    REQUIRE(optional != nullptr);
    optional->testMode = EnvTestPathfinding::PathLength;
    optional->testPurpose = EnvTestPurpose::Filter;
    optional->filterType = EnvTestFilterType::Minimum;
    REQUIRE(q.Bind(optional->skipUnreachable, "Strict"));
    REQUIRE(q.Build());
    CHECK(q.Says(0, "", "navmesh, require projected, constant score [x1.00]"));
    CHECK(q.Says(1, ": PathExist from Querier", "require existing path, constant score [x1.00]"));
    CHECK(q.Says(2, ": PathLength to Querier", "discard unreachable, up to 1500.00, don't score"));
    CHECK(q.Says(3, ": PathCost from Querier [batch]",
                 "score unreachable as 0, prefer lesser [x1.00]"));
    CHECK(q.Says(4, ": PathLength from Querier",
                 "discard unreachable: Strict, at least 1000.00, don't score"));
}

} // namespace rocks::eqs_test::description_file
