#include "AssetIndexCompare.h"
#include "DerivedTestGenerator.h"

#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 색인의 파생 에셋 시험이다(Docs/Design/AssetSystem 23.4절): 가상 항목의 내용, 조회마다 나오고 안
// 나옴, 다시 읽기와 세대, 문제 넷, 저장하지 않은 레시피, 복사, 할당 실패.
using namespace rocks;
namespace asset_index_derived_tests_file {

using namespace rocks::editor_set_test;

namespace {

constexpr uint64 FirstLevelId = 2830;
constexpr uint64 SecondLevelId = 2831;
constexpr uint64 MaxResolveAttempts = 512;
constexpr usize PathBytes = 128;

// Leaf와 Base, 그리고 Leaf로 만든 파생 에셋을 선언한 두 레벨(First는 1과 2, Second는 1)이 있는
// 색인이다.
struct DerivedIndexScene {
    explicit DerivedIndexScene(AssetEnv& owner) noexcept
        : env(owner), sources(owner.allocator), project(owner.allocator),
          generators(owner.allocator), one(DerivedTestTagValue(owner.allocator, LeafId, "1")),
          two(DerivedTestTagValue(owner.allocator, LeafId, "2")) {
        const PackageTagInput first[] = {{DerivedTestTagKey, two.View()},
                                         {DerivedTestTagKey, one.View()}};
        const PackageTagInput second[] = {{DerivedTestTagKey, one.View()}};
        ready = MakeSources(env, sources) && project.ready && project.files.Ready() &&
                project.files.AddFile("Leaf.rasset", sources.leaf.View()) &&
                project.files.AddFile("Base.rasset", sources.base.View()) &&
                AddLevel("First.rasset", FixedId(FirstLevelId), first) &&
                AddLevel("Second.rasset", FixedId(SecondLevelId), second) && project.Rebuild() &&
                generators.Add(generator);
    }

    bool AddLevel(StringView file, AssetId id, Span<const PackageTagInput> tags) noexcept {
        return AddTaggedAsset(env.allocator, *env.source, project.files, file, id, tags);
    }

    bool Resolve(Span<const DerivedAssetRecipeView> extra = {}) noexcept {
        return ResolveDerivedAssets(project.index, generators, extra).IsOk();
    }

    AssetEnv& env;
    Sources sources;
    Project project;
    DerivedTestGenerator generator;
    DerivedAssetGeneratorTable generators;
    String one;
    String two;
    bool ready = false;
};

const AssetIndexEntry* FoundEntry(const AssetIndex& index, AssetId id) noexcept {
    auto found = index.FindById(id);
    return found ? found.Value() : nullptr;
}

bool ContainsEntry(const Array<const AssetIndexEntry*>& entries, AssetId id) noexcept {
    for (const AssetIndexEntry* entry : entries) {
        if (entry->id == id) {
            return true;
        }
    }

    return false;
}

// 두 색인의 가상 항목과 간선이 같은가다.
void CheckSameDerived(const AssetIndex& left, const AssetIndex& right) noexcept {
    CHECK(left.DerivedCount() == right.DerivedCount());
    CHECK(left.DerivedRevision() == right.DerivedRevision());
    for (const StringView value : {StringView("1"), StringView("2")}) {
        const AssetId id = DerivedTestId(LeafId, value);
        const AssetIndexEntry* a = FoundEntry(left, id);
        const AssetIndexEntry* b = FoundEntry(right, id);
        REQUIRE((a == nullptr) == (b == nullptr));
        if (a == nullptr) {
            continue;
        }

        CHECK(a != b && a->derived && b->derived && asset_database_test::SameEntry(*a, *b));
        REQUIRE(left.FindDerivedRecipe(id) != nullptr && right.FindDerivedRecipe(id) != nullptr);
        CHECK(left.FindDerivedRecipe(id)->value.View() ==
              right.FindDerivedRecipe(id)->value.View());
    }

    for (const uint64 level : {FirstLevelId, SecondLevelId}) {
        const Span<const DerivedAssetEdge> a = left.DerivedAssetsOf(FixedId(level));
        const Span<const DerivedAssetEdge> b = right.DerivedAssetsOf(FixedId(level));
        REQUIRE(a.Size() == b.Size());
        for (usize at = 0; at < a.Size(); ++at) {
            CHECK(a[at].declarer == b[at].declarer && a[at].derived == b[at].derived);
            CHECK(a[at].problem == b[at].problem && a[at].tag.View() == b[at].tag.View());
        }
    }
}

} // namespace

// 같은 레시피를 선언한 레벨이 여럿이어도 항목은 하나다. 항목은 생성기의 설명을 정리한 것이다.
TEST(AssetIndexDerived_BuildsEntriesAndEdges) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready);
    const AssetIndex& index = scene.project.index;
    CHECK(index.DerivedCount() == 0 && index.DerivedAssetsOf(FixedId(FirstLevelId)).IsEmpty());
    REQUIRE(scene.Resolve());
    CHECK(index.DerivedCount() == 2);

    const AssetId one = DerivedTestId(LeafId, "1");
    const AssetId two = DerivedTestId(LeafId, "2");
    const Span<const DerivedAssetEdge> first = index.DerivedAssetsOf(FixedId(FirstLevelId));
    REQUIRE(first.Size() == 2);
    CHECK(GuidLess(first[0].derived.value, first[1].derived.value));
    for (const DerivedAssetEdge& edge : first) {
        CHECK(edge.declarer == FixedId(FirstLevelId));
        CHECK(edge.derived == one || edge.derived == two);
        CHECK(edge.problem == DerivedAssetProblem::None && edge.tag.View().IsEmpty());
    }

    const Span<const DerivedAssetEdge> second = index.DerivedAssetsOf(FixedId(SecondLevelId));
    REQUIRE(second.Size() == 1);
    CHECK(second[0].derived == one);
    CHECK(index.DerivedAssetsOf(FixedId(LeafId)).IsEmpty());

    const AssetIndexEntry* entry = FoundEntry(index, one);
    REQUIRE(entry != nullptr);
    CHECK(entry->derived && entry->id == one && entry->type == IdOf<TestAsset>());
    CHECK(entry->fileName.View().IsEmpty() && entry->fileBytes == 0 && entry->hasContentHash);
    StringBuilder<PathBytes> path(env.allocator);
    REQUIRE(path.TryAppendFormat("/Derived/TestCombination/{}", one));
    CHECK(entry->path.View() == path.View());
    REQUIRE(entry->exportTypes.Size() == 1);
    CHECK(entry->exportTypes[0] == IdOf<TestAsset>());
    // 생성기는 Build를 두 번 적었다.
    REQUIRE(entry->dependencies.Size() == 2);
    CHECK(entry->dependencies[0].asset == FixedId(LeafId) &&
          entry->dependencies[1].asset == FixedId(LeafId));
    CHECK(static_cast<uint32>(entry->dependencies[0].kind) <
          static_cast<uint32>(entry->dependencies[1].kind));
    REQUIRE(entry->tags.Size() == 1);
    CHECK(entry->tags[0].key.View() == DerivedTestKindKey &&
          entry->tags[0].value.View() == DerivedTestKindValue);

    const DerivedAssetRecipe* recipe = index.FindDerivedRecipe(one);
    REQUIRE(recipe != nullptr);
    CHECK(recipe->generator.View() == DerivedTestName && recipe->source == FixedId(LeafId) &&
          recipe->value.View() == "1");
    CHECK(index.FindDerivedRecipe(FixedId(LeafId)) == nullptr);
    CHECK(!(entry->contentHash == FoundEntry(index, two)->contentHash));
}

// 파일을 다루는 조회에는 가상 항목이 나오지 않고, 해시는 파일 없이 나온다.
TEST(AssetIndexDerived_StaysOutOfFileQueries) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready);
    AssetIndex& index = scene.project.index;
    const AssetIndexCacheKey cacheKey{};
    Array<uint8> cacheBefore(env.allocator);
    REQUIRE(EncodeAssetIndexCache(index, cacheKey, cacheBefore));
    const usize count = index.Count();
    const uint64 revision = index.Revision();
    REQUIRE(scene.Resolve());
    CHECK(index.Count() == count && index.Revision() == revision);

    const AssetId one = DerivedTestId(LeafId, "1");
    for (usize at = 0; at < index.Count(); ++at) {
        CHECK(!index.At(at).derived);
    }

    Array<const AssetIndexEntry*> found(env.allocator);
    REQUIRE(index.ListUnder(StringView(), true, found));
    CHECK(found.Size() == count && !ContainsEntry(found, one));
    found.Clear();
    REQUIRE(index.ListByType(IdOf<TestAsset>(), &env.types, found));
    CHECK(!found.IsEmpty() && !ContainsEntry(found, one));
    found.Clear();
    REQUIRE(index.FindByTag(DerivedTestKindKey, DerivedTestKindValue, found));
    CHECK(found.IsEmpty());
    REQUIRE(index.Referencers(FixedId(LeafId), AllDependencyKinds, found));
    CHECK(found.IsEmpty());
    REQUIRE(index.Referencers(one, AllDependencyKinds, found));
    CHECK(found.IsEmpty());
    REQUIRE(index.Orphans(found));
    CHECK(found.IsEmpty());
    Array<AssetIndexDiagnostic> verified(env.allocator);
    REQUIRE(index.Verify(&env.types, verified));
    CHECK(verified.IsEmpty());
    Array<uint8> cacheAfter(env.allocator);
    REQUIRE(EncodeAssetIndexCache(index, cacheKey, cacheAfter));
    CHECK(SameBytes(cacheBefore.View(), cacheAfter.View()));

    auto digest = index.ContentDigest(scene.project.files, one);
    REQUIRE(digest);
    CHECK(digest.Value() == FoundEntry(index, one)->contentHash);
}

// 다시 읽은 색인에도 남고, 다시 풀 때 내용이 같으면 세대가 그대로다.
TEST(AssetIndexDerived_FollowsRefreshAndGeneratorVersion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready && scene.Resolve());
    AssetIndex& index = scene.project.index;
    const AssetId one = DerivedTestId(LeafId, "1");
    const AssetId two = DerivedTestId(LeafId, "2");
    const uint64 generation = index.DerivedRevision();
    CHECK(generation != 0);
    const ContentHash hash = FoundEntry(index, one)->contentHash;

    REQUIRE(scene.project.Rebuild());
    CHECK(FoundEntry(index, one) != nullptr && index.DerivedRevision() == generation);
    REQUIRE(scene.Resolve());
    CHECK(index.DerivedRevision() == generation);

    // 생성기 판이 바뀌면 id는 같고 해시가 다르다.
    ++scene.generator.version;
    REQUIRE(scene.Resolve());
    CHECK(index.DerivedRevision() == generation + 1);
    REQUIRE(FoundEntry(index, one) != nullptr);
    CHECK(!(FoundEntry(index, one)->contentHash == hash));

    // First가 사라지면 다음에 풀 때 그만 쓰던 2가 빠진다.
    scene.project.files.Remove("First.rasset");
    REQUIRE(
        index.Refresh(scene.project.files, AssetMount::Game, "First.rasset", PackageReadOptions{}));
    CHECK(FoundEntry(index, two) != nullptr);
    REQUIRE(scene.Resolve());
    CHECK(index.DerivedRevision() == generation + 2 && index.DerivedCount() == 1);
    CHECK(FoundEntry(index, two) == nullptr && FoundEntry(index, one) != nullptr);
    CHECK(index.DerivedAssetsOf(FixedId(FirstLevelId)).IsEmpty());
}

// 풀리지 않은 선언은 오류가 아니라 간선의 문제다. 같은 레벨의 다른 선언은 풀린다.
TEST(AssetIndexDerived_KeepsProblemsOnEdges) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready);
    const String taken = DerivedTestTagValue(env.allocator, LeafId, "3");
    const String rejected = DerivedTestTagValue(env.allocator, LeafId, "x");
    const AssetId takenId = DerivedTestId(LeafId, "3");
    struct Declaration {
        uint64 level;
        StringView file;
        PackageTagInput tag;
        DerivedAssetProblem problem;
        ErrorCode checked;
        AssetId derived;
    };
    const Declaration declarations[] = {
        {2840,
         "Broken.rasset",
         {DerivedTestTagKey, "broken"},
         DerivedAssetProblem::InvalidTag,
         ErrorCode::None,
         AssetId{}},
        {2841,
         "Unknown.rasset",
         {"DerivedAsset.Other", scene.one.View()},
         DerivedAssetProblem::UnknownGenerator,
         ErrorCode::NotFound,
         DerivedAssetId({"Other", FixedId(LeafId), "1"}).Value()},
        {2842,
         "Rejected.rasset",
         {DerivedTestTagKey, rejected.View()},
         DerivedAssetProblem::RejectedValue,
         ErrorCode::InvalidArgument,
         DerivedTestId(LeafId, "x")},
        {2843,
         "Collision.rasset",
         {DerivedTestTagKey, taken.View()},
         DerivedAssetProblem::IdCollision,
         ErrorCode::AlreadyExists,
         takenId},
    };
    for (const Declaration& declaration : declarations) {
        const PackageTagInput tags[] = {declaration.tag, {DerivedTestTagKey, scene.one.View()}};
        REQUIRE(scene.AddLevel(declaration.file, FixedId(declaration.level), tags));
    }

    // 파생 id를 쓰는 디스크 에셋이다.
    REQUIRE(scene.AddLevel("Taken.rasset", takenId, {}));
    REQUIRE(scene.project.Rebuild() && scene.Resolve());
    const AssetIndex& index = scene.project.index;
    CHECK(index.DerivedCount() == 2);
    for (const Declaration& declaration : declarations) {
        const Span<const DerivedAssetEdge> edges =
            index.DerivedAssetsOf(FixedId(declaration.level));
        REQUIRE(edges.Size() == 2);
        const DerivedAssetEdge& problem =
            edges[0].problem == DerivedAssetProblem::None ? edges[1] : edges[0];
        const DerivedAssetEdge& good =
            edges[0].problem == DerivedAssetProblem::None ? edges[0] : edges[1];
        CHECK(problem.problem == declaration.problem && problem.derived == declaration.derived);
        StringBuilder<PathBytes> text(env.allocator);
        text << declaration.tag.key << StringView("=") << declaration.tag.value;
        CHECK(problem.tag.View() == text.View());
        CHECK(good.problem == DerivedAssetProblem::None &&
              good.derived == DerivedTestId(LeafId, "1"));
    }

    const AssetIndexEntry* disk = FoundEntry(index, takenId);
    REQUIRE(disk != nullptr);
    CHECK(!disk->derived && index.FindDerivedRecipe(takenId) == nullptr);

    // 하나씩 더할 때는 같은 문제가 오류다. 색인은 그대로다.
    const uint64 revision = index.DerivedRevision();
    auto addError = [&](const DerivedAssetRecipeView& recipe) noexcept {
        return AddDerivedAsset(scene.project.index, scene.generators, recipe).Error();
    };
    CHECK(addError({"Other", FixedId(LeafId), "1"}) == ErrorCode::NotFound);
    CHECK(addError({DerivedTestName, FixedId(LeafId), "x"}) == ErrorCode::InvalidArgument);
    CHECK(addError({DerivedTestName, FixedId(LeafId), "3"}) == ErrorCode::AlreadyExists);
    CHECK(addError({DerivedTestName, AssetId{}, "1"}) == ErrorCode::InvalidArgument);
    CHECK(index.DerivedRevision() == revision);
}

// 하나씩 더하고 뺀 색인은 한꺼번에 푼 색인과 같다. 나머지는 다시 풀지 않고, 패키지가 선언한 것은
// 빼지 않는다.
TEST(AssetIndexDerived_AddsAndRemovesOne) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready && scene.Resolve());
    AssetIndex& index = scene.project.index;
    const uint32 describes = scene.generator.describes;
    const uint64 resolved = index.DerivedRevision();
    const DerivedAssetRecipeView declared{DerivedTestName, FixedId(LeafId), "1"};
    REQUIRE(AddDerivedAsset(index, scene.generators, declared));
    CHECK(scene.generator.describes == describes && index.DerivedRevision() == resolved);

    const DerivedAssetRecipeView unsaved[] = {{DerivedTestName, FixedId(LeafId), "7"},
                                              {DerivedTestName, FixedId(LeafId), "4"},
                                              {DerivedTestName, FixedId(LeafId), "9"}};
    for (const DerivedAssetRecipeView& recipe : unsaved) {
        REQUIRE(AddDerivedAsset(index, scene.generators, recipe));
        REQUIRE(AddDerivedAsset(index, scene.generators, recipe));
    }

    CHECK(scene.generator.describes == describes + 3);
    CHECK(index.DerivedCount() == 5 && index.DerivedRevision() == resolved + 3);
    for (const DerivedAssetRecipeView& recipe : unsaved) {
        const AssetId id = DerivedTestId(LeafId, recipe.value);
        const AssetIndexEntry* entry = FoundEntry(index, id);
        REQUIRE(entry != nullptr && index.FindDerivedRecipe(id) != nullptr);
        CHECK(entry->derived && index.FindDerivedRecipe(id)->value.View() == recipe.value);
    }

    REQUIRE(scene.Resolve(unsaved));
    CHECK(index.DerivedRevision() == resolved + 3);

    index.RemoveUnsavedDerivedAsset(DerivedTestId(LeafId, "1"));
    index.RemoveUnsavedDerivedAsset(DerivedTestId(LeafId, "8"));
    index.RemoveUnsavedDerivedAsset(FixedId(LeafId));
    CHECK(index.DerivedCount() == 5 && index.DerivedRevision() == resolved + 3);
    index.RemoveUnsavedDerivedAsset(DerivedTestId(LeafId, "4"));
    CHECK(index.DerivedCount() == 4 && index.DerivedRevision() == resolved + 4);
    CHECK(FoundEntry(index, DerivedTestId(LeafId, "4")) == nullptr);
    for (const StringView value : {StringView("1"), StringView("7"), StringView("9")}) {
        const DerivedAssetRecipe* recipe = index.FindDerivedRecipe(DerivedTestId(LeafId, value));
        CHECK(recipe != nullptr && recipe->value.View() == value);
    }
}

// 같은 id의 파일이 둘인 레벨은 어느 쪽도 쿠킹되지 않으므로 그 선언을 보지 않는다.
TEST(AssetIndexDerived_IgnoresDuplicateDeclarers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready);
    Array<uint8> copy(env.allocator);
    REQUIRE(copy.TryAppend(scene.project.files.Bytes("First.rasset")));
    REQUIRE(scene.project.files.AddFile("Copy.rasset", copy.View()));
    REQUIRE(scene.project.Rebuild() && scene.Resolve());
    const AssetIndex& index = scene.project.index;
    CHECK(index.DerivedCount() == 1);
    CHECK(index.DerivedAssetsOf(FixedId(FirstLevelId)).IsEmpty());
    CHECK(index.DerivedAssetsOf(FixedId(SecondLevelId)).Size() == 1);
}

// 저장하지 않은 레시피는 간선 없이 항목만 만든다. 풀리지 않는 것은 뺀다.
TEST(AssetIndexDerived_ResolvesUnsavedRecipes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready);
    const DerivedAssetRecipeView extra[] = {{DerivedTestName, FixedId(LeafId), "1"},
                                            {DerivedTestName, FixedId(LeafId), "7"},
                                            {DerivedTestName, FixedId(LeafId), "x"},
                                            {"Other", FixedId(LeafId), "1"}};
    REQUIRE(scene.Resolve(extra));
    const AssetIndex& index = scene.project.index;
    CHECK(index.DerivedCount() == 3);
    CHECK(FoundEntry(index, DerivedTestId(LeafId, "7")) != nullptr);
    CHECK(FoundEntry(index, DerivedTestId(LeafId, "x")) == nullptr);

    // 규칙을 어긴 레시피는 부르는 쪽의 잘못이라 오류이고 색인은 그대로다.
    const uint64 generation = index.DerivedRevision();
    const DerivedAssetRecipeView invalid[] = {{DerivedTestName, AssetId{}, "1"}};
    CHECK(ResolveDerivedAssets(scene.project.index, scene.generators, invalid).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(index.DerivedRevision() == generation && index.DerivedCount() == 3);
    REQUIRE(scene.Resolve());
    CHECK(index.DerivedCount() == 2);
}

// 전체 복사와 가상 항목만의 복사다. 복사 뒤 두 색인은 서로 닿지 않는다.
TEST(AssetIndexDerived_Copies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready);
    AssetIndex& index = scene.project.index;
    AssetIndex early(env.allocator, scene.project.layout);
    REQUIRE(index.CopyTo(early));
    CHECK(early.DerivedCount() == 0);
    REQUIRE(scene.Resolve());

    AssetIndex copy(env.allocator, scene.project.layout);
    REQUIRE(index.CopyTo(copy));
    CheckSameDerived(index, copy);
    CHECK(early.Revision() == index.Revision());
    REQUIRE(index.CopyDerivedTo(early));
    CheckSameDerived(index, early);
    CHECK(asset_database_test::SameIndex(index, early));
    REQUIRE(index.CopyDerivedTo(index));

    // 해시를 옮길 때 가상 항목은 건너뛴다.
    const AssetId one = DerivedTestId(LeafId, "1");
    const ContentHash hash = FoundEntry(copy, one)->contentHash;
    ++scene.generator.version;
    REQUIRE(scene.Resolve());
    const AssetId ids[] = {one};
    index.AdoptContentHashes(copy, ids);
    CHECK(!(FoundEntry(index, one)->contentHash == hash));
    CHECK(FoundEntry(copy, one)->contentHash == hash);
}

// 할당이 어디서 실패해도 색인은 그대로다.
TEST(AssetIndexDerived_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    AssetIndex index(failing, scene.project.layout);
    REQUIRE(index.Rebuild(scene.project.files, PackageReadOptions{}));
    bool resolved = false;
    for (uint64 attempt = 1; attempt < MaxResolveAttempts && !resolved; ++attempt) {
        failing.FailOnAttempt(attempt);
        const Result<void> result = ResolveDerivedAssets(index, scene.generators, {});
        const bool reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        resolved = result.IsOk();
        CHECK(resolved != reached);
        CHECK(resolved || result.Error() == ErrorCode::OutOfMemory);
        CHECK(index.DerivedCount() == (resolved ? 2u : 0u));
        CHECK(resolved || index.DerivedAssetsOf(FixedId(FirstLevelId)).IsEmpty());
    }

    CHECK(resolved);
    bool added = false;
    for (uint64 attempt = 1; attempt < MaxResolveAttempts && !added; ++attempt) {
        failing.FailOnAttempt(attempt);
        const Result<void> result =
            AddDerivedAsset(index, scene.generators, {DerivedTestName, FixedId(LeafId), "7"});
        failing.DisableFailure();
        added = result.IsOk();
        CHECK(added || result.Error() == ErrorCode::OutOfMemory);
        CHECK(index.DerivedCount() == (added ? 3u : 2u));
    }

    CHECK(added);
    index.RemoveUnsavedDerivedAsset(DerivedTestId(LeafId, "7"));

    AssetIndex copy(failing, scene.project.layout);
    bool copied = false;
    for (uint64 attempt = 1; attempt < MaxResolveAttempts && !copied; ++attempt) {
        failing.FailOnAttempt(attempt);
        copied = index.CopyDerivedTo(copy).IsOk();
        failing.DisableFailure();
        CHECK(copied || (copy.DerivedCount() == 0 && copy.DerivedRevision() == 0));
    }

    CHECK(copied && copy.DerivedCount() == 2);
}

// 생성기 테이블은 이름 규칙을 지키고 대소문자를 구분한다.
TEST(AssetIndexDerived_GeneratorTable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    class NamedGenerator final : public DerivedAssetGenerator {
    public:
        explicit NamedGenerator(StringView name) noexcept : name_(name) {
        }

        StringView Name() const noexcept override {
            return name_;
        }

        uint32 Version() const noexcept override {
            return 1;
        }

        Result<void> Describe(const DerivedAssetRecipeView&,
                              DerivedAssetDescription&) const noexcept override {
            return Result<void>::Success();
        }

        Result<void> Build(const DerivedAssetBuildContext&) const noexcept override {
            return Result<void>::Success();
        }

    private:
        StringView name_;
    };
    const NamedGenerator first("Alpha");
    const NamedGenerator other("alpha");
    const NamedGenerator again("Alpha");
    const NamedGenerator dotted("Al.pha");
    const NamedGenerator empty("");
    DerivedAssetGeneratorTable table(env.allocator);
    REQUIRE(table.Add(first) && table.Add(other));
    CHECK(table.Add(again).Error() == ErrorCode::AlreadyExists);
    CHECK(table.Add(dotted).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Add(empty).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Find("Alpha") == &first && table.Find("alpha") == &other);
    CHECK(table.Find("ALPHA") == nullptr);
}

// 모아 둔 선언은 색인의 Revision이 바뀔 때만 다시 읽는다. 레시피가 아닌 태그는 글만 남는다.
TEST(AssetIndexDerived_DeclarationsFollowRevision) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedIndexScene scene(env);
    REQUIRE(scene.ready);
    AssetIndex& index = scene.project.index;
    DerivedAssetDeclarations declarations(env.allocator);
    REQUIRE(ResolveDerivedAssets(index, scene.generators, {}, declarations));
    const Span<const DerivedAssetDeclarations::Declaration> rows = declarations.Rows();
    REQUIRE(rows.Size() == 3);
    CHECK(index.DerivedCount() == 2);
    const uint64 revision = index.DerivedRevision();
    REQUIRE(ResolveDerivedAssets(index, scene.generators, {}, declarations));
    CHECK(declarations.Rows().Data() == rows.Data() && index.DerivedRevision() == revision);
    REQUIRE(scene.Resolve());
    CHECK(index.DerivedRevision() == revision);

    constexpr uint64 BrokenLevelId = 2832;
    const PackageTagInput broken[] = {{DerivedTestTagKey, "not-a-recipe"}};
    REQUIRE(scene.AddLevel("Broken.rasset", FixedId(BrokenLevelId), broken));
    REQUIRE(scene.project.Rebuild());
    REQUIRE(ResolveDerivedAssets(index, scene.generators, {}, declarations));
    REQUIRE(declarations.Rows().Size() == 4);
    usize unread = 0;
    for (const DerivedAssetDeclarations::Declaration& row : declarations.Rows()) {
        if (row.derived.IsNull()) {
            ++unread;
            CHECK(row.declarer == FixedId(BrokenLevelId));
            CHECK(row.tag.View() == "DerivedAsset.TestCombination=not-a-recipe");
        }
    }

    CHECK(unread == 1);
    const Span<const DerivedAssetEdge> edges = index.DerivedAssetsOf(FixedId(BrokenLevelId));
    REQUIRE(edges.Size() == 1);
    CHECK(edges[0].problem == DerivedAssetProblem::InvalidTag);
}

} // namespace asset_index_derived_tests_file
