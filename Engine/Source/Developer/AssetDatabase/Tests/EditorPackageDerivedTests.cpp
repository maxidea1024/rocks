#include "DerivedTestGenerator.h"

#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>

// 패키지 집합의 파생 에셋 시험이다(Docs/Design/AssetSystem 24.6절): 만들어 열기와 같은 byte, 실패한
// 만들기 뒤의 집합, 저장·복제·복사의 거부, 파생 에셋을 의존으로 갖는 디스크 패키지의 거부.
using namespace rocks;
namespace editor_package_derived_tests_file {

using namespace rocks::editor_set_test;

namespace {

constexpr uint64 LevelId = 2830;
constexpr uint64 BadLevelId = 2831;
constexpr uint64 CopyId = 2832;
constexpr int32 LeafValue = 5;
constexpr uint64 MaxOpenAttempts = 4096;

// 저장 장면(Base·Derived·Hero·Villain·Leaf)에 Leaf·Base·없는 에셋으로 만든 파생 에셋을 선언한
// 레벨을 더하고 색인을 푼 장면이다. 집합에 생성기를 건다.
struct DerivedPackageScene {
    explicit DerivedPackageScene(AssetEnv& owner) noexcept
        : env(owner), sources(owner.allocator), sourcesReady(MakeSources(owner, sources)),
          save(owner, sources), generators(owner.allocator) {
        const String leaf = DerivedTestTagValue(env.allocator, LeafId, "1");
        const String base = DerivedTestTagValue(env.allocator, BaseId, "1");
        const String nowhere = DerivedTestTagValue(env.allocator, NowhereId, "1");
        const PackageTagInput tags[] = {{DerivedTestTagKey, leaf.View()},
                                        {DerivedTestTagKey, base.View()},
                                        {DerivedTestTagKey, nowhere.View()}};
        ready = sourcesReady && save.ready && generators.Add(generator) &&
                AddTaggedAsset(env.allocator, *env.source, save.project.files, "Level.rasset",
                               FixedId(LevelId), tags) &&
                Resolve();
        CHECK(save.set.SetDerivedGenerators(&generators) == nullptr);
    }

    bool Resolve() noexcept {
        return save.project.Rebuild() &&
               ResolveDerivedAssets(save.project.index, generators, {}).IsOk();
    }

    AssetEnv& env;
    Sources sources;
    bool sourcesReady = false;
    SaveScene save;
    DerivedTestGenerator generator;
    DerivedAssetGeneratorTable generators;
    bool ready = false;
};

// 열기가 이 진단으로 실패하고 열린 패키지가 count개 그대로인지 본다.
void CheckOpenFails(Allocator& allocator, EditorPackageSet& set, AssetId id,
                    AssetDiagnosticCode code, ErrorCode error, AssetId asset,
                    AssetId related) noexcept {
    const usize count = set.Count();
    Array<EditorWarning> warnings(allocator);
    AssetDiagnostic failure;
    auto opened = set.Open(id, &warnings, &failure);
    REQUIRE(!opened);
    CHECK(opened.Error() == error);
    CHECK(failure.code == code && failure.error == error);
    CHECK(failure.asset == asset && failure.related == related);
    CHECK(set.Count() == count && set.Find(id) == nullptr && warnings.IsEmpty());
}

} // namespace

// 생성기가 만든 패키지가 원본과 함께 열린다. 닫고 다시 만들어도 같은 byte다.
TEST(EditorPackageDerived_BuildsSameBytes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.save.set;
    const AssetId id = DerivedTestId(LeafId, "1");
    Array<uint8> first(env.allocator);
    for (const bool again : {false, true}) {
        // 원본을 고친 값도 메모리의 것을 쓴다.
        auto leaf = set.Open(FixedId(LeafId));
        REQUIRE(leaf);
        TestAsset* source = AssetOf(set, leaf.Value());
        REQUIRE(source != nullptr);
        source->value = LeafValue;

        Array<EditorWarning> warnings(env.allocator);
        AssetDiagnostic failure;
        auto opened = set.Open(id, &warnings, &failure);
        REQUIRE(opened);
        CHECK(warnings.IsEmpty() && failure.code == AssetDiagnosticCode::None);
        CHECK(set.Count() == 2 && scene.generator.builds == (again ? 2u : 1u));
        auto same = set.Open(id);
        REQUIRE(same);
        CHECK(same.Value() == opened.Value() && scene.generator.builds == (again ? 2u : 1u));

        const EditorPackageInfo* info = set.Find(id);
        REQUIRE(info != nullptr);
        CHECK(info->derived && !info->dirty && !info->unsaved && info->fileName.View().IsEmpty());
        const TestAsset* asset = AssetOf(set, opened.Value());
        REQUIRE(asset != nullptr);
        CHECK(asset->value == LeafValue + 1);
        CHECK(asset->hard.Handle() == RepresentativeOf(set, LeafId));

        const Array<uint8> bytes =
            Write(env.allocator, set.Registry(), opened.Value(), EditorOptions());
        REQUIRE(!bytes.IsEmpty());
        if (again) {
            CHECK(SameBytes(bytes.View(), first.View()));
        } else {
            REQUIRE(first.TryAppend(bytes.View()));
        }

        REQUIRE(set.CloseOpened({}));
        CHECK(set.Count() == 0);
    }
}

// 저장할 것이 없는 패키지다. 파일에 닿는 일은 모두 거부하고 바깥 변경도 없다.
TEST(EditorPackageDerived_NeverTouchesFiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.save.set;
    MemoryFileSystem& files = scene.save.project.files;
    const AssetId id = DerivedTestId(LeafId, "1");
    REQUIRE(set.Open(id));
    const usize nodes = files.NodeCount();

    REQUIRE(set.MarkDirty(id));
    CHECK(!set.Find(id)->dirty);
    REQUIRE(set.SetDirty(id, true));
    CHECK(!set.Find(id)->dirty);
    auto check = set.CheckFile(id);
    REQUIRE(check);
    CHECK(check.Value() == EditorFileCheck::Same);
    CHECK(set.MarkMissing(id).Error() == ErrorCode::InvalidArgument);

    AssetDiagnostic failure;
    CHECK(set.Save(id, scene.save.lock, EditorSaveOptions{}, nullptr, &failure).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(failure.asset == id);
    auto target = ParseLogicalPath(env.allocator, "/Game/Copy");
    REQUIRE(target);
    CHECK(set.Duplicate(id, target.Value(), FixedId(CopyId), scene.save.lock).Error() ==
          ErrorCode::PermissionDenied);
    String copyPath(env.allocator);
    REQUIRE(copyPath.TryAssign(scene.save.project.layout.SavedDirectory()));
    REQUIRE(copyPath.TryAppend("/Autosaves/Game/Copy.rasset"));
    CHECK(set.WriteCopy(id, copyPath.View()).Error() == ErrorCode::PermissionDenied);
    CHECK(files.NodeCount() == nodes);

    // 만든 것을 닫은 뒤 사본에서 여는 것도 거부한다.
    REQUIRE(set.CloseOpened({}));
    CHECK(set.OpenFromCopy(id, copyPath.View(), target.Value(), nullptr).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(set.Count() == 0);
}

// 만들기가 실패하면 원본, 생성기가 연 것까지 이번에 연 패키지를 모두 닫는다. 먼저 열려 있던 것은
// 남는다.
TEST(EditorPackageDerived_FailedBuildLeavesSet) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.save.set;
    const AssetId id = DerivedTestId(LeafId, "1");
    REQUIRE(set.Open(FixedId(DerivedId)));
    scene.generator.openInBuild = FixedId(HeroId);
    scene.generator.buildError = ErrorCode::Unsupported;
    CheckOpenFails(env.allocator, set, id, AssetDiagnosticCode::None, ErrorCode::Unsupported, id,
                   AssetId{});
    CHECK(scene.generator.builds == 1 && set.Count() == 1);
    CHECK(set.Find(FixedId(LeafId)) == nullptr && set.Find(FixedId(HeroId)) == nullptr &&
          set.Find(FixedId(BaseId)) == nullptr);
    CHECK(set.Find(FixedId(DerivedId)) != nullptr);

    // 원본을 먼저 열어 두었으면 원본은 남는다.
    REQUIRE(set.Open(FixedId(LeafId)));
    CheckOpenFails(env.allocator, set, id, AssetDiagnosticCode::None, ErrorCode::Unsupported, id,
                   AssetId{});
    CHECK(set.Find(FixedId(LeafId)) != nullptr);

    scene.generator.buildError = ErrorCode::None;
    REQUIRE(set.Open(id));
    CHECK(set.Find(FixedId(HeroId)) != nullptr);
}

// 열지 못하는 까닭마다의 진단이다.
TEST(EditorPackageDerived_OpenErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.save.set;
    const AssetId id = DerivedTestId(LeafId, "1");
    const AssetId wrongSource = DerivedTestId(BaseId, "1");
    const AssetId noSource = DerivedTestId(NowhereId, "1");
    CheckOpenFails(env.allocator, set, noSource, AssetDiagnosticCode::MissingDependency,
                   ErrorCode::NotFound, FixedId(NowhereId), noSource);
    CHECK(scene.generator.builds == 0);
    CheckOpenFails(env.allocator, set, wrongSource, AssetDiagnosticCode::None,
                   ErrorCode::TypeMismatch, wrongSource, AssetId{});
    CHECK(scene.generator.builds == 1);

    const DerivedAssetGeneratorTable empty(env.allocator);
    CHECK(set.SetDerivedGenerators(&empty) == &scene.generators);
    CheckOpenFails(env.allocator, set, id, AssetDiagnosticCode::UnsupportedVersion,
                   ErrorCode::NotFound, id, AssetId{});
    CHECK(set.SetDerivedGenerators(nullptr) == &empty);
    CheckOpenFails(env.allocator, set, id, AssetDiagnosticCode::None, ErrorCode::PermissionDenied,
                   id, AssetId{});
}

// 참조만 하는 열기는 원본도 생성기도 부르지 않고 빈 대표 에셋을 준다. 뒤의 Open이 같은 패키지를
// 채운다. 채우지 못하면 그 패키지만 빈 채로 남고, 다시 열 수 있다.
TEST(EditorPackageDerived_ReferenceOpensShell) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.save.set;
    const AssetId id = DerivedTestId(LeafId, "1");
    auto shell = set.OpenForReference(id);
    REQUIRE(shell);
    CHECK(set.Count() == 1 && scene.generator.builds == 0);
    const EditorPackageInfo* info = set.Find(id);
    REQUIRE(info != nullptr);
    CHECK(info->unfilled && info->derived && !info->dirty && !info->unsaved);
    auto asset = set.Registry().FindChild(set.Access(), shell.Value(), "");
    REQUIRE(asset);
    CHECK(AssetOf(set, shell.Value()) != nullptr);
    auto same = set.OpenForReference(id);
    CHECK(same && same.Value() == shell.Value() && set.Count() == 1);

    // 생성기가 연 것과 원본은 닫히고 참조하던 패키지는 남는다.
    scene.generator.openInBuild = FixedId(HeroId);
    scene.generator.buildError = ErrorCode::Unsupported;
    AssetDiagnostic failure;
    auto refused = set.Open(id, nullptr, &failure);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported && failure.asset == id);
    CHECK(scene.generator.builds == 1 && set.Count() == 1);
    REQUIRE(set.Find(id) != nullptr);
    CHECK(set.Find(id)->unfilled && set.Find(id)->package == shell.Value());

    scene.generator.openInBuild = AssetId{};
    scene.generator.buildError = ErrorCode::None;
    auto filled = set.Open(id);
    REQUIRE(filled);
    CHECK(filled.Value() == shell.Value() && scene.generator.builds == 2 && set.Count() == 2);
    CHECK(!set.Find(id)->unfilled);
    auto representative = set.Registry().FindChild(set.Access(), filled.Value(), "");
    CHECK(representative && representative.Value() == asset.Value());
    const TestAsset* value = AssetOf(set, filled.Value());
    REQUIRE(value != nullptr);
    CHECK(value->hard.Handle() == RepresentativeOf(set, LeafId));
    auto again = set.OpenForReference(id);
    CHECK(again && again.Value() == shell.Value() && scene.generator.builds == 2);
    REQUIRE(set.CloseOpened({}));

    // 디스크 에셋은 Open과 같다.
    auto leaf = set.OpenForReference(FixedId(LeafId));
    REQUIRE(leaf);
    CHECK(!set.Find(FixedId(LeafId))->unfilled && !set.Find(FixedId(LeafId))->derived);
    REQUIRE(set.CloseOpened({}));
}

// 참조만 하는 열기의 오류다. 원본이 없는 것은 채울 때에야 드러난다.
TEST(EditorPackageDerived_ReferenceErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.save.set;
    const AssetId noSource = DerivedTestId(NowhereId, "1");
    REQUIRE(set.OpenForReference(noSource));
    AssetDiagnostic failure;
    CHECK(set.Open(noSource, nullptr, &failure).Error() == ErrorCode::NotFound);
    CHECK(failure.code == AssetDiagnosticCode::MissingDependency &&
          failure.asset == FixedId(NowhereId) && failure.related == noSource);
    CHECK(set.Count() == 1 && set.Find(noSource)->unfilled);
    REQUIRE(set.CloseOpened({}));

    const AssetId id = DerivedTestId(LeafId, "1");
    CHECK(set.OpenForReference(AssetId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(set.OpenForReference(FixedId(NowhereId)).Error() == ErrorCode::NotFound);
    const DerivedAssetGeneratorTable empty(env.allocator);
    (void)set.SetDerivedGenerators(&empty);
    CHECK(set.OpenForReference(id, nullptr, &failure).Error() == ErrorCode::NotFound);
    CHECK(failure.code == AssetDiagnosticCode::UnsupportedVersion && failure.asset == id);
    (void)set.SetDerivedGenerators(nullptr);
    CHECK(set.OpenForReference(id, nullptr, &failure).Error() == ErrorCode::PermissionDenied);
    CHECK(failure.asset == id && set.Count() == 0);
}

// 생성기가 원본을 의존으로 내지 않아도 원본을 열어 준다.
TEST(EditorPackageDerived_OpensUndeclaredSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    scene.generator.contentOnly = true;
    ++scene.generator.version;
    REQUIRE(scene.ready && scene.Resolve());
    EditorPackageSet& set = scene.save.set;
    const AssetId id = DerivedTestId(LeafId, "1");
    auto entry = scene.save.project.index.FindById(id);
    REQUIRE(entry);
    CHECK(entry.Value()->dependencies.IsEmpty());
    REQUIRE(set.Open(id));
    CHECK(set.Count() == 2 && set.Find(FixedId(LeafId)) != nullptr);
    CHECK(scene.generator.builds == 1);
}

// 디스크 패키지는 파생 에셋을 의존으로 갖지 못한다. 저장은 거부하고, 다른 도구가 그런 파일을
// 만들었으면 그 참조를 뺀다.
TEST(EditorPackageDerived_DiskPackagesCannotDepend) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.save.set;
    MemoryFileSystem& files = scene.save.project.files;
    const AssetId id = DerivedTestId(LeafId, "1");
    {
        auto derived = set.Open(id);
        auto level = set.Open(FixedId(LevelId));
        REQUIRE(derived && level);
        auto target = set.Registry().FindChild(set.Access(), derived.Value(), "");
        auto owner = set.Registry().FindChild(set.Access(), level.Value(), "");
        REQUIRE(target && owner);
        TestAsset* asset = AssetOf(set, level.Value());
        REQUIRE(asset != nullptr);
        REQUIRE(
            set.Registry().SetReference(set.Access(), owner.Value(), asset->hard, target.Value()));
        REQUIRE(set.MarkDirty(FixedId(LevelId)));
        Array<uint8> before(env.allocator);
        REQUIRE(before.TryAppend(files.Bytes("Level.rasset")));
        AssetDiagnostic failure;
        CHECK(set.Save(FixedId(LevelId), scene.save.lock, EditorSaveOptions{}, nullptr, &failure)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(failure.asset == FixedId(LevelId) && failure.related == id);
        CHECK(SameBytes(files.Bytes("Level.rasset"), before.View()) && !HasTemporary(files));
        CHECK(set.Find(FixedId(LevelId))->dirty);
        REQUIRE(set.CloseOpened({}));
    }

    auto package = NewPackage(*env.target, env.target->OwnerAccess(), id, PackageKind::Editor);
    REQUIRE(package);
    const ObjectHandle target =
        Make<TestAsset>(*env.target, IdOf<TestAsset>(), package.Value().Handle(), "");
    REQUIRE(!target.IsNull());
    REQUIRE(AddTaggedAsset(env.allocator, *env.target, files, "BadLevel.rasset",
                           FixedId(BadLevelId), {}, target));
    REQUIRE(scene.Resolve());
    const uint32 builds = scene.generator.builds;
    Array<EditorWarning> warnings(env.allocator);
    auto opened = set.Open(FixedId(BadLevelId), &warnings);
    REQUIRE(opened);
    CHECK(set.Count() == 1 && scene.generator.builds == builds);
    REQUIRE(!warnings.IsEmpty());
    CHECK(warnings[0].kind == EditorWarningKind::ExcludedDependency);
    CHECK(warnings[0].diagnostic.code == AssetDiagnosticCode::CorruptPackage &&
          warnings[0].diagnostic.asset == id);
    const TestAsset* asset = AssetOf(set, opened.Value());
    REQUIRE(asset != nullptr);
    CHECK(asset->hard.Handle().IsNull());
}

// 할당이 어디서 실패해도 집합은 앞의 상태로 돌아간다.
TEST(EditorPackageDerived_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedPackageScene scene(env);
    REQUIRE(scene.ready);
    TaggedFailAllocator failing(env.allocator);
    EditorPackageSet set(failing, scene.save.Config(env));
    REQUIRE(set.Initialize());
    (void)set.SetDerivedGenerators(&scene.generators);
    const AssetId id = DerivedTestId(LeafId, "1");
    bool opened = false;
    for (uint64 attempt = 1; attempt < MaxOpenAttempts && !opened; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto result = set.Open(id);
        const bool failed = failing.Failed();
        const bool swallowed = failing.FailedTag() == GcReferenceTableTag;
        failing.DisableFailure();
        opened = result.IsOk() && !failed;
        CHECK(result.IsOk() == (!failed || swallowed));
        CHECK(result.IsOk() || result.Error() == ErrorCode::OutOfMemory);
        CHECK(set.Count() == (result.IsOk() ? 2u : 0u));
        REQUIRE(set.CloseOpened({}));
    }

    CHECK(opened);
    // 참조만 한 패키지를 채우다 실패하면 그 패키지는 빈 채로 남는다.
    bool filled = false;
    for (uint64 attempt = 1; attempt < MaxOpenAttempts && !filled; ++attempt) {
        failing.FailOnAttempt(attempt);
        const bool shell = set.OpenForReference(id).IsOk();
        const bool result = shell && set.Open(id).IsOk();
        const bool failed = failing.Failed();
        const bool swallowed = failing.FailedTag() == GcReferenceTableTag;
        failing.DisableFailure();
        filled = result && !failed;
        CHECK(result == (!failed || swallowed));
        CHECK(set.Count() == (result ? 2u : shell ? 1u : 0u));
        CHECK(!shell || set.Find(id)->unfilled != result);
        REQUIRE(set.CloseOpened({}));
    }

    CHECK(filled);
}

} // namespace editor_package_derived_tests_file
