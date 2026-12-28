#include "AssetIndexCacheScene.h"
#include "AssetIndexCompare.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <string.h>

// 색인 스냅숏 시험이다(Docs/Design/AssetSystem 22.4.2절 4 AS5f1): CopyTo 복사본이 모든 조회에서
// 원본과 같음(항목·내용 해시 캐시·진단·폴더·Revision), 복사 뒤 두 색인이 서로 닿지 않음, 채워진
// out을 통째로 바꿈, 자기 자신·다른 layout, 할당 실패 모든 지점에서 out 그대로,
// AdoptContentHashes의 옮김 조건(같은 마운트·이름·크기·시각, 해시 있음, 하나뿐인 id), 다른 색인에서
// 준비한 게시 plan을 복사본(같은 Revision)에 확정하면 단언(자식 프로세스 probe).
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::test::asset_index_copy_tests_file {

using namespace rocks::editor_set_test;

// Tagged를 가리키는 참조 기록 출력이다(Tagged 기록이 적지 않아 고아).
constexpr uint64 OutputId = 2952;
// 할당 실패 주입의 시도 상한이다(복사 할당 수보다 넉넉하다).
constexpr uint64 MaxCopyAttempts = 4096;

// Output(참조 기록 → Tagged, ImportOwner 의존)을 쓴다.
bool AddOutput(AssetEnv& env, CacheScene& scene) noexcept {
    RootRef<Package> package;
    if (MakeAsset<TestAsset>(*env.source, OutputId, package).IsNull()) {
        return false;
    }

    ImportRecordInput input;
    input.owner = FixedId(CacheSceneTaggedId);
    auto record = WriteImportRecord(env.allocator, FixedId(OutputId), input);
    if (!record) {
        return false;
    }

    const PackageDependencyEntry owners[] = {
        {FixedId(CacheSceneTaggedId), PackageDependencyKind::ImportOwner, TypeId{}, false}};
    PackageWriteOptions options = EditorOptions();
    options.importRecord = record.Value().View();
    options.extraDependencies = owners;
    const Array<uint8> bytes = Write(env.allocator, *env.source, package.Handle(), options);
    return !bytes.IsEmpty() && scene.files.AddFile("Content/Output.rasset", bytes.View());
}

// 두 조회 결과가 같은 순서의 같은 항목인지다.
bool SameEntries(const Array<const AssetIndexEntry*>& left,
                 const Array<const AssetIndexEntry*>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (!SameEntry(*left[at], *right[at])) {
            return false;
        }
    }

    return true;
}

// 한 항목 조회 결과가 같은지다(둘 다 성공이면 같은 항목, 둘 다 실패면 같은 오류).
bool SameFound(const Result<const AssetIndexEntry*>& left,
               const Result<const AssetIndexEntry*>& right) noexcept {
    if (left.IsOk() != right.IsOk()) {
        return false;
    }

    return left ? SameEntry(*left.Value(), *right.Value()) : left.Error() == right.Error();
}

// id 하나의 항목이다(없거나 같은 id가 둘이면 nullptr — 시험이 REQUIRE로 막는다).
const AssetIndexEntry* EntryOf(const AssetIndex& index, uint64 id) noexcept {
    auto found = index.FindById(FixedId(id));
    return found ? found.Value() : nullptr;
}

// 진단 목록이 같은지다(SameIndex와 같은 칸).
bool SameDiagnostics(const Array<AssetIndexDiagnostic>& left,
                     const Array<AssetIndexDiagnostic>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        const AssetIndexDiagnostic& a = left[at];
        const AssetIndexDiagnostic& b = right[at];
        if (a.code != b.code || a.error != b.error || a.fileName.View() != b.fileName.View() ||
            a.mount != b.mount || !(a.asset == b.asset) || a.related.View() != b.related.View()) {
            return false;
        }
    }

    return true;
}

// 원본과 복사본의 모든 조회를 비교한다.
void CheckSameQueries(AssetEnv& env, const AssetIndex& source, const AssetIndex& copy) noexcept {
    CHECK(SameIndex(source, copy));
    CHECK(SameFolders(source, copy));
    CHECK(source.Revision() == copy.Revision());
    for (usize at = 0; at < source.Count(); ++at) {
        const AssetIndexEntry& entry = source.At(at);
        CHECK(SameFound(source.FindById(entry.id), copy.FindById(entry.id)));
        auto path = ParseLogicalPath(env.allocator, entry.path.View());
        REQUIRE(path);
        CHECK(SameFound(source.FindByPath(path.Value()), copy.FindByPath(path.Value())));
    }

    CHECK(SameFound(source.FindById(FixedId(NowhereId)), copy.FindById(FixedId(NowhereId))));
    Array<const AssetIndexEntry*> left(env.allocator);
    Array<const AssetIndexEntry*> right(env.allocator);
    const auto compare = [&](auto&& query) {
        left.Clear();
        right.Clear();
        REQUIRE(query(source, left));
        REQUIRE(query(copy, right));
        CHECK(!left.IsEmpty());
        CHECK(SameEntries(left, right));
    };
    compare([](const AssetIndex& index, Array<const AssetIndexEntry*>& out) {
        return index.FindByOwner(FixedId(CacheSceneTaggedId), out);
    });
    compare([](const AssetIndex& index, Array<const AssetIndexEntry*>& out) {
        return index.ListUnder(StringView(), true, out);
    });
    compare([](const AssetIndex& index, Array<const AssetIndexEntry*>& out) {
        return index.ListUnder("/Game/Sub", false, out);
    });
    compare([](const AssetIndex& index, Array<const AssetIndexEntry*>& out) {
        return index.ListByType(IdOf<TestAsset>(), nullptr, out);
    });
    compare([](const AssetIndex& index, Array<const AssetIndexEntry*>& out) {
        return index.FindByTag("Kind", "Champion", out);
    });
    compare([](const AssetIndex& index, Array<const AssetIndexEntry*>& out) {
        return index.Referencers(FixedId(CacheSceneTaggedId), AllDependencyKinds, out);
    });
    compare([](const AssetIndex& index, Array<const AssetIndexEntry*>& out) {
        return index.Referencers(FixedId(BaseId), AllDependencyKinds, out);
    });
    compare([](const AssetIndex& index, Array<const AssetIndexEntry*>& out) {
        return index.Orphans(out);
    });
    for (usize at = 0; at < left.Size(); ++at) {
        CHECK(source.OrphanReason(*left[at]) == copy.OrphanReason(*right[at]));
    }

    Array<const PackageDependencyEntry*> sourceDependencies(env.allocator);
    Array<const PackageDependencyEntry*> copyDependencies(env.allocator);
    REQUIRE(source.Dependencies(FixedId(OutputId), AllDependencyKinds, sourceDependencies));
    REQUIRE(copy.Dependencies(FixedId(OutputId), AllDependencyKinds, copyDependencies));
    REQUIRE(!sourceDependencies.IsEmpty());
    REQUIRE(sourceDependencies.Size() == copyDependencies.Size());
    for (usize at = 0; at < sourceDependencies.Size(); ++at) {
        CHECK(sourceDependencies[at]->asset == copyDependencies[at]->asset);
        CHECK(sourceDependencies[at]->kind == copyDependencies[at]->kind);
        CHECK(sourceDependencies[at] != copyDependencies[at]);
    }

    Array<const AssetIndexFolder*> sourceFolders(env.allocator);
    Array<const AssetIndexFolder*> copyFolders(env.allocator);
    REQUIRE(source.Folders(AssetMount::Game, sourceFolders));
    REQUIRE(copy.Folders(AssetMount::Game, copyFolders));
    REQUIRE(sourceFolders.Size() == copyFolders.Size());
    for (usize at = 0; at < sourceFolders.Size(); ++at) {
        CHECK(sourceFolders[at]->key.View() == copyFolders[at]->key.View());
    }

    Array<AssetIndexDiagnostic> sourceVerify(env.allocator);
    Array<AssetIndexDiagnostic> copyVerify(env.allocator);
    REQUIRE(source.Verify(nullptr, sourceVerify));
    REQUIRE(copy.Verify(nullptr, copyVerify));
    CHECK(SameDiagnostics(sourceVerify, copyVerify));
}

// 장면 하나: Output·폴더를 더하고 Hero 해시를 채운 색인이다.
struct CopyScene {
    CopyScene(AssetEnv& owner, const char* tag) noexcept
        : env(owner), sources(owner.allocator), sourcesReady(MakeSources(owner, sources)),
          scene(owner, sources, tag), index(owner.allocator, scene.layout) {
        ready = sourcesReady && scene.ready && AddOutput(env, scene) &&
                index.Rebuild(scene.files, CacheSceneReadOptions()) &&
                index.AddFolder(scene.files, "/Game/Props/New") &&
                index.ContentDigest(scene.files, FixedId(HeroId));
    }

    AssetEnv& env;
    Sources sources;
    // scene이 sources 바이트로 파일을 만들므로 scene보다 먼저 채운다(선언 순서 = 초기화 순서).
    bool sourcesReady = false;
    CacheScene scene;
    AssetIndex index;
    bool ready = false;
};

// 복사본이 모든 조회에서 원본과 같다: 항목(태그·ImportRecord·의존·내용 해시 캐시)·같은 id와 같은
// 경로 표시·진단·폴더·Revision, FindById·FindByPath(항목마다·없는 id), FindByOwner, ListUnder(전체·
// 바로 아래), ListByType, FindByTag, Referencers(ImportOwner·Hard), Orphans·OrphanReason, Folders,
// Verify. 채워진 out(다른 색인의 복사본)도 통째로 바뀐다.
TEST(AssetIndexCopy_MatchesEveryQuery) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene copyScene(env, "index-copy-queries");
    REQUIRE(copyScene.ready);
    const AssetIndex& source = copyScene.index;
    auto hero = source.FindById(FixedId(HeroId));
    REQUIRE(hero && hero.Value()->hasContentHash);
    REQUIRE(source.Diagnostics().Size() != 0);

    AssetIndex copy(env.allocator, copyScene.scene.layout);
    REQUIRE(source.CopyTo(copy));
    CheckSameQueries(env, source, copy);
    auto copiedHero = copy.FindById(FixedId(HeroId));
    REQUIRE(copiedHero);
    CHECK(copiedHero.Value()->hasContentHash);
    CHECK(copiedHero.Value()->contentHash == hero.Value()->contentHash);

    // 채워진 out: 빈 색인을 복사하면 비고, 다시 복사하면 원본과 같다.
    AssetIndex empty(env.allocator, copyScene.scene.layout);
    REQUIRE(empty.CopyTo(copy));
    CHECK(copy.Count() == 0 && copy.Diagnostics().IsEmpty() && copy.FolderCount() == 0 &&
          copy.Revision() == 0);
    REQUIRE(source.CopyTo(copy));
    CheckSameQueries(env, source, copy);
}

// 복사 뒤 두 색인은 서로 닿지 않는다: 원본의 다시 읽기·폴더 추가·해시 계산은 복사본을 바꾸지
// 않고, 복사본의 해시 계산은 원본을 바꾸지 않는다. 자기 자신 복사는 무동작, 다른 layout은
// InvalidArgument(out 그대로).
TEST(AssetIndexCopy_IndependentAndRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene copyScene(env, "index-copy-independent");
    REQUIRE(copyScene.ready);
    AssetIndex& source = copyScene.index;
    AssetIndex copy(env.allocator, copyScene.scene.layout);
    AssetIndex witness(env.allocator, copyScene.scene.layout);
    REQUIRE(source.CopyTo(copy));
    REQUIRE(source.CopyTo(witness));
    const uint64 revision = copy.Revision();

    copyScene.scene.files.Remove("Content/Villain.rasset");
    REQUIRE(source.Refresh(copyScene.scene.files, AssetMount::Game, "Villain.rasset",
                           CacheSceneReadOptions()));
    REQUIRE(source.AddFolder(copyScene.scene.files, "/Game/Props/Other"));
    REQUIRE(source.ContentDigest(copyScene.scene.files, FixedId(BaseId)));
    CHECK(source.Revision() != revision);
    CHECK(SameIndex(copy, witness) && SameFolders(copy, witness));
    CHECK(copy.Revision() == revision);
    CHECK(copy.FindById(FixedId(VillainId)).IsOk());
    REQUIRE(EntryOf(copy, BaseId) != nullptr);
    CHECK(!EntryOf(copy, BaseId)->hasContentHash);

    auto duplicate = copy.ContentDigest(copyScene.scene.files, FixedId(LeafId));
    REQUIRE(!duplicate);
    CHECK(duplicate.Error() == ErrorCode::AlreadyExists);
    REQUIRE(copy.ContentDigest(copyScene.scene.files, FixedId(HeroId)));
    REQUIRE(copy.ContentDigest(copyScene.scene.files, FixedId(CacheSceneTaggedId)));
    REQUIRE(EntryOf(source, CacheSceneTaggedId) != nullptr);
    CHECK(!EntryOf(source, CacheSceneTaggedId)->hasContentHash);

    // 자기 자신은 무동작이다.
    REQUIRE(copy.CopyTo(copy));
    CHECK(copy.Revision() == revision);

    // 다른 layout 객체로 만든 out은 거부한다(out 그대로).
    ProjectLayout other(env.allocator);
    REQUIRE(other.Initialize(copyScene.scene.layout.Root(), StringView()));
    AssetIndex foreign(env.allocator, other);
    auto refused = source.CopyTo(foreign);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    CHECK(foreign.Count() == 0 && foreign.Revision() == 0);
}

// 할당 실패의 모든 지점(out allocator의 1번째부터 성공까지): OutOfMemory이고 out은 앞 판(Output을
// 더하기 전 색인의 복사본) 그대로다. 성공하면 원본과 같다.
TEST(AssetIndexCopy_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CacheScene scene(env, sources, "index-copy-oom");
    REQUIRE(scene.ready);
    AssetIndex older(env.allocator, scene.layout);
    REQUIRE(older.Rebuild(scene.files, CacheSceneReadOptions()));
    REQUIRE(AddOutput(env, scene));
    AssetIndex source(env.allocator, scene.layout);
    REQUIRE(source.Rebuild(scene.files, CacheSceneReadOptions()));
    REQUIRE(source.AddFolder(scene.files, "/Game/Props/New"));
    REQUIRE(source.ContentDigest(scene.files, FixedId(HeroId)));

    test::NFailAllocator failing(env.allocator);
    AssetIndex out(failing, scene.layout);
    REQUIRE(older.CopyTo(out));
    uint64 failures = 0;
    bool copied = false;
    for (uint64 attempt = 1; attempt <= MaxCopyAttempts && !copied; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto result = source.CopyTo(out);
        failing.DisableFailure();
        if (result) {
            copied = true;
            continue;
        }

        ++failures;
        CHECK(result.Error() == ErrorCode::OutOfMemory);
        CHECK(SameIndex(out, older) && SameFolders(out, older));
        CHECK(out.Revision() == older.Revision());
    }

    REQUIRE(copied);
    CHECK(failures > 0);
    CheckSameQueries(env, source, out);
}

// 사본 표시: 스냅숏 복사가 옮기고, 그 항목을 다시 읽으면 지워진다. 원본 색인은 그대로다.
TEST(AssetIndexCopy_MarkCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene copyScene(env, "index-copy-mark");
    REQUIRE(copyScene.ready);
    AssetIndex snapshot(env.allocator, copyScene.scene.layout);
    REQUIRE(copyScene.index.CopyTo(snapshot));
    const uint64 revision = snapshot.Revision();
    const AssetCopyUse use{.shownOn = FixedId(LeafId), .previewNode = Guid{7, 7}};
    REQUIRE(snapshot.MarkCopy(FixedId(VillainId), FixedId(HeroId), use));
    CHECK(snapshot.Revision() == revision);
    CHECK(EntryOf(snapshot, VillainId)->copyOf == FixedId(HeroId));
    CHECK(EntryOf(snapshot, VillainId)->copyUse == use);
    CHECK(EntryOf(copyScene.index, VillainId)->copyOf.IsNull());

    AssetIndex second(env.allocator, copyScene.scene.layout);
    REQUIRE(snapshot.CopyTo(second));
    CHECK(EntryOf(second, VillainId)->copyOf == FixedId(HeroId));
    CHECK(EntryOf(second, VillainId)->copyUse == use);
    // 다시 적으면 보이는 방식도 바뀐다.
    REQUIRE(second.MarkCopy(FixedId(VillainId), FixedId(HeroId)));
    CHECK(EntryOf(second, VillainId)->copyUse == AssetCopyUse{});
    REQUIRE(snapshot.Refresh(copyScene.scene.files, AssetMount::Game, "Villain.rasset",
                             CacheSceneReadOptions()));
    CHECK(EntryOf(snapshot, VillainId)->copyOf.IsNull());
    CHECK(EntryOf(snapshot, VillainId)->copyUse == AssetCopyUse{});

    CHECK(snapshot.MarkCopy(FixedId(VillainId), AssetId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(snapshot.MarkCopy(FixedId(VillainId), FixedId(VillainId)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(snapshot.MarkCopy(FixedId(NowhereId), FixedId(HeroId)).Error() == ErrorCode::NotFound);
    CHECK(snapshot.MarkCopy(FixedId(LeafId), FixedId(HeroId)).Error() == ErrorCode::AlreadyExists);
}

// 내용 해시 옮기기: 스냅숏이 계산한 해시(크기·시각 포함)가 같은 마운트·이름·크기·시각의 항목에
// 옮겨지고 Revision은 그대로다. 해시가 없는 from 항목, 없는 id, 같은 id가 둘인 항목(Leaf·Derived),
// 같은 id로 다시 써 크기가 다른 항목, 시각만 다른 항목, 이름·마운트가 다른 항목은 그대로이고,
// 받는 쪽에 없는 id는 무동작이다.
TEST(AssetIndexCopy_AdoptContentHashes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CopyScene copyScene(env, "index-copy-adopt");
    REQUIRE(copyScene.ready);
    AssetIndex& shell = copyScene.index;
    MemoryFileSystem& files = copyScene.scene.files;
    AssetIndex snapshot(env.allocator, copyScene.scene.layout);
    REQUIRE(shell.CopyTo(snapshot));
    REQUIRE(snapshot.ContentDigest(files, FixedId(VillainId)));
    REQUIRE(snapshot.ContentDigest(files, FixedId(BaseId)));
    REQUIRE(snapshot.ContentDigest(files, FixedId(CacheSceneTaggedId)));
    const uint64 revision = shell.Revision();

    // Tagged를 같은 id의 태그 없는 패키지로 바꿔 셸만 다시 읽는다(크기가 스냅숏과 다르다).
    RootRef<Package> plain;
    REQUIRE(!MakeAsset<TestAsset>(*env.source, CacheSceneTaggedId, plain).IsNull());
    const Array<uint8> plainBytes =
        Write(env.allocator, *env.source, plain.Handle(), EditorOptions());
    REQUIRE(!plainBytes.IsEmpty());
    REQUIRE(plainBytes.Size() != files.Bytes("Content/Tagged.rasset").Size());
    files.Remove("Content/Tagged.rasset");
    REQUIRE(files.AddFile("Content/Tagged.rasset", plainBytes.View()));
    REQUIRE(shell.Refresh(files, AssetMount::Game, "Tagged.rasset", CacheSceneReadOptions()));

    // Base는 크기는 같고 시각만 바뀐 채 셸만 다시 읽는다.
    files.modifiedShift = 1;
    REQUIRE(shell.Refresh(files, AssetMount::Game, "Base.rasset", CacheSceneReadOptions()));
    files.modifiedShift = 0;
    const uint64 refreshed = shell.Revision();
    CHECK(refreshed != revision);

    const AssetId ids[] = {FixedId(VillainId), FixedId(BaseId),    FixedId(CacheSceneTaggedId),
                           FixedId(OutputId),  FixedId(DerivedId), FixedId(LeafId),
                           FixedId(NowhereId)};
    shell.AdoptContentHashes(snapshot, ids);
    CHECK(shell.Revision() == refreshed);
    const AssetIndexEntry* from = EntryOf(snapshot, VillainId);
    const AssetIndexEntry* to = EntryOf(shell, VillainId);
    REQUIRE(from != nullptr && to != nullptr);
    CHECK(to->hasContentHash);
    CHECK(to->contentHash == from->contentHash);
    CHECK(to->contentHashBytes == from->contentHashBytes);
    CHECK(to->contentHashTicks == from->contentHashTicks);

    // 옮긴 해시는 ContentDigest가 그대로 쓴다(같은 값).
    const ContentHash villain = to->contentHash;
    auto again = shell.ContentDigest(files, FixedId(VillainId));
    REQUIRE(again);
    CHECK(again.Value() == villain);

    // Output: from에 해시가 없다. Tagged: 크기가 다르다. Base: 시각만 다르다. Leaf·Derived: 같은
    // id가 둘이다.
    const AssetIndexEntry* output = EntryOf(shell, OutputId);
    const AssetIndexEntry* tagged = EntryOf(shell, CacheSceneTaggedId);
    const AssetIndexEntry* base = EntryOf(shell, BaseId);
    REQUIRE(output != nullptr);
    REQUIRE(tagged != nullptr);
    REQUIRE(base != nullptr);
    CHECK(!output->hasContentHash);
    CHECK(EntryOf(shell, DerivedId) == nullptr);
    CHECK(!tagged->hasContentHash);
    CHECK(!base->hasContentHash);
    CHECK(EntryOf(snapshot, LeafId) == nullptr);

    // 이름이 다른 항목: Hero를 Sub 아래에 둔 다른 색인에서 옮기지 않는다.
    MemoryFileSystem moved(env.allocator, copyScene.scene.layout.Root());
    REQUIRE(moved.Ready() && moved.AddDirectory("Content") && moved.AddDirectory("Content/Sub") &&
            moved.AddFile("Content/Sub/Hero.rasset", copyScene.sources.hero.View()));
    AssetIndex elsewhere(env.allocator, copyScene.scene.layout);
    REQUIRE(elsewhere.Rebuild(moved, CacheSceneReadOptions()));
    auto missing = elsewhere.ContentDigest(moved, FixedId(VillainId));
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    AssetIndex fresh(env.allocator, copyScene.scene.layout);
    REQUIRE(fresh.Rebuild(files, CacheSceneReadOptions()));
    REQUIRE(elsewhere.ContentDigest(moved, FixedId(HeroId)));
    const AssetId hero[] = {FixedId(HeroId)};
    fresh.AdoptContentHashes(elsewhere, hero);
    const AssetIndexEntry* freshHero = EntryOf(fresh, HeroId);
    const AssetIndexEntry* movedHero = EntryOf(elsewhere, HeroId);
    REQUIRE(freshHero != nullptr && movedHero != nullptr);
    REQUIRE(movedHero->mount == freshHero->mount);
    REQUIRE(movedHero->fileName.View() != freshHero->fileName.View());
    REQUIRE(movedHero->fileBytes == freshHero->fileBytes);
    REQUIRE(movedHero->modifiedTicks == freshHero->modifiedTicks);
    CHECK(!freshHero->hasContentHash);

    // 마운트가 다른 항목: 같은 이름·크기·시각의 Hero를 /Engine에 둔 색인에서 옮기지 않는다.
    TempProject engineRoot("index-copy-adopt-engine");
    REQUIRE(engineRoot.made);
    ProjectLayout engineLayout(env.allocator);
    REQUIRE(engineLayout.Initialize(copyScene.scene.layout.Root(), engineRoot.Root()));
    MemoryFileSystem engineFiles(env.allocator, engineLayout.EngineDirectory());
    REQUIRE(engineFiles.Ready() && engineFiles.AddDirectory("Content") &&
            engineFiles.AddFile("Content/Hero.rasset", copyScene.sources.hero.View()));
    AssetIndex engineIndex(env.allocator, engineLayout);
    REQUIRE(engineIndex.RebuildMount(engineFiles, CacheSceneReadOptions(), AssetMount::Engine));
    const AssetIndexEntry* engineHero = EntryOf(engineIndex, HeroId);
    REQUIRE(engineHero != nullptr);
    REQUIRE(engineHero->mount == AssetMount::Engine);
    REQUIRE(engineHero->fileName.View() == freshHero->fileName.View());
    REQUIRE(engineHero->fileBytes == freshHero->fileBytes);
    REQUIRE(engineHero->modifiedTicks == freshHero->modifiedTicks);
    REQUIRE(engineIndex.ContentDigest(engineFiles, FixedId(HeroId)));
    fresh.AdoptContentHashes(engineIndex, hero);
    CHECK(!freshHero->hasContentHash);

    // 받는 쪽에 없는 id: from에 해시가 있어도 받는 색인은 그대로다.
    const usize elsewhereCount = elsewhere.Count();
    const uint64 elsewhereRevision = elsewhere.Revision();
    const AssetId villainOnly[] = {FixedId(VillainId)};
    elsewhere.AdoptContentHashes(snapshot, villainOnly);
    CHECK(elsewhere.Count() == elsewhereCount);
    CHECK(elsewhere.Revision() == elsewhereRevision);
    CHECK(EntryOf(elsewhere, VillainId) == nullptr);
}

// 게시 plan 확정의 대상 단언 문구다(AssetIndex::CommitPublish).
constexpr const char* ForeignPlan = "plan.index_ == this";
// probe가 장면을 못 만들었을 때의 종료 코드다(단언 없이 돌아오면 0 — 둘 다 부모가 실패로 본다).
constexpr int CopyProbeSetupExit = 3;

// 자식 프로세스: 원본에서 준비한 Refresh plan을 같은 Revision의 복사본에 확정한다(단언으로 끝나야
// 한다).
int CopyPlanProbe(int, const char* const*) noexcept {
    rocks::test::PrepareFatalTestProcess();
    AssetEnv env;
    if (!env.Ready()) {
        return CopyProbeSetupExit;
    }

    CopyScene copyScene(env, "index-copy-death");
    AssetIndex copy(env.allocator, copyScene.scene.layout);
    AssetIndexRefresh plan(env.allocator);
    if (!copyScene.ready || !copyScene.index.CopyTo(copy) ||
        copy.Revision() != copyScene.index.Revision() ||
        !copyScene.index.PrepareRefresh(copyScene.scene.files, AssetMount::Game, "Villain.rasset",
                                        StringView(), CacheSceneReadOptions(), plan)) {
        return CopyProbeSetupExit;
    }

    copy.CommitRefresh(plan);
    return 0;
}

const bool CopyPlanProbeRegistered =
    rocks::test::RegisterProcessProbe("asset-index-copy-plan", &CopyPlanProbe);

// 다른 색인에서 준비한 plan을 같은 Revision의 복사본에 확정하면 단언 문구와 함께 비정상 종료한다.
TEST(AssetIndexCopy_ForeignPlanIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(CopyPlanProbeRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    // 단언으로 끝난 자식은 자기 시험 폴더를 지우지 못하므로 부모의 임시 폴더 안에서 돌린다.
    const TempProject home("index-copy-home");
    REQUIRE(home.made);
    const platform::ProcessArgument arguments[] = {{"--process-probe", 15},
                                                   {"asset-index-copy-plan", 21}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = 2;
    info.workingDirectory = home.root;
    info.workingDirectoryBytes = home.rootBytes;
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    static char error[4096];
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    REQUIRE(run.status && !run.timedOut);
    error[run.errorBytes < sizeof(error) ? run.errorBytes : sizeof(error) - 1] = '\0';
    CHECK(run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0);
    CHECK(strstr(error, ForeignPlan) != nullptr);
}

// 파일 하나를 색인하지 않고 읽는다: 색인한 항목과 같고, Content 밖의 파일도 준 이름에 있는 것처럼
// 읽는다. 색인은 그대로다. 실패하면 out도 그대로다.
TEST(AssetIndex_ReadFileEntry) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    CacheScene scene(env, sources, "index-read-file");
    REQUIRE(scene.ready);
    AssetIndex index(env.allocator, scene.layout);
    REQUIRE(index.Rebuild(scene.files, CacheSceneReadOptions()));
    const usize count = index.Count();
    const uint64 revision = index.Revision();
    REQUIRE(scene.files.AddDirectory("Saved") &&
            scene.files.AddFile("Saved/Copy.1.rasset", scene.tagged.View()));

    const auto read = [&](StringView fileName, StringView relative, AssetIndexEntry& out) noexcept {
        String path(env.allocator);
        if (!path.TryAssign(scene.layout.Root()) || !path.TryAppend("/") ||
            !path.TryAppend(relative)) {
            return ErrorCode::OutOfMemory;
        }

        return index
            .ReadFileEntry(scene.files, AssetMount::Game, fileName, path.View(),
                           CacheSceneReadOptions(), out)
            .Error();
    };
    AssetIndexEntry entry(env.allocator);
    CHECK(read("Tagged.rasset", "Content/Tagged.rasset", entry) == ErrorCode::None);
    const AssetIndexEntry* tagged = EntryOf(index, CacheSceneTaggedId);
    REQUIRE(tagged != nullptr);
    CHECK(SameEntry(entry, *tagged));

    AssetIndexEntry copy(env.allocator);
    CHECK(read("Sub/Elsewhere.rasset", "Saved/Copy.1.rasset", copy) == ErrorCode::None);
    CHECK(copy.id == tagged->id && copy.type == tagged->type);
    CHECK(copy.path.View() == "/Game/Sub/Elsewhere");
    CHECK(copy.fileName.View() == "Sub/Elsewhere.rasset");
    CHECK(copy.tags.Size() == tagged->tags.Size());

    CHECK(read("Gone.rasset", "Content/Gone.rasset", copy) == ErrorCode::NotFound);
    CHECK(read("Folder.rasset", "Content/Sub", copy) == ErrorCode::NotFound);
    const ErrorCode junk = read("Junk.rasset", "Content/Junk.rasset", copy);
    CHECK(junk != ErrorCode::None && junk != ErrorCode::NotFound);
    CHECK(read("Tagged.txt", "Content/Tagged.rasset", copy) == ErrorCode::InvalidArgument);
    CHECK(read(".rasset", "Content/Tagged.rasset", copy) == ErrorCode::InvalidArgument);
    CHECK(index
              .ReadFileEntry(scene.files, AssetMount::Game, "Tagged.rasset", StringView(),
                             CacheSceneReadOptions(), copy)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(copy.fileName.View() == "Sub/Elsewhere.rasset");
    CHECK(index.Count() == count && index.Revision() == revision);
}

} // namespace rocks::test::asset_index_copy_tests_file
