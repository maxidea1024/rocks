#include "../../AssetDatabase/Tests/DerivedTestGenerator.h"
#include "CookProjectTestSupport.h"
#include "CookRunScene.h"
#include "CookTestSupport.h"
#include "DeclaredReferenceProcessor.h"

#include <AssetCooker/CookArtifacts.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/CookedManifest.h>
#include <Base/InitializerList.h>

// 선언한 파생 에셋의 쿠킹 시험이다(Docs/Design/AssetSystem 24.5절): 대상과 진단, 의존 먼저 순서,
// 선언을 빠뜨린 처리기, 생성기 실패, 바뀐 것만 다시 쿠킹, 에디터 소스의 id 뿌리.
using namespace rocks;
namespace cook_derived_asset_tests_file {

using namespace rocks::editor_set_test;
using cook_project_test::ProjectScene;
using cook_test::CookScene;
using cook_test::DeclaredReferenceProcessor;
using cook_test::Dep;
using cook_test::Node;

namespace {

constexpr uint64 LevelId = 2830;
constexpr uint64 UnusedLevelId = 2831;
constexpr uint64 OtherLevelId = 2832;
constexpr int32 ChangedLeafValue = 40;

usize RecordPosition(const CookRunOutput& output, AssetId id) noexcept {
    for (usize index = 0; index < output.records.Size(); ++index) {
        if (output.records[index].asset == id) {
            return index;
        }
    }

    return output.records.Size();
}

template <class Dependencies>
bool DependsHard(const Dependencies& dependencies, AssetId id) noexcept {
    for (const CookedManifestDependency& dependency : dependencies) {
        if (dependency.asset == id && dependency.kind == PackageDependencyKind::Hard) {
            return true;
        }
    }

    return false;
}

bool HasDiagnostic(const Array<CookDiagnostic>& diagnostics, AssetDiagnosticCode code,
                   AssetId asset, AssetId related) noexcept {
    for (const CookDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.code == code && !diagnostic.warning && diagnostic.asset == asset &&
            diagnostic.related == related) {
            return true;
        }
    }

    return false;
}

bool TargetsContain(const CookTargetSet& targets, AssetId id) noexcept {
    for (const CookTarget& target : targets.targets) {
        if (target.id == id) {
            return true;
        }
    }

    return false;
}

// 프로젝트 장면에 Leaf|1을 선언한 Levels/Level과 Leaf|2를 선언한 Unused/Level을 더한 것이다.
// Levels 아래만 쿠킹한다.
struct DerivedProjectScene {
    DerivedProjectScene(AssetEnv& owner, const char* tag,
                        CookProcessorTable::DerivedCookFilter isCooked = nullptr) noexcept
        : env(owner), project(owner, tag), table(owner.allocator, owner.types, processor) {
        String levels(env.allocator);
        ready = project.ready && table.AddDerivedGenerator(generator, isCooked) &&
                project.files.AddDirectory("Content/Levels") &&
                project.files.AddDirectory("Content/Unused") &&
                AddLevel(*env.source, "Content/Levels/Level.rasset", LevelId, "1") &&
                AddLevel(*env.source, "Content/Unused/Level.rasset", UnusedLevelId, "2") &&
                Rebuild() && levels.TryAssign("/Game/Levels/");
        project.settings.alwaysCook.Clear();
        ready = ready && project.settings.alwaysCook.TryPushBack(Move(levels));
    }

    bool AddLevel(ObjectRegistry& registry, StringView file, uint64 id, StringView value) noexcept {
        const String text = DerivedTestTagValue(env.allocator, LeafId, value);
        const PackageTagInput tags[] = {{DerivedTestTagKey, text.View()}};
        return AddTaggedAsset(env.allocator, registry, project.files, file, FixedId(id), tags);
    }

    bool Rebuild() noexcept {
        return project.index.Rebuild(project.files, ProjectScene::ReadOptions()).IsOk();
    }

    // Leaf를 다른 값의 파일로 바꾼다.
    bool ChangeLeaf() noexcept {
        RootRef<Package> package;
        const ObjectHandle leaf = MakeAsset<TestAsset>(*env.target, LeafId, package);
        TestAsset* value = Pointer<TestAsset>(*env.target, leaf);
        if (value == nullptr) {
            return false;
        }

        value->value = ChangedLeafValue;
        const Array<uint8> bytes =
            Write(env.allocator, *env.target, package.Handle(), EditorOptions());
        project.files.Remove("Content/Leaf.rasset");
        ++project.files.modifiedShift;
        return !bytes.IsEmpty() && project.files.AddFile("Content/Leaf.rasset", bytes.View()) &&
               Rebuild();
    }

    // file을 target Registry로 다시 쓴다(내용이 바뀐 파일). id마다 한 번만 부를 수 있다. value가
    // null이면 선언이 없다.
    bool Redeclare(StringView file, uint64 id, const StringView* value) noexcept {
        project.files.Remove(file);
        ++project.files.modifiedShift;
        const bool added = value != nullptr ? AddLevel(*env.target, file, id, *value)
                                            : AddTaggedAsset(env.allocator, *env.target,
                                                             project.files, file, FixedId(id), {});
        return added && Rebuild();
    }

    // 게시된 매니페스트에 ids만 있는지 본다.
    void CheckManifest(Span<const AssetId> ids) noexcept {
        auto manifest =
            ReadCookedManifest(env.allocator, project.files.Bytes(cook_project_test::Manifest));
        REQUIRE(manifest);
        CHECK(manifest.Value().entries.Size() == ids.Size());
        for (AssetId id : ids) {
            CHECK(manifest.Value().Find(id) != nullptr);
        }
    }

    // 쿠킹하고 (쿠킹한 수, 재사용한 수)와 게시를 본다. paths가 있으면 부분 쿠킹이다.
    void CheckCook(uint64 cooked, uint64 reused, Span<const StringView> paths = {}) noexcept {
        CookProjectRequest request = project.Request(paths);
        request.processors = &table;
        CookProjectResult result(env.allocator);
        REQUIRE(CookProject(env.allocator, request, result));
        CHECK(result.published && result.diagnostics.IsEmpty());
        CHECK(result.cooked == cooked && result.reused == reused);
        CHECK(project.set.Count() == 0);
        // 쿠킹이 건 생성기는 끝나면 뗀다.
        CHECK(project.set.SetDerivedGenerators(nullptr) == nullptr);
    }

    AssetEnv& env;
    ProjectScene project;
    DerivedTestGenerator generator;
    DeclaredReferenceProcessor processor;
    CookProcessorTable table;
    bool ready = false;
};

// 전체 장면(Sources 여덟)에 Leaf|1을 선언한 Level을 더한 실행 장면이다.
struct DerivedRunScene {
    explicit DerivedRunScene(AssetEnv& env) noexcept : run(env, false, &processor, false) {
        const String text = DerivedTestTagValue(env.allocator, LeafId, "1");
        const PackageTagInput tags[] = {{DerivedTestTagKey, text.View()}};
        ready = run.ready && run.table.AddDerivedGenerator(generator) &&
                AddTaggedAsset(env.allocator, *env.source, run.project.files, "Level.rasset",
                               FixedId(LevelId), tags) &&
                run.project.Rebuild() &&
                ResolveDerivedAssets(run.project.index, run.table.DerivedGenerators(), {}) &&
                run.Prepare() && !run.keys.HasErrors();
    }

    DerivedTestGenerator generator;
    DeclaredReferenceProcessor processor;
    CookRunScene run;
    bool ready = false;
};

} // namespace

// 쿠킹하는 레벨이 선언한 것만 쿠킹하고, 레벨과 원본을 잇는다. 그대로면 모두 재사용한다.
TEST(CookDerived_CooksOnlyDeclaredByTargets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedProjectScene scene(env, "cook-derived-only");
    REQUIRE(scene.ready);
    scene.CheckCook(3, 0);
    const AssetId used = DerivedTestId(LeafId, "1");
    auto manifest =
        ReadCookedManifest(env.allocator, scene.project.files.Bytes(cook_project_test::Manifest));
    REQUIRE(manifest);
    REQUIRE(manifest.Value().entries.Size() == 3);
    CHECK(manifest.Value().Find(DerivedTestId(LeafId, "2")) == nullptr);
    const CookedManifestEntry* level = manifest.Value().Find(FixedId(LevelId));
    const CookedManifestEntry* derived = manifest.Value().Find(used);
    REQUIRE(level != nullptr && derived != nullptr);
    CHECK(DependsHard(level->dependencies, used));
    CHECK(DependsHard(derived->dependencies, FixedId(LeafId)));

    const Array<uint8> first = scene.project.Copy(cook_project_test::Manifest);
    scene.CheckCook(0, 3);
    CHECK(SameBytes(scene.project.files.Bytes(cook_project_test::Manifest), first.View()));
    CHECK(scene.generator.builds == 1);
}

// 원본, 생성기 판, 값이 바뀌면 파생 에셋과 그것을 참조하는 레벨을 다시 쿠킹한다.
TEST(CookDerived_RecooksWhenInputsChange) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedProjectScene scene(env, "cook-derived-changes");
    REQUIRE(scene.ready);
    scene.CheckCook(3, 0);
    REQUIRE(scene.ChangeLeaf());
    scene.CheckCook(3, 0);
    ++scene.generator.version;
    scene.CheckCook(2, 1);

    const StringView value("3");
    REQUIRE(scene.Redeclare("Content/Levels/Level.rasset", LevelId, &value));
    scene.CheckCook(2, 1);
    const AssetId ids[] = {FixedId(LevelId), FixedId(LeafId), DerivedTestId(LeafId, "3")};
    scene.CheckManifest(ids);
}

// 부분 쿠킹: 기존 레벨의 조합은 남고, 새로 쿠킹한 레벨의 조합이 더해진다. 기존 레벨이 선언을 지우면
// 그 조합도 매니페스트에서 빠진다. 결과는 같은 레벨 둘을 전체 쿠킹한 것과 같다.
TEST(CookDerived_PartialCookKeepsAndDrops) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedProjectScene scene(env, "cook-derived-partial");
    REQUIRE(scene.ready);
    scene.CheckCook(3, 0);
    const AssetId one = DerivedTestId(LeafId, "1");
    const AssetId two = DerivedTestId(LeafId, "2");
    const StringView unused[] = {"/Game/Unused/Level"};
    scene.CheckCook(2, 3, unused);
    const AssetId both[] = {FixedId(LevelId), FixedId(UnusedLevelId), FixedId(LeafId), one, two};
    scene.CheckManifest(both);

    REQUIRE(scene.Redeclare("Content/Unused/Level.rasset", UnusedLevelId, nullptr));
    const StringView level[] = {"/Game/Levels/Level"};
    scene.CheckCook(1, 3, level);
    const AssetId kept[] = {FixedId(LevelId), FixedId(UnusedLevelId), FixedId(LeafId), one};
    scene.CheckManifest(kept);

    const Array<uint8> partial = scene.project.Copy(cook_project_test::Manifest);
    REQUIRE(cook_test::Push(scene.project.settings.alwaysCook, "/Game/Unused/"));
    scene.CheckCook(0, 4);
    CHECK(SameBytes(scene.project.files.Bytes(cook_project_test::Manifest), partial.View()));
}

// 프로파일이 쿠킹하지 않는 생성기의 선언은 대상·키·참조에서 모두 빠진다. 프로파일 설정 해시를
// 그대로 두어, 레벨의 키가 간선으로도 바뀌는지 함께 본다. 풀리지 않은 선언은 그래도 오류다.
TEST(CookDerived_ProfileFiltersGenerators) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedProjectScene scene(env, "cook-derived-filter",
                              [](const TargetProfile& profile) noexcept { return profile.polyte; });
    REQUIRE(scene.ready);
    CHECK(!scene.table.CooksDerived(DerivedTestName, scene.project.profile));
    CHECK(scene.table.CooksDerived("Unregistered", scene.project.profile));
    const AssetId alone[] = {FixedId(LevelId)};
    scene.CheckCook(1, 0);
    scene.CheckManifest(alone);
    CHECK(scene.generator.builds == 0);

    scene.project.profile.polyte = true;
    CHECK(scene.table.CooksDerived(DerivedTestName, scene.project.profile));
    const AssetId all[] = {FixedId(LevelId), FixedId(LeafId), DerivedTestId(LeafId, "1")};
    scene.CheckCook(3, 0);
    scene.CheckManifest(all);

    scene.project.profile.polyte = false;
    scene.CheckCook(1, 0);
    scene.CheckManifest(alone);

    const StringView rejected("x");
    REQUIRE(scene.Redeclare("Content/Levels/Level.rasset", LevelId, &rejected));
    CookProjectRequest request = scene.project.Request({});
    request.processors = &scene.table;
    CookProjectResult result(env.allocator);
    (void)CookProject(env.allocator, request, result);
    CHECK(!result.published &&
          HasDiagnostic(result.diagnostics, AssetDiagnosticCode::CorruptPackage, FixedId(LevelId),
                        DerivedTestId(LeafId, "x")));
}

// 선언한 에셋 자신이 원본이어도 서로를 기다리지 않는다. 원본이 먼저 쿠킹되며 참조만 한 빈 패키지는
// 파생 에셋의 차례에 채워진다.
TEST(CookDerived_SourceDeclaresItself) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DeclaredReferenceProcessor processor;
    DerivedTestGenerator generator;
    generator.contentOnly = true;
    CookRunScene run(env, false, &processor, false);
    REQUIRE(run.ready);
    // 선언한 쪽이 먼저 오면 순환에서도 빈 패키지를 거친다.
    StringView value;
    for (const StringView digit : {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"}) {
        const AssetId derived = DerivedTestId(LevelId, digit);
        if (value.IsEmpty() && GuidLess(FixedId(LevelId).value, derived.value)) {
            value = digit;
        }
    }

    REQUIRE(!value.IsEmpty());
    const String text = DerivedTestTagValue(env.allocator, LevelId, value);
    const PackageTagInput tags[] = {{DerivedTestTagKey, text.View()}};
    REQUIRE(run.table.AddDerivedGenerator(generator) &&
            AddTaggedAsset(env.allocator, *env.source, run.project.files, "Level.rasset",
                           FixedId(LevelId), tags) &&
            run.project.Rebuild());
    const AssetId derived = DerivedTestId(LevelId, value);
    for (const bool dependsOnSource : {false, true}) {
        generator.contentOnly = !dependsOnSource;
        ++generator.version;
        generator.builds = 0;
        REQUIRE(ResolveDerivedAssets(run.project.index, run.table.DerivedGenerators(), {}) &&
                run.Prepare() && !run.keys.HasErrors());
        CookRunOutput output(env.allocator);
        CookRunResult result(env.allocator);
        REQUIRE(CookPackages(env.allocator, run.Request(output), result));
        CHECK(result.diagnostics.IsEmpty() && generator.builds == 1);
        const usize level = RecordPosition(output, FixedId(LevelId));
        const usize at = RecordPosition(output, derived);
        REQUIRE(level < output.records.Size() && at < output.records.Size());
        CHECK(DependsHard(output.records[level].dependencies, derived));
        CHECK((level < at) == dependsOnSource);
        CHECK(DependsHard(output.records[at].dependencies, FixedId(LevelId)) == dependsOnSource);
        CHECK(run.set.Count() == 0);
    }
}

// 쿠킹하지 않는 레벨이 아직 선언해 색인에 남은 조합이라도, 쿠킹한 레벨이 쓰지 않으면 부분 쿠킹
// 뒤의 매니페스트에 없다.
TEST(CookDerived_PartialCookIgnoresUncookedDeclarers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedProjectScene scene(env, "cook-derived-stale");
    REQUIRE(scene.ready);
    scene.project.files.Remove("Content/Levels/Level.rasset");
    REQUIRE(scene.AddLevel(*env.source, "Content/Levels/Other.rasset", OtherLevelId, "2") &&
            scene.Rebuild());
    scene.CheckCook(3, 0);
    const AssetId two = DerivedTestId(LeafId, "2");
    const AssetId before[] = {FixedId(OtherLevelId), FixedId(LeafId), two};
    scene.CheckManifest(before);

    const StringView value("1");
    REQUIRE(scene.Redeclare("Content/Levels/Other.rasset", OtherLevelId, &value));
    const StringView other[] = {"/Game/Levels/Other"};
    scene.CheckCook(2, 1, other);
    CHECK(scene.project.index.FindById(two));
    const AssetId after[] = {FixedId(OtherLevelId), FixedId(LeafId), DerivedTestId(LeafId, "1")};
    scene.CheckManifest(after);
}

// 원본이 사라지거나 NeverCook이 되면 게시하지 않고 앞의 결과를 둔다.
TEST(CookDerived_LostSourceKeepsPublished) {
    for (const bool never : {false, true}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        DerivedProjectScene scene(env, never ? "cook-derived-never" : "cook-derived-lost");
        REQUIRE(scene.ready);
        scene.CheckCook(3, 0);
        const Array<uint8> published = scene.project.Copy(cook_project_test::Manifest);
        if (never) {
            REQUIRE(cook_test::Push(scene.project.settings.neverCook, "/Game/Leaf"));
        } else {
            scene.project.files.Remove("Content/Leaf.rasset");
            REQUIRE(scene.Rebuild());
        }

        const StringView level[] = {"/Game/Levels/Level"};
        CookProjectRequest request = scene.project.Request(level);
        request.processors = &scene.table;
        CookProjectResult result(env.allocator);
        REQUIRE(CookProject(env.allocator, request, result));
        CHECK(!result.published && result.HasErrors());
        CHECK(HasDiagnostic(result.diagnostics,
                            never ? AssetDiagnosticCode::NeverCookReferenced
                                  : AssetDiagnosticCode::MissingDependency,
                            DerivedTestId(LeafId, "1"), FixedId(LeafId)));
        CHECK(SameBytes(scene.project.files.Bytes(cook_project_test::Manifest), published.View()));
    }
}

// 원본을 의존으로 내지 않는 생성기는 쿠킹하지 않는 원본에서도 만든다. 원본이 없으면 선언이
// 몇이든 진단은 하나다.
TEST(CookDerived_ContentOnlySource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedProjectScene scene(env, "cook-derived-content-only");
    REQUIRE(scene.ready);
    scene.generator.contentOnly = true;
    REQUIRE(scene.AddLevel(*env.source, "Content/Levels/Other.rasset", OtherLevelId, "1") &&
            scene.Rebuild());
    REQUIRE(cook_test::Push(scene.project.settings.neverCook, "/Game/Leaf"));
    scene.CheckCook(3, 0);
    CHECK(scene.generator.builds == 1);
    const AssetId derived = DerivedTestId(LeafId, "1");
    const AssetId cooked[] = {FixedId(LevelId), FixedId(OtherLevelId), derived};
    scene.CheckManifest(cooked);

    scene.project.files.Remove("Content/Leaf.rasset");
    REQUIRE(scene.Rebuild());
    CookProjectRequest request = scene.project.Request({});
    request.processors = &scene.table;
    CookProjectResult result(env.allocator);
    REQUIRE(CookProject(env.allocator, request, result));
    CHECK(!result.published && result.HasErrors());
    usize missing = 0;
    for (const CookDiagnostic& diagnostic : result.diagnostics) {
        missing += diagnostic.code == AssetDiagnosticCode::MissingDependency &&
                           diagnostic.asset == derived && diagnostic.related == FixedId(LeafId)
                       ? 1u
                       : 0u;
    }

    CHECK(missing == 1);
}

// 원본 → 파생 에셋 → 선언한 레벨 순서로 쿠킹하고 같은 byte가 나온다.
TEST(CookDerived_OrderAndBytes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedRunScene scene(env);
    REQUIRE(scene.ready);
    const AssetId derived = DerivedTestId(LeafId, "1");
    CHECK(TargetsContain(scene.run.targets, derived));
    CookRunOutput first(env.allocator);
    CookRunOutput second(env.allocator);
    for (CookRunOutput* output : {&first, &second}) {
        CookRunResult result(env.allocator);
        REQUIRE(CookPackages(env.allocator, scene.run.Request(*output), result));
        CHECK(result.diagnostics.IsEmpty() && output->records.Size() == 10);
        const usize at = RecordPosition(*output, derived);
        REQUIRE(at < output->records.Size());
        CHECK(RecordPosition(*output, FixedId(LeafId)) < at);
        CHECK(at < RecordPosition(*output, FixedId(LevelId)));
        CHECK(output->records[at].type == IdOf<TestAsset>());
        CHECK(output->records[at].path.View().StartsWith("/Derived/TestCombination/"));
        CHECK(scene.run.set.Count() == 0);
    }

    CHECK(scene.generator.builds == 2);
    for (usize index = 0; index < first.records.Size(); ++index) {
        CHECK(first.records[index].asset == second.records[index].asset);
        CHECK(CookRunSameBytes(first.records[index].bytes, second.records[index].bytes));
    }
}

// 선언을 참조로 넣지 않은 처리기와 만들기에 실패한 생성기는 그 에셋의 오류다. Soft 참조는 된다.
TEST(CookDerived_ContractAndBuildFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedRunScene scene(env);
    REQUIRE(scene.ready);
    const AssetId derived = DerivedTestId(LeafId, "1");
    scene.processor.drop = true;
    {
        CookRunOutput output(env.allocator);
        CookRunResult result(env.allocator);
        REQUIRE(CookPackages(env.allocator, scene.run.Request(output), result));
        REQUIRE(result.diagnostics.Size() == 1);
        CHECK(HasDiagnostic(result.diagnostics, AssetDiagnosticCode::MissingDependency,
                            FixedId(LevelId), derived));
        CHECK(RecordPosition(output, FixedId(LevelId)) == output.records.Size());
        CHECK(RecordPosition(output, derived) < output.records.Size());
        CHECK(scene.run.set.Count() == 0);
    }

    // Soft로만 참조해도 약속을 지킨 것이다.
    scene.processor.drop = false;
    scene.processor.softOnly = true;
    {
        CookRunOutput output(env.allocator);
        CookRunResult result(env.allocator);
        REQUIRE(CookPackages(env.allocator, scene.run.Request(output), result));
        CHECK(result.diagnostics.IsEmpty());
        CHECK(RecordPosition(output, FixedId(LevelId)) < output.records.Size());
    }

    scene.processor.softOnly = false;
    scene.generator.buildError = ErrorCode::Unsupported;
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.run.Request(output), result));
    CHECK(result.HasErrors() && RecordPosition(output, derived) == output.records.Size());
    bool reported = false;
    for (const CookDiagnostic& diagnostic : result.diagnostics) {
        reported =
            reported || (diagnostic.asset == derived && diagnostic.error == ErrorCode::Unsupported);
    }

    CHECK(reported && scene.run.set.Count() == 0);
    CHECK(RecordPosition(output, FixedId(LeafId)) < output.records.Size());
    // 선언한 쪽은 참조만 하므로 파생 에셋의 실패를 되풀이하지 않는다.
    CHECK(result.diagnostics.Size() == 1);
    CHECK(RecordPosition(output, FixedId(LevelId)) < output.records.Size());

    // 만들 때 여는 의존이 실패하면 진단이 그 의존을 가리킨다.
    scene.generator.buildError = ErrorCode::None;
    scene.run.project.files.Remove("Leaf.rasset");
    CookRunOutput lost(env.allocator);
    CookRunResult lostResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.run.Request(lost), lostResult));
    bool named = false;
    for (const CookDiagnostic& diagnostic : lostResult.diagnostics) {
        named = named || (diagnostic.asset == derived && diagnostic.related == FixedId(LeafId));
    }

    CHECK(named && scene.run.set.Count() == 0);
}

// 풀리지 않은 선언은 쿠킹하는 에셋에서만 오류다.
TEST(CookDerived_TargetDiagnostics) {
    constexpr uint64 SourceId = 1;
    constexpr uint64 NeverSourceId = 2;
    constexpr uint64 MissingSourceId = 3;
    constexpr uint64 GoodId = 10;
    constexpr uint64 ProblemId = 11;
    constexpr uint64 MissingDeclarerId = 12;
    constexpr uint64 NeverDeclarerId = 13;
    constexpr uint64 UnusedId = 14;
    AssetEnv env;
    REQUIRE(env.Ready());
    const String good = DerivedTestTagValue(env.allocator, SourceId, "1");
    const String rejected = DerivedTestTagValue(env.allocator, SourceId, "x");
    const String missing = DerivedTestTagValue(env.allocator, MissingSourceId, "1");
    const String never = DerivedTestTagValue(env.allocator, NeverSourceId, "1");
    const PackageTagInput goodTags[] = {{DerivedTestTagKey, good.View()}};
    const PackageTagInput problemTags[] = {{DerivedTestTagKey, "broken"},
                                           {DerivedTestTagKey, rejected.View()},
                                           {"DerivedAsset.Other", good.View()},
                                           {DerivedTestTagKey, good.View()}};
    const PackageTagInput missingTags[] = {{DerivedTestTagKey, missing.View()}};
    const PackageTagInput neverTags[] = {{DerivedTestTagKey, never.View()}};
    Node nodes[7];
    nodes[0].file = "Sources/Source.rasset";
    nodes[0].id = SourceId;
    nodes[1].file = "Never/Source.rasset";
    nodes[1].id = NeverSourceId;
    nodes[2].file = "Good/Level.rasset";
    nodes[2].id = GoodId;
    nodes[2].tags = goodTags;
    nodes[3].file = "Problem/Level.rasset";
    nodes[3].id = ProblemId;
    nodes[3].tags = problemTags;
    nodes[4].file = "Missing/Level.rasset";
    nodes[4].id = MissingDeclarerId;
    nodes[4].tags = missingTags;
    nodes[5].file = "NeverUser/Level.rasset";
    nodes[5].id = NeverDeclarerId;
    nodes[5].tags = neverTags;
    nodes[6].file = "Unused/Level.rasset";
    nodes[6].id = UnusedId;
    nodes[6].tags = problemTags;
    CookScene scene(env);
    REQUIRE(scene.Build(nodes));
    DerivedTestGenerator generator;
    DerivedAssetGeneratorTable generators(env.allocator);
    REQUIRE(generators.Add(generator) && ResolveDerivedAssets(scene.index, generators, {}));
    REQUIRE(cook_test::Push(scene.settings.neverCook, "/Game/Never/"));

    const AssetId derived = DerivedTestId(SourceId, "1");
    auto compute = [&](StringView directory, CookTargetSet& targets) noexcept {
        scene.settings.alwaysCook.Clear();
        return cook_test::Push(scene.settings.alwaysCook, directory) &&
               ComputeCookTargets(env.allocator, scene.Request(), targets).IsOk();
    };
    CookTargetSet targets(env.allocator);
    REQUIRE(compute("/Game/Good/", targets));
    CHECK(targets.diagnostics.IsEmpty() && targets.targets.Size() == 3);
    CHECK(TargetsContain(targets, derived) && TargetsContain(targets, FixedId(SourceId)));

    REQUIRE(compute("/Game/Problem/", targets));
    CHECK(targets.diagnostics.Size() == 3 && targets.targets.Size() == 3);
    CHECK(HasDiagnostic(targets.diagnostics, AssetDiagnosticCode::CorruptPackage,
                        FixedId(ProblemId), AssetId{}));
    CHECK(HasDiagnostic(targets.diagnostics, AssetDiagnosticCode::CorruptPackage,
                        FixedId(ProblemId), DerivedTestId(SourceId, "x")));
    CHECK(HasDiagnostic(targets.diagnostics, AssetDiagnosticCode::UnsupportedVersion,
                        FixedId(ProblemId),
                        DerivedAssetId({"Other", FixedId(SourceId), "1"}).Value()));

    REQUIRE(compute("/Game/Missing/", targets));
    CHECK(targets.diagnostics.Size() == 1);
    CHECK(HasDiagnostic(targets.diagnostics, AssetDiagnosticCode::MissingDependency,
                        DerivedTestId(MissingSourceId, "1"), FixedId(MissingSourceId)));
    REQUIRE(compute("/Game/NeverUser/", targets));
    CHECK(targets.diagnostics.Size() == 1);
    CHECK(HasDiagnostic(targets.diagnostics, AssetDiagnosticCode::NeverCookReferenced,
                        DerivedTestId(NeverSourceId, "1"), FixedId(NeverSourceId)));

    // 디스크 에셋이 파생 id를 쓰면 선언한 에셋의 오류다.
    REQUIRE(AddTaggedAsset(env.allocator, *env.source, scene.files, "Taken.rasset", derived, {}));
    REQUIRE(scene.index.Rebuild(scene.files, PackageReadOptions{}));
    REQUIRE(ResolveDerivedAssets(scene.index, generators, {}));
    REQUIRE(compute("/Game/Good/", targets));
    CHECK(targets.diagnostics.Size() == 1);
    CHECK(HasDiagnostic(targets.diagnostics, AssetDiagnosticCode::DuplicateAssetId, FixedId(GoodId),
                        derived));
}

// 에디터 소스는 경로가 없는 파생 에셋을 id로 받는다. 게임 쿠킹은 받지 않는다.
TEST(CookDerived_SourceAssetRoots) {
    constexpr uint64 SourceId = 1;
    AssetEnv env;
    REQUIRE(env.Ready());
    Node nodes[1];
    nodes[0].file = "Source.rasset";
    nodes[0].id = SourceId;
    CookScene scene(env);
    REQUIRE(scene.Build(nodes));
    DerivedTestGenerator generator;
    DerivedAssetGeneratorTable generators(env.allocator);
    const DerivedAssetRecipeView extra[] = {{DerivedTestName, FixedId(SourceId), "1"}};
    REQUIRE(generators.Add(generator) && ResolveDerivedAssets(scene.index, generators, extra));

    const AssetId derived = DerivedTestId(SourceId, "1");
    const AssetId roots[] = {derived};
    CookTargetRequest request = scene.Request();
    request.mode = CookTargetMode::EditorSource;
    request.assets = roots;
    CookTargetSet targets(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, targets));
    CHECK(targets.diagnostics.IsEmpty() && targets.targets.Size() == 2);
    CHECK(TargetsContain(targets, derived) && TargetsContain(targets, FixedId(SourceId)));

    const AssetId unknown[] = {FixedId(NowhereId)};
    request.assets = unknown;
    REQUIRE(ComputeCookTargets(env.allocator, request, targets));
    CHECK(targets.diagnostics.Size() == 1 && targets.targets.IsEmpty());
    CHECK(HasDiagnostic(targets.diagnostics, AssetDiagnosticCode::MissingDependency,
                        FixedId(NowhereId), AssetId{}));

    request.assets = {};
    CHECK(ComputeCookTargets(env.allocator, request, targets).Error() ==
          ErrorCode::InvalidArgument);
    request.mode = CookTargetMode::Game;
    request.assets = roots;
    CHECK(ComputeCookTargets(env.allocator, request, targets).Error() ==
          ErrorCode::InvalidArgument);
}

// 산출물 단계도 파생 에셋의 패키지를 연다(머티리얼 셰이더 묶음을 다시 만드는 hook과 같은 길).
class DerivedOpeningStage final : public CookArtifactStage {
public:
    CookArtifactKind Kind() const noexcept override {
        return CookArtifactKind::ShaderLibrary;
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xDE22, 1}, Guid{0xDE22, 2}};
    }

    Result<void> Run(const CookArtifactRequest& request, CookArtifactSink&) noexcept override {
        opened = request.editorPackages->Open(asset).IsOk();
        return request.editorPackages->CloseOpened({});
    }

    AssetId asset{};
    bool opened = false;
};

TEST(CookDerived_ArtifactStageOpensDerived) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedProjectScene scene(env, "cook-derived-stage");
    REQUIRE(scene.ready);
    // 산출물 단계는 그래픽 backend와 그 셰이더 형식이 있는 프로필에서만 돈다.
    TargetProfile& profile = scene.project.profile;
    String backend(env.allocator);
    String key(env.allocator);
    ShaderFormatList list(env.allocator);
    REQUIRE(backend.TryAssign("D3D12"));
    REQUIRE(key.TryAssign("D3D12"));
    REQUIRE(list.formats.TryEmplaceBack(env.allocator));
    REQUIRE(list.formats[0].TryAssign("D3D12_SM6"));
    REQUIRE(profile.graphicsBackends.TryPushBack(Move(backend)));
    REQUIRE(profile.shaderFormats.Insert(Move(key), Move(list)));
    DerivedOpeningStage stage;
    stage.asset = DerivedTestId(LeafId, "1");
    CookArtifactStageTable stages;
    REQUIRE(stages.Register(stage));
    // 두 번째는 파생 에셋을 재사용한다(쿠킹이 열지 않은 패키지를 단계가 연다).
    for (const uint64 reused : {uint64{0}, uint64{3}}) {
        stage.opened = false;
        CookProjectRequest request = scene.project.Request();
        request.processors = &scene.table;
        request.stages = &stages;
        CookProjectResult result(env.allocator);
        REQUIRE(CookProject(env.allocator, request, result));
        CHECK(result.published && result.reused == reused && stage.opened);
    }

    CHECK(scene.project.set.Count() == 0);
    CHECK(scene.project.set.SetDerivedGenerators(nullptr) == nullptr);
}

// id 뿌리도 경로 뿌리처럼 같은 경로 파일이 둘이면 고르지 않는다.
TEST(CookDerived_IdRootRejectsDuplicatePath) {
    AssetEnv env;
    REQUIRE(env.Ready());
    constexpr uint64 UpperId = 2840;
    constexpr uint64 LowerId = 2841;
    const Node nodes[] = {{"Case/P.rasset", UpperId}, {"Case/p.RASSET", LowerId}};
    CookScene scene(env);
    REQUIRE(scene.Build(nodes));
    const AssetId roots[] = {FixedId(UpperId)};
    CookTargetRequest request = scene.Request();
    request.mode = CookTargetMode::EditorSource;
    request.assets = roots;
    CookTargetSet targets(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, targets));
    CHECK(targets.targets.IsEmpty() && targets.diagnostics.Size() == 1);
    CHECK(HasDiagnostic(targets.diagnostics, AssetDiagnosticCode::DuplicatePath, FixedId(UpperId),
                        AssetId{}));
}

} // namespace cook_derived_asset_tests_file
