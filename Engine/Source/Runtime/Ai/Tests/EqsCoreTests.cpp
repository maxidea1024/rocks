#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/AiTypes.h>
#include <Ai/DataProviders/AiDataProvider.generated.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.generated.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderRandom.generated.h>
#include <Ai/DataProviders/AiDataProviderRandom.h>
#include <Ai/DataProviders/AiDataProviderRegistry.h>
#include <Ai/Eqs/Contexts/EnvQueryContext.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/EnvNamedValue.generated.h>
#include <Ai/Eqs/EnvNamedValue.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/EnvQueryParamValue.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeDirection.h>
#include <Ai/Eqs/Script/EnvQueryScriptContext.generated.h>
#include <Ai/Eqs/Script/EnvQueryScriptContext.h>
#include <AiTestFixtures/TestEqsContext.generated.h>
#include <AiTestFixtures/TestEqsContext.h>
#include <AiTestFixtures/TestEqsUnregisteredContext.generated.h>
#include <AiTestFixtures/TestEqsUnregisteredContext.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/Test.h>

// EQS 핵심 시험이다(Docs/Design/AiRuntime 11.17절, AI8a1): 매개변수 값, data provider·context 전역
// 표, item 형식, template 만들기.
namespace rocks::eqs_test::core_file {

namespace {

constexpr const char* NotSupportedTest =
    "Query [{Query}] can't use test [{Test}] in option {Option} [{OptionName}], removing it";
constexpr const char* MissingGenerator =
    "Trying to spawn a query with broken Template (generator:MISSING): {Query}, option {Option}";
constexpr const char* InvalidGenerator =
    "Trying to spawn a query with broken Template (generator:invalid itemType:{Item}): {Query}, "
    "option {Option}";
constexpr const char* NoValidOptions = "Query [{Query}] doesn't have any valid options!";
constexpr const char* InvalidNodeField =
    "Query [{Query}] node [{Node}] {Field} is invalid: {Reason}";
constexpr const char* NoWorldBinding = "Data provider {Provider} can't bind: no World";

const Vec3d PointsA[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(200.0, 0.0, 0.0)};
const float ValuesA[] = {1.0f, 2.0f};

Result<AiDataProviderValues> BindNothing(AiSystem&, const AiDataProviderBindContext&,
                                         const void*) noexcept {
    return Result<AiDataProviderValues>::Success(AiDataProviderValues{});
}

Result<UniquePtr<EnvQueryRuntimeContext>> MakeNoContext(Allocator&) noexcept {
    return Result<UniquePtr<EnvQueryRuntimeContext>>::Failure(ErrorCode::Unsupported);
}

} // namespace

TEST(Eqs_ParamValueConversions) {
    const EnvQueryParamValue real = EnvQueryParamValue::FromFloat(2.75f);
    CHECK(real.AsFloat() == 2.75f);
    CHECK(real.AsInt() == 2);
    CHECK(real.AsBool());
    CHECK(!EnvQueryParamValue::FromFloat(-0.5f).AsBool());
    CHECK(EnvQueryParamValue::FromFloat(-2.75f).AsInt() == -2);

    const EnvQueryParamValue whole = EnvQueryParamValue::FromInt(7);
    CHECK(whole.AsFloat() == 7.0f);
    CHECK(whole.AsInt() == 7);
    CHECK(whole.AsBool());
    CHECK(!EnvQueryParamValue::FromInt(0).AsBool());

    const EnvQueryParamValue yes = EnvQueryParamValue::FromBool(true);
    CHECK(yes.AsFloat() == 1.0f);
    CHECK(yes.AsInt() == 1);
    CHECK(yes.AsBool());
    const EnvQueryParamValue no = EnvQueryParamValue::FromBool(false);
    CHECK(no.AsFloat() == -1.0f);
    CHECK(no.AsInt() == 0);
    CHECK(!no.AsBool());
}

TEST(Eqs_DataProviderRegistry) {
    const TypeId custom = GeneratedType<EnvNamedValue>::Id();
    CHECK(RegisterAiDataProvider(TypeId{}, &BindNothing).Error() == ErrorCode::InvalidArgument);
    CHECK(RegisterAiDataProvider(custom, nullptr).Error() == ErrorCode::InvalidArgument);
    CHECK(RegisterAiDataProvider(GeneratedType<AiDataProviderRandom>::Id(), &BindNothing).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(FindAiDataProvider(GeneratedType<AiDataProviderQueryParams>::Id()) != nullptr);
    CHECK(FindAiDataProvider(GeneratedType<AiDataProviderRandom>::Id()) != nullptr);
    CHECK(FindAiDataProvider(custom) == nullptr);

    REQUIRE(RegisterAiDataProvider(custom, &BindNothing));
    CHECK(RegisterAiDataProvider(custom, &BindNothing).Error() == ErrorCode::AlreadyExists);
    CHECK(FindAiDataProvider(custom) == &BindNothing);
    REQUIRE(UnregisterAiDataProvider(custom));
    CHECK(UnregisterAiDataProvider(custom).Error() == ErrorCode::NotFound);
    CHECK(FindAiDataProvider(custom) == nullptr);
}

TEST(Eqs_ContextRegistry) {
    const TypeId custom = GeneratedType<ai_fixture::TestEqsUnregisteredContext>::Id();
    CHECK(RegisterEnvQueryContext(TypeId{}, &MakeNoContext).Error() == ErrorCode::InvalidArgument);
    CHECK(RegisterEnvQueryContext(custom, nullptr).Error() == ErrorCode::InvalidArgument);
    CHECK(RegisterEnvQueryContext(GeneratedType<EnvQueryContextQuerier>::Id(), &MakeNoContext)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(
        RegisterEnvQueryContext(GeneratedType<EnvQueryContextItem>::Id(), &MakeNoContext).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(FindEnvQueryContext(GeneratedType<EnvQueryContextQuerier>::Id()) != nullptr);
    CHECK(FindEnvQueryContext(GeneratedType<EnvQueryContextItem>::Id()) == nullptr);

    REQUIRE(RegisterEnvQueryContext(custom, &MakeNoContext));
    CHECK(RegisterEnvQueryContext(custom, &MakeNoContext).Error() == ErrorCode::AlreadyExists);
    CHECK(FindEnvQueryContext(custom) == &MakeNoContext);
    REQUIRE(UnregisterEnvQueryContext(custom));
    CHECK(UnregisterEnvQueryContext(custom).Error() == ErrorCode::NotFound);
}

TEST(Eqs_DataProviderValues) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    EqsScene scene;
    REQUIRE(scene.registered);
    EqsWorld world;
    REQUIRE(world.Start());

    AiDataProviderFloatValue value(4.5f);
    const AiDataProviderBindContext bind{&world.Current(), ObjectHandle(), EnvQueryInvalidId};
    CHECK(value.Value(bind) == 4.5f);
    CHECK(!value.IsDynamic());

    // Random: AiSystem 난수 stream 하나(seed 고정)를 쓴다.
    TypeRegistry& types = scene.registry.Types();
    REQUIRE(value.binding.Emplace<AiDataProviderRandom>(types, scene.env.allocator));
    auto* random = value.binding.Get<AiDataProviderRandom>();
    REQUIRE(random != nullptr);
    random->min = 10.0f;
    random->max = 20.0f;
    auto* system = world.Current().GetSubsystem<AiSystem>();
    REQUIRE(system != nullptr);
    system->SetRandomSeed(AiSystem::DefaultAiRandomSeed);
    RandomStream expected(AiSystem::DefaultAiRandomSeed);
    const float first = expected.NextFloat01() * 10.0f + 10.0f;
    CHECK(value.Value(bind) == first);
    random->integer = true;
    const float second =
        static_cast<float>(math::RoundToInt32(expected.NextFloat01() * 10.0f + 10.0f));
    CHECK(value.Value(bind) == second);

    // 묶지 못하면 원인 Error 뒤 기본값이다.
    const AiDataProviderBindContext noWorld{nullptr, ObjectHandle(), EnvQueryInvalidId};
    CHECK(value.Value(noWorld) == 4.5f);
    CHECK(logs.Count(LogLevel::Error, NoWorldBinding) == 1);

    // 복사는 binding까지 깊다.
    AiDataProviderFloatValue copy;
    REQUIRE(copy.TryCopyFrom(value, scene.env.allocator));
    CHECK(copy.defaultValue == 4.5f);
    REQUIRE(copy.binding.Get<AiDataProviderRandom>() != nullptr);
    CHECK(copy.binding.Get<AiDataProviderRandom>()->max == 20.0f);
}

TEST(Eqs_ItemTypes) {
    EqsWorld world;
    REQUIRE(world.Start());
    World& current = world.Current();

    CHECK(EnvQueryItemTypePoint::Get().IsChildOf(EnvQueryItemTypeVectorBase::Get()));
    CHECK(EnvQueryItemTypePoint::Get().IsChildOf(EnvQueryItemType::Get()));
    CHECK(!EnvQueryItemTypePoint::Get().IsChildOf(EnvQueryItemTypeActorBase::Get()));
    CHECK(EnvQueryItemTypeActor::Get().IsChildOf(EnvQueryItemTypeActorBase::Get()));
    CHECK(EnvQueryItemTypeActor::Get().IsChildOf(EnvQueryItemTypeVectorBase::Get()));
    CHECK(EnvQueryItemTypeDirection::Get().IsChildOf(EnvQueryItemTypeVectorBase::Get()));
    CHECK(!EnvQueryItemTypeVectorBase::Get().IsChildOf(EnvQueryItemTypePoint::Get()));
    CHECK(EnvQueryItemTypePoint::Get().ValueSize() == sizeof(NavLocation));
    CHECK(EnvQueryItemTypeActor::Get().ValueSize() == sizeof(ObjectHandle));
    CHECK(EnvQueryItemTypeVectorBase::Get().ValueSize() == 0);

    EnvQueryContextData data(world.allocator);
    const Vec3d points[] = {Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, 5.0, 6.0)};
    REQUIRE(EnvQueryItemTypePoint::SetContextHelper(data, Span<const Vec3d>(points, 2)));
    CHECK(data.valueType == &EnvQueryItemTypePoint::Get());
    CHECK(data.numValues == 2);
    const uint8* second = data.rawData.Data() + sizeof(NavLocation);
    CHECK(EnvQueryItemTypePoint::Get().ItemLocation(current, second) == points[1]);
    String text(world.allocator);
    REQUIRE(EnvQueryItemTypePoint::Get().AppendDescription(current, second, text));
    CHECK(text.View() == StringView("(X=4,Y=5,Z=6)"));

    REQUIRE(EnvQueryItemTypeDirection::SetContextHelper(data, Rotator<double>(0.0, 90.0, 0.0)));
    const Rotator<double> facing =
        EnvQueryItemTypeDirection::Get().ItemRotation(current, data.rawData.Data());
    CHECK(Near(facing.yaw, 90.0));
    CHECK(Near(facing.pitch, 0.0));

    const ObjectHandle actor = world.ActorAt(Vec3d(10.0, 20.0, 30.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(EnvQueryItemTypeActor::SetContextHelper(data, actor));
    CHECK(EnvQueryItemTypeActor::Get().ItemActor(data.rawData.Data()) == actor);
    CHECK(EnvQueryItemTypeActor::Get().ItemLocation(current, data.rawData.Data()) ==
          Vec3d(10.0, 20.0, 30.0));
    REQUIRE(EnvQueryItemTypeActor::SetContextHelper(data, ObjectHandle()));
    CHECK(EnvQueryItemTypeActor::Get().ItemLocation(current, data.rawData.Data()) ==
          AiInvalidLocation);
    CHECK(EnvQueryItemTypeActor::Get().ItemRotation(current, data.rawData.Data()) ==
          AiInvalidRotation);
    text.Clear();
    REQUIRE(EnvQueryItemTypeActor::Get().AppendDescription(current, data.rawData.Data(), text));
    CHECK(text.View() == StringView("None"));
}

TEST(Eqs_TemplateFiltersOptions) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    EqsScene scene;
    REQUIRE(scene.registered);

    // 생성기 없음·무효 생성기 option은 Error 뒤 빠지고, 받지 않는 item의 시험은 Warning 뒤 빠진다.
    const ObjectHandle query = scene.Query(1);
    REQUIRE(!scene.AddOption(query, ObjectHandle()).IsNull());
    const ObjectHandle invalid = scene.Points(query, Span<const Vec3d>(PointsA, 2));
    scene.Get<ai_fixture::TestEqsGenerator>(invalid)->invalid = true;
    REQUIRE(!scene.AddOption(query, invalid).IsNull());
    const ObjectHandle option =
        scene.AddOption(query, scene.Points(query, Span<const Vec3d>(PointsA, 2)));
    REQUIRE(!option.IsNull());
    const ObjectHandle actorsOnly =
        scene.AddTest(query, option, EnvTestPurpose::Score, Span<const float>(ValuesA, 2));
    scene.TestData(actorsOnly)->actorItemsOnly = true;
    REQUIRE(!scene.AddTest(query, option, EnvTestPurpose::Score, Span<const float>(ValuesA, 2))
                 .IsNull());

    auto built = scene.BuildQuery(query);
    REQUIRE(built);
    const EnvQueryTemplate& made = *built.Value();
    REQUIRE(made.Options().Size() == 1);
    CHECK(made.Options()[0].sourceOptionIndex == 2);
    CHECK(made.Options()[0].tests.Size() == 1);
    CHECK(logs.Count(LogLevel::Error, MissingGenerator) == 1);
    CHECK(logs.Count(LogLevel::Error, InvalidGenerator) == 1);
    CHECK(logs.Count(LogLevel::Warning, NotSupportedTest) == 1);

    // 남은 option이 없으면 InvalidArgument다.
    const ObjectHandle empty = scene.Query(2);
    auto none = scene.BuildQuery(empty);
    CHECK(none.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Warning, NoValidOptions) == 1);

    // 노드 만들기 실패는 만들기 전체 오류다.
    const ObjectHandle broken = scene.Query(3);
    const ObjectHandle failing = scene.Points(broken, Span<const Vec3d>(PointsA, 2));
    scene.Get<ai_fixture::TestEqsGenerator>(failing)->failCreate = true;
    REQUIRE(!scene.AddOption(broken, failing).IsNull());
    CHECK(scene.BuildQuery(broken).Error() == ErrorCode::InvalidArgument);
}

TEST(Eqs_TemplateChecksContextTypes) {
    ai_bt_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    EqsScene scene;
    REQUIRE(scene.registered);
    auto buildWith = [&](uint64 id, const Guid& context) noexcept {
        const ObjectHandle query = scene.Query(id);
        const ObjectHandle generator = scene.Points(query, Span<const Vec3d>(PointsA, 2));
        scene.Get<ai_fixture::TestEqsGenerator>(generator)->around = context;
        (void)scene.AddOption(query, generator);
        return scene.BuildQuery(query);
    };

    CHECK(buildWith(10, Guid{}));
    CHECK(buildWith(11, GeneratedType<EnvQueryContextQuerier>::Id()));
    CHECK(buildWith(12, GeneratedType<EnvQueryContextItem>::Id()));
    CHECK(logs.Count(LogLevel::Error, InvalidNodeField) == 0);
    // context가 아닌 struct·표에 없는 context struct·스크립트 기반 자신은 만들기 오류다.
    CHECK(buildWith(13, GeneratedType<EnvNamedValue>::Id()).Error() == ErrorCode::InvalidArgument);
    CHECK(buildWith(14, GeneratedType<ai_fixture::TestEqsUnregisteredContext>::Id()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(buildWith(15, GeneratedType<EnvQueryScriptContext>::Id()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, InvalidNodeField) == 3);
    // 모르는 id는 나중에 등록될 Sparks 클래스일 수 있다(AID114).
    CHECK(buildWith(16, Guid{0x1234, 0x5678}));
    CHECK(logs.Count(LogLevel::Error, InvalidNodeField) == 3);
}

TEST(Eqs_TemplateTestOrders) {
    EqsScene scene;
    REQUIRE(scene.registered);
    auto build = [&](uint64 id, bool autoSort) noexcept {
        const ObjectHandle query = scene.Query(id);
        const ObjectHandle generator = scene.Points(query, Span<const Vec3d>(PointsA, 2));
        scene.Get<ai_fixture::TestEqsGenerator>(generator)->autoSortTests = autoSort;
        const ObjectHandle option = scene.AddOption(query, generator);
        const Span<const float> values(ValuesA, 2);
        // A: Score Low, B: Filter High, C: FilterAndScore Medium, D: Filter High.
        scene.TestData(scene.AddTest(query, option, EnvTestPurpose::Score, values))->cost =
            EnvTestCost::Low;
        scene.TestData(scene.AddTest(query, option, EnvTestPurpose::Filter, values))->cost =
            EnvTestCost::High;
        scene.TestData(scene.AddTest(query, option, EnvTestPurpose::FilterAndScore, values))->cost =
            EnvTestCost::Medium;
        scene.TestData(scene.AddTest(query, option, EnvTestPurpose::Filter, values))->cost =
            EnvTestCost::High;
        return scene.BuildQuery(query);
    };

    auto sorted = build(20, true);
    REQUIRE(sorted);
    const EnvQueryTemplate::Option& option = sorted.Value()->Options()[0];
    // 거르는 시험 먼저·비용 순(안정): C B D A.
    const uint16 expectedDefault[] = {2, 1, 3, 0};
    // SingleResult: 같은 비용의 가장 비싼 Filter는 뒤의 D, 나머지 정렬 뒤 D를 붙인다.
    const uint16 expectedSingle[] = {2, 1, 0, 3};
    REQUIRE(option.Order(EnvQueryRunMode::AllMatching).Size() == 4);
    REQUIRE(option.Order(EnvQueryRunMode::SingleResult).Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(option.Order(EnvQueryRunMode::AllMatching)[index] == expectedDefault[index]);
        CHECK(option.Order(EnvQueryRunMode::RandomBest5Pct)[index] == expectedDefault[index]);
        CHECK(option.Order(EnvQueryRunMode::SingleResult)[index] == expectedSingle[index]);
    }

    auto asset = build(21, false);
    REQUIRE(asset);
    const EnvQueryTemplate::Option& kept = asset.Value()->Options()[0];
    for (usize index = 0; index < 4; ++index) {
        CHECK(kept.Order(EnvQueryRunMode::AllMatching)[index] == index);
        CHECK(kept.Order(EnvQueryRunMode::SingleResult)[index] == index);
    }
}

} // namespace rocks::eqs_test::core_file
