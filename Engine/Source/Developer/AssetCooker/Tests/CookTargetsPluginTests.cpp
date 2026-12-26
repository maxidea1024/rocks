#include "../../AssetDatabase/Tests/DerivedTestGenerator.h"
#include "../../AssetDatabase/Tests/PluginMountTestSupport.h"
#include "CookTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/DerivedAssetResolve.h>

// 플러그인 마운트의 쿠킹 대상 시험이다(Docs/Design/AssetSystem 4.8절 5·8): 플러그인 디렉터리·에셋
// 뿌리와 PrimaryAsset 규칙, 마운트를 넘는 의존, 마운트마다 있는 언어별 폴더, 참조 방향을 어긴
// Hard·Soft·bundle 간선, 대상에서 꺼지는 플러그인, 게임 기능의 데이터 에셋(Fishing은 게임 기능이라
// 전체 쿠킹에 늘 `/Fishing/Fishing`이 든다 — Docs/Design/ModularGameplay 6.3절).
using namespace rocks;

namespace cook_targets_plugin_tests_file {

using namespace rocks::cook_test;
using plugin_mount_test::FishingMount;
using plugin_mount_test::MountScenePlugins;
using plugin_mount_test::RacingMount;
using plugin_mount_test::SceneMountCount;

namespace {

constexpr uint64 LevelId = 510;
constexpr uint64 PropId = 511;
constexpr uint64 RodId = 520;
constexpr uint64 LureId = 521;
constexpr uint64 RodKoId = 522;
constexpr uint64 FeatureId = 523;
constexpr uint64 CarId = 530;
constexpr uint64 WaveId = 540;

constexpr StringView LevelFile = "Project/Content/Maps/L.rasset";
constexpr StringView PropFile = "Project/Content/Props/A.rasset";
constexpr StringView RodFile = "Project/Plugins/Fishing/Content/Rod.rasset";
constexpr StringView LureFile = "Project/Plugins/Fishing/Content/Lures/Lure.rasset";
constexpr StringView RodKoFile = "Project/Plugins/Fishing/Content/Localized/ko/Rod.rasset";
constexpr StringView FeatureFile = "Project/Plugins/Fishing/Content/Fishing.rasset";
constexpr StringView CarFile = "Project/Plugins/Racing/Content/Car.rasset";
constexpr StringView WaveFile = "Engine/Plugins/Water/Content/Wave.rasset";

// 두 루트 장면에 플러그인 넷을 건 배치다. 노드는 시험이 만든다.
struct PluginCookScene : CookScene {
    explicit PluginCookScene(AssetEnv& sceneEnv) noexcept
        : CookScene(sceneEnv, true),
          mounted(MountScenePlugins(layout) && layout.MountCount() == SceneMountCount) {
    }

    bool mounted;
};

// 모든 의존을 결과가 쓰지 않는다고 답하는 처리기다.
class PluginSkipProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x534b495050525243ull, 1}, Guid{0x534b495050525256ull, 1}};
    }

    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry&, const TargetProfile&,
                           const PackageDependencyEntry&) const noexcept override {
        return CookDependencyRule::Skip;
    }
};

} // namespace

// 플러그인 마운트도 뿌리가 된다. 참조되지 않은 플러그인 콘텐츠는 저절로 들지 않는다.
TEST(CookTargets_PluginMount) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginCookScene scene(env);
    REQUIRE(scene.mounted);
    const Dep levelDeps[] = {{CarId, K::Hard}};
    const Dep rodDeps[] = {{PropId, K::Hard}, {WaveId, K::Hard}};
    const Node nodes[] = {{LevelFile, LevelId, NodeType::Test, levelDeps},
                          {PropFile, PropId},
                          {RodFile, RodId, NodeType::Test, rodDeps},
                          {LureFile, LureId},
                          {RodKoFile, RodKoId},
                          {FeatureFile, FeatureId},
                          {CarFile, CarId},
                          {WaveFile, WaveId}};
    REQUIRE(scene.Build(nodes));
    REQUIRE(scene.index.Count() == 8 && scene.index.Diagnostics().IsEmpty());
    CookTargetSet out(env.allocator);

    // `/Game/` 전체는 참조한 Racing의 Car까지다(게임 기능의 데이터 에셋은 늘 든다).
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 game[] = {LevelId, PropId, FeatureId, CarId};
    CHECK(SameTargets(out, game) && out.diagnostics.IsEmpty());

    // 마운트 이름은 대소문자를 가리지 않는다. Fishing이 참조하는 것은 마운트를 넘어 따라간다.
    // 언어별 폴더의 판은 언어를 지정하지 않으면 빠진다.
    scene.ResetSettings();
    REQUIRE(Push(scene.settings.alwaysCook, "/fishing/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 fishing[] = {PropId, RodId, LureId, FeatureId, WaveId};
    CHECK(SameTargets(out, fishing) && out.diagnostics.IsEmpty());

    // 언어를 지정하면 그 마운트의 언어별 폴더가 준 판이 원본과 함께 든다.
    REQUIRE(Push(scene.settings.cultures, "ko"));
    scene.settings.alwaysCook.Clear();
    REQUIRE(Push(scene.settings.alwaysCook, "/Fishing/Rod"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 localized[] = {PropId, RodId, RodKoId, FeatureId, WaveId};
    CHECK(SameTargets(out, localized) && out.diagnostics.IsEmpty());

    // PrimaryAsset 규칙의 플러그인 디렉터리, 플러그인 안 NeverCook, 부분 쿠킹의 경로 인자.
    scene.ResetSettings();
    const StringView lures[] = {"/Fishing/Lures/", "/Racing/"};
    REQUIRE(AddRule(scene.settings, "TestAsset", lures));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 ruled[] = {LureId, FeatureId, CarId};
    CHECK(SameTargets(out, ruled) && out.diagnostics.IsEmpty());
    CHECK(TargetOf(out, LureId)->primary && TargetOf(out, CarId)->primary);
    REQUIRE(Push(scene.settings.neverCook, "/Racing/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 lureOnly[] = {LureId, FeatureId};
    CHECK(SameTargets(out, lureOnly) && out.diagnostics.IsEmpty());
    const StringView paths[] = {"/Water/Wave"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(paths), out));
    CHECK(TargetOf(out, WaveId) != nullptr && TargetOf(out, FeatureId) == nullptr &&
          !out.HasErrors());

    // 배치에 없는 마운트는 규칙 형식 오류다(설정 읽기가 먼저 막는다).
    scene.ResetSettings();
    REQUIRE(Push(scene.settings.alwaysCook, "/Nowhere/"));
    CHECK(ComputeCookTargets(env.allocator, scene.Request(), out).Error() ==
          ErrorCode::InvalidArgument);
}

// 저장한 뒤 규칙이 바뀌어 참조 방향을 어긴 에셋은 쿠킹에서 오류다. 어긴 의존은 따라가지 않는다.
TEST(CookTargets_PluginReferenceDirection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginCookScene scene(env);
    REQUIRE(scene.mounted);
    const uint64 textIds[] = {RodId};
    IdTexts ids(env.allocator, textIds);
    REQUIRE(ids.ready);
    // `/Game`은 게임 기능 Fishing을 못 보고, Racing은 Water를 적지 않았고, Water는 `/Game`을 못
    // 본다. EditorOnly 의존은 쿠킹이 따라가지 않으므로 보지 않는다.
    const Dep levelDeps[] = {{RodId, K::Hard}, {CarId, K::Hard}};
    const Dep propDeps[] = {{LureId, K::EditorOnly}};
    const Dep carDeps[] = {{WaveId, K::Soft}};
    const Dep waveDeps[] = {{PropId, K::Hard}};
    const PackageTagInput arenaTags[] = {{"Bundle.Tools", ids(RodId)}};
    constexpr uint64 ArenaId = 512;
    const Node nodes[] = {
        {LevelFile, LevelId, NodeType::Test, levelDeps},
        {PropFile, PropId, NodeType::Test, propDeps},
        {"Project/Content/Maps/Arena.rasset", ArenaId, NodeType::Test, {}, arenaTags},
        {RodFile, RodId},
        {LureFile, LureId},
        {FeatureFile, FeatureId},
        {CarFile, CarId, NodeType::Test, carDeps},
        {WaveFile, WaveId, NodeType::Test, waveDeps}};
    REQUIRE(scene.Build(nodes));
    REQUIRE(scene.index.Diagnostics().IsEmpty());
    CookTargetSet out(env.allocator);
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/"));
    const StringView maps[] = {"/Game/Maps/"};
    REQUIRE(AddRule(scene.settings, "TestAsset", maps));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    // Soft는 쿠킹 설정이 따라가지 않아도 방향을 본다.
    const uint64 expected[] = {LevelId, PropId, ArenaId, FeatureId, CarId};
    CHECK(SameTargets(out, expected));
    const ExpectedDiagnostic diagnostics[] = {{C::CrossMountReference, false, LevelId, RodId, 0},
                                              {C::CrossMountReference, false, ArenaId, RodId, 0},
                                              {C::CrossMountReference, false, CarId, WaveId, 0}};
    CHECK(SameDiagnostics(out.diagnostics, diagnostics) && out.HasErrors());

    // 쿠킹하지 않는 에셋의 참조는 보지 않는다. Water는 쿠킹할 때 걸린다.
    scene.ResetSettings();
    REQUIRE(Push(scene.settings.alwaysCook, "/Water/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 wave[] = {FeatureId, WaveId};
    CHECK(SameTargets(out, wave));
    const ExpectedDiagnostic engine[] = {{C::CrossMountReference, false, WaveId, PropId, 0}};
    CHECK(SameDiagnostics(out.diagnostics, engine));
}

// 파생 에셋은 원본의 마운트에 속한다: 게임 기능 안의 선언은 쿠킹되고, 볼 수 없거나 꺼진 마운트의
// 원본으로 선언하면 오류다(Docs/Design/AssetSystem 24.4절).
TEST(CookTargets_PluginDerivedAssets) {
    using namespace rocks::editor_set_test;
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginCookScene scene(env);
    REQUIRE(scene.mounted);
    const String rod = DerivedTestTagValue(env.allocator, RodId, "1");
    const String car = DerivedTestTagValue(env.allocator, CarId, "2");
    const PackageTagInput lureTags[] = {{DerivedTestTagKey, rod.View()}};
    const PackageTagInput levelTags[] = {{DerivedTestTagKey, rod.View()},
                                         {DerivedTestTagKey, car.View()}};
    const Node nodes[] = {{LevelFile, LevelId, NodeType::Test, {}, levelTags},
                          {RodFile, RodId},
                          {LureFile, LureId, NodeType::Test, {}, lureTags},
                          {FeatureFile, FeatureId},
                          {CarFile, CarId}};
    REQUIRE(scene.Build(nodes));
    DerivedAssetGeneratorTable generators(env.allocator);
    DerivedTestGenerator generator;
    REQUIRE(generators.Add(generator) && ResolveDerivedAssets(scene.index, generators, {}));
    const AssetId rodDerived = DerivedTestId(RodId, "1");
    const AssetId carDerived = DerivedTestId(CarId, "2");
    auto rodEntry = scene.index.FindById(rodDerived);
    auto carEntry = scene.index.FindById(carDerived);
    REQUIRE(rodEntry && carEntry);
    CHECK(rodEntry.Value()->mount == FishingMount && carEntry.Value()->mount == RacingMount);

    const auto isTarget = [](const CookTargetSet& set, AssetId id) noexcept {
        for (const CookTarget& target : set.targets) {
            if (target.id == id) {
                return true;
            }
        }

        return false;
    };
    const auto crosses = [](const CookTargetSet& set, uint64 from, AssetId to) noexcept {
        for (const CookDiagnostic& diagnostic : set.diagnostics) {
            if (diagnostic.code == C::CrossMountReference && !diagnostic.warning &&
                diagnostic.asset == FixedId(from) && diagnostic.related == to) {
                return true;
            }
        }

        return false;
    };
    CookTargetSet out(env.allocator);
    REQUIRE(Push(scene.settings.alwaysCook, "/Fishing/Lures/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    CHECK(out.diagnostics.IsEmpty() && isTarget(out, rodDerived));

    // `/Game`은 게임 기능을 못 보지만 Racing은 본다.
    scene.ResetSettings();
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    CHECK(out.diagnostics.Size() == 1 && crosses(out, LevelId, rodDerived));
    CHECK(!isTarget(out, rodDerived) && isTarget(out, carDerived));

    const AssetMount disabled[] = {RacingMount};
    CookTargetRequest request = scene.Request();
    request.disabledMounts = disabled;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(crosses(out, LevelId, carDerived) && !isTarget(out, carDerived));
}

// 처리기가 뺀 의존은 방향을 보지 않지만, 같은 에셋이 bundle 구성원이면 그 참조로 본다.
TEST(CookTargets_PluginBundleOfSkippedDependency) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginCookScene scene(env);
    REQUIRE(scene.mounted);
    const uint64 textIds[] = {RodId};
    IdTexts ids(env.allocator, textIds);
    REQUIRE(ids.ready);
    const Dep levelDeps[] = {{RodId, K::Hard}};
    const PackageTagInput levelTags[] = {{"Bundle.Tools", ids(RodId)}};
    const Node nodes[] = {{LevelFile, LevelId, NodeType::Test, levelDeps, levelTags},
                          {RodFile, RodId},
                          {FeatureFile, FeatureId}};
    REQUIRE(scene.Build(nodes));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/"));
    DefaultCookProcessor fallback;
    PluginSkipProcessor skipping;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(IdOf<TestAsset>(), skipping));
    TargetProfile profile(env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    CookTargetRequest request = scene.Request();
    request.processors = &table;
    request.profile = &profile;
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(out.diagnostics.IsEmpty());

    const StringView maps[] = {"/Game/Maps/"};
    REQUIRE(AddRule(scene.settings, "TestAsset", maps));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 expected[] = {LevelId, FeatureId};
    CHECK(SameTargets(out, expected));
    const ExpectedDiagnostic diagnostics[] = {{C::CrossMountReference, false, LevelId, RodId, 0}};
    CHECK(SameDiagnostics(out.diagnostics, diagnostics));
}

// 대상에서 꺼지는 플러그인의 콘텐츠는 쿠킹하지 않는다. 디렉터리와 규칙은 조용히 비켜 가고, 경로로
// 명시하면 경고이며, 쿠킹하는 에셋이 참조하면 오류다.
TEST(Cook_PluginDisabledForTarget) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginCookScene scene(env);
    REQUIRE(scene.mounted);
    const Dep levelDeps[] = {{CarId, K::Hard}};
    const Dep rodDeps[] = {{CarId, K::Hard}};
    const Node nodes[] = {{LevelFile, LevelId, NodeType::Test, levelDeps},
                          {PropFile, PropId},
                          {RodFile, RodId, NodeType::Test, rodDeps},
                          {RodKoFile, RodKoId},
                          {FeatureFile, FeatureId},
                          {CarFile, CarId}};
    REQUIRE(scene.Build(nodes));
    CookTargetSet out(env.allocator);
    const AssetMount disabled[] = {RacingMount};
    CookTargetRequest request = scene.Request();
    request.disabledMounts = disabled;

    REQUIRE(Push(scene.settings.alwaysCook, "/Racing/"));
    const StringView rule[] = {"/Racing/", "/Game/Props/"};
    REQUIRE(AddRule(scene.settings, "TestAsset", rule));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 props[] = {PropId, FeatureId};
    CHECK(SameTargets(out, props) && out.diagnostics.IsEmpty());

    scene.ResetSettings();
    REQUIRE(Push(scene.settings.alwaysCook, "/Racing/Car"));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const ExpectedDiagnostic named[] = {{C::NeverCookReferenced, true, CarId, 0, 0}};
    const uint64 feature[] = {FeatureId};
    CHECK(SameTargets(out, feature) && SameDiagnostics(out.diagnostics, named) && !out.HasErrors());

    // 켜져 있으면 되는 참조가 그 대상에서만 오류다.
    scene.ResetSettings();
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Maps/L"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 both[] = {LevelId, FeatureId, CarId};
    CHECK(SameTargets(out, both) && out.diagnostics.IsEmpty());
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 level[] = {LevelId, FeatureId};
    const ExpectedDiagnostic crossing[] = {{C::CrossMountReference, false, LevelId, CarId, 0}};
    CHECK(SameTargets(out, level) && SameDiagnostics(out.diagnostics, crossing));

    // 꺼진 플러그인의 에셋은 쿠킹하지 않으므로 그 참조도, 언어별 판도, 데이터 에셋도 보지 않는다.
    const AssetMount off[] = {FishingMount, RacingMount};
    request.disabledMounts = off;
    scene.ResetSettings();
    REQUIRE(Push(scene.settings.cultures, "ko"));
    REQUIRE(Push(scene.settings.alwaysCook, "/Fishing/"));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Props/"));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 propOnly[] = {PropId};
    CHECK(SameTargets(out, propOnly) && out.diagnostics.IsEmpty());
}

// 게임 기능의 데이터 에셋은 설정에 적지 않아도 PrimaryAsset이고 전체 쿠킹의 뿌리다. 그 의존과
// bundle 구성원도 함께 든다. 판정기의 답도 같다.
TEST(CookTargets_GameFeatureData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginCookScene scene(env);
    REQUIRE(scene.mounted);
    const uint64 textIds[] = {LureId};
    IdTexts ids(env.allocator, textIds);
    REQUIRE(ids.ready);
    const Dep featureDeps[] = {{RodId, K::Hard}};
    const PackageTagInput featureTags[] = {{"Bundle.Client", ids(LureId)}};
    const Node nodes[] = {{PropFile, PropId},
                          {RodFile, RodId},
                          {LureFile, LureId},
                          {FeatureFile, FeatureId, NodeType::Test, featureDeps, featureTags},
                          {CarFile, CarId}};
    REQUIRE(scene.Build(nodes));
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 feature[] = {RodId, LureId, FeatureId};
    CHECK(SameTargets(out, feature) && out.diagnostics.IsEmpty());
    CHECK(TargetOf(out, FeatureId)->primary && !TargetOf(out, RodId)->primary);

    auto entry = scene.index.FindById(FixedId(FeatureId));
    auto rod = scene.index.FindById(FixedId(RodId));
    REQUIRE(entry && rod);
    CookPrimaryAssetJudge judge(env.allocator);
    REQUIRE(judge.Initialize(scene.layout, env.types, scene.settings));
    auto judged = judge.Judge(*entry.Value());
    auto judgedRod = judge.Judge(*rod.Value());
    CHECK(judged && judged.Value() && judgedRod && !judgedRod.Value());

    // 부분 쿠킹은 데이터 에셋을 끌어오지 않고, 스스로 대상이면 표시한다.
    const StringView prop[] = {"/Game/Props/A"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(prop), out));
    const uint64 propOnly[] = {PropId};
    CHECK(SameTargets(out, propOnly) && out.diagnostics.IsEmpty());
    const StringView named[] = {"/fishing/fishing"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(named), out));
    CHECK(SameTargets(out, feature) && TargetOf(out, FeatureId)->primary);

    // neverCook은 데이터 에셋을 조용히 빼지 못한다.
    REQUIRE(Push(scene.settings.neverCook, "/Fishing/Fishing"));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const ExpectedDiagnostic never[] = {{C::NeverCookReferenced, false, FeatureId, 0,
                                         static_cast<uint32>(AssetMountIndex(FishingMount))}};
    CHECK(out.targets.IsEmpty() && SameDiagnostics(out.diagnostics, never));
}

// 데이터 에셋이 없는 게임 기능은 전체 쿠킹의 오류다. 부분 쿠킹과 대상에서 꺼진 기능은 보지 않는다.
TEST(CookTargets_GameFeatureWithoutData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PluginCookScene scene(env);
    REQUIRE(scene.mounted);
    const Node nodes[] = {{PropFile, PropId}, {RodFile, RodId}};
    REQUIRE(scene.Build(nodes));
    REQUIRE(Push(scene.settings.alwaysCook, "/Game/Props/"));
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 props[] = {PropId};
    const ExpectedDiagnostic missing[] = {
        {C::MissingDependency, false, 0, 0, static_cast<uint32>(AssetMountIndex(FishingMount))}};
    CHECK(SameTargets(out, props) && SameDiagnostics(out.diagnostics, missing) && out.HasErrors());

    const StringView prop[] = {"/Game/Props/A"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(prop), out));
    CHECK(SameTargets(out, props) && out.diagnostics.IsEmpty());

    const AssetMount off[] = {FishingMount};
    CookTargetRequest request = scene.Request();
    request.disabledMounts = off;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(SameTargets(out, props) && out.diagnostics.IsEmpty());
}

} // namespace cook_targets_plugin_tests_file
