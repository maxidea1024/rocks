#include "GameFeatureTestScene.h"

#include <AssetDatabase/AssetBundleTags.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageTags.h>
#include <Core/Text/StringBuilder.h>
#include <GameFeatures/GameFeatureValidation.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 기능 데이터 에셋의 시험이다(Docs/Design/ModularGameplay 6.2절): 데이터 검사(맞는 데이터, 빈
// action, 쿠킹이 빼는 클래스, action의 이유, 이유 없는 실패, 다른 타입, 할당 실패)와 bundle
// 태그(preload 셋과 action의 필드).
using namespace rocks;

namespace game_feature_data_tests_file {

using asset_test::FixedId;
using game_feature_test::FeatureScene;

namespace {

constexpr usize ProblemBytes = 128;

struct Verdict {
    explicit Verdict(Allocator& allocator) noexcept : problem(allocator) {
    }

    StringBuilder<ProblemBytes> problem;
    ErrorCode error = ErrorCode::None;
};

void Check(FeatureScene& scene, ObjectHandle data, Verdict& out) noexcept {
    ObjectRegistry& registry = *scene.env.source;
    auto valid = ValidateGameFeatureData(registry, registry.OwnerAccess(), data,
                                         scene.env.allocator, out.problem);
    out.error = valid ? ErrorCode::None : valid.Error();
}

bool AddSoft(Array<SoftObjectRef<Asset>>& list, uint64 id) noexcept {
    SoftObjectRef<Asset> ref(list.GetAllocator());
    return ref.TryAssign(FixedId(id), "") && list.TryPushBack(Move(ref));
}

bool HasTag(FeatureScene& scene, const AssetTagSink& sink, StringView key, uint64 id) noexcept {
    auto text = TryFormat(scene.env.allocator, "{}", FixedId(id));
    if (!text) {
        return false;
    }

    for (const PackageTag& tag : sink.Tags()) {
        if (tag.key.View() == key && tag.value.View() == text.Value().View()) {
            return true;
        }
    }

    return false;
}

} // namespace

// action이 없거나 모두 맞으면 문제가 없다. problem에는 아무것도 쓰지 않는다.
TEST(GameFeatureData_Valid) {
    FeatureScene scene;
    REQUIRE(scene.ready);
    Verdict empty(scene.env.allocator);
    Check(scene, scene.data, empty);
    CHECK(empty.error == ErrorCode::None && empty.problem.View().IsEmpty());

    REQUIRE(scene.AddAction("First") != nullptr);
    REQUIRE(scene.AddAction("Second") != nullptr);
    Verdict two(scene.env.allocator);
    Check(scene, scene.data, two);
    CHECK(two.error == ErrorCode::None && two.problem.View().IsEmpty());
}

// 첫 문제에서 멈추고, 이유에 순번과 타입을 적는다.
TEST(GameFeatureData_ActionProblems) {
    FeatureScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddAction("Good") != nullptr);
    auto* bad = scene.AddAction("Bad");
    REQUIRE(bad != nullptr);
    REQUIRE(bad->problem.TryAssign("no weather is chosen"));
    // 뒤의 빈 칸은 앞의 문제가 풀릴 때까지 알리지 않는다.
    REQUIRE(scene.Append(ObjectHandle{}));
    Verdict reason(scene.env.allocator);
    Check(scene, scene.data, reason);
    CHECK(reason.error == ErrorCode::InvalidArgument &&
          reason.problem.View() == "action 1 (TestFeatureAction): no weather is chosen");

    // 이유를 쓰지 않은 실패도 무엇이 틀렸는지 알 수 있게 적는다.
    bad->problem.Clear();
    bad->failSilently = true;
    Verdict silent(scene.env.allocator);
    Check(scene, scene.data, silent);
    CHECK(silent.error == ErrorCode::InvalidArgument &&
          silent.problem.View() == "action 1 (TestFeatureAction): its settings are not valid");

    bad->failSilently = false;
    Verdict hole(scene.env.allocator);
    Check(scene, scene.data, hole);
    CHECK(hole.error == ErrorCode::InvalidArgument &&
          hole.problem.View().Contains("action 2 is empty"));
}

// 쿠킹이 빼는 클래스의 action은 게임에서 빈 칸이 되므로 거부한다.
TEST(GameFeatureData_EditorOnlyAction) {
    using Action = game_feature_fixture::TestEditorFeatureAction;
    FeatureScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle action =
        asset_test::Make<Action>(*scene.env.source, TypeIdOf<Action>(), scene.data, "Editor");
    REQUIRE(!action.IsNull() && scene.Append(action));
    Verdict verdict(scene.env.allocator);
    Check(scene, scene.data, verdict);
    CHECK(verdict.error == ErrorCode::InvalidArgument &&
          verdict.problem.View().Contains("action 0 (TestEditorFeatureAction)") &&
          verdict.problem.View().Contains("editor-only"));
}

// 데이터 에셋이 아니면 문제 문장 없이 그 오류다. 할당은 어디서 실패해도 OutOfMemory다.
TEST(GameFeatureData_CheckFailures) {
    FeatureScene scene;
    REQUIRE(scene.ready);
    auto* bad = scene.AddAction("Bad");
    REQUIRE(bad != nullptr);
    Verdict other(scene.env.allocator);
    Check(scene, scene.package.Handle(), other);
    CHECK(other.error == ErrorCode::TypeMismatch && other.problem.View().IsEmpty());

    // inline 버퍼를 넘겨 이유를 담는 두 버퍼가 모두 할당하게 한다.
    for (usize index = 0; index < 40; ++index) {
        REQUIRE(bad->problem.TryAppend("a long reason; "));
    }

    ObjectRegistry& registry = *scene.env.source;
    // 상한은 무한 반복을 막는 장치다.
    constexpr uint64 MaxAttempts = 100;
    ErrorCode last = ErrorCode::OutOfMemory;
    uint64 failures = 0;
    for (uint64 failAt = 1; last == ErrorCode::OutOfMemory && failAt < MaxAttempts; ++failAt) {
        test::NFailAllocator failing(scene.env.allocator);
        failing.FailOnAttempt(failAt);
        StringBuilder<ProblemBytes> problem(failing);
        auto valid =
            ValidateGameFeatureData(registry, registry.OwnerAccess(), scene.data, failing, problem);
        last = valid ? ErrorCode::None : valid.Error();
        failures += last == ErrorCode::OutOfMemory ? 1 : 0;
    }

    CHECK(last == ErrorCode::InvalidArgument && failures >= 2);
}

// preload 셋은 자기 bundle에, action의 필드는 action이 적은 bundle에 든다.
TEST(GameFeatureData_BundleTags) {
    constexpr uint64 Both = 71;
    constexpr uint64 Client = 72;
    constexpr uint64 Server = 73;
    constexpr uint64 FromAction = 74;
    FeatureScene scene;
    REQUIRE(scene.ready);
    GameFeatureData* data = scene.Data();
    REQUIRE(data != nullptr);
    REQUIRE(AddSoft(data->preload, Both) && AddSoft(data->clientPreload, Client) &&
            AddSoft(data->serverPreload, Server));
    auto* action = scene.AddAction("Action");
    REQUIRE(action != nullptr);
    REQUIRE(action->clientAsset.TryAssign(FixedId(FromAction), ""));

    ObjectRegistry& registry = *scene.env.source;
    AssetTagSink sink(scene.env.allocator);
    REQUIRE(CollectPackageBundleTags(registry, registry.OwnerAccess(), scene.package.Handle(),
                                     scene.env.allocator, sink));
    CHECK(HasTag(scene, sink, "Bundle.Client", Both) && HasTag(scene, sink, "Bundle.Server", Both));
    CHECK(HasTag(scene, sink, "Bundle.Client", Client) &&
          HasTag(scene, sink, "Bundle.Server", Server) &&
          HasTag(scene, sink, "Bundle.Client", FromAction));
    CHECK(sink.Tags().Size() == 5);
}

} // namespace game_feature_data_tests_file
