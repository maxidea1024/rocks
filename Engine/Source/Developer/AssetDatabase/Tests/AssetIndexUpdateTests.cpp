#include "../../../Runtime/AssetRuntime/Tests/AssetFixtureValues.h"
#include "AssetDatabaseTestSupport.h"
#include "AssetIndexCompare.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/ImportRecord.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>

// 색인의 부분 갱신 시험이다(Docs/Design/AssetSystem 7.1절 34): 무작위로 더하고 고치고 빼고 옮겨도
// 처음부터 다시 만든 색인과 같고, 바뀌지 않은 항목은 움직이지 않는다.
using namespace rocks;
namespace asset_index_update_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;

namespace {

// 늘 같은 값이 나오는 난수다.
class Sequence {
public:
    usize Next(usize count) noexcept {
        state_ = state_ * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<usize>((state_ >> 33) % count);
    }

private:
    uint64 state_ = 20270102;
};

PackageReadOptions ReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = TestEngineVersion;
    return options;
}

bool AddUnique(Array<AssetId>& ids, AssetId id) noexcept {
    for (const AssetId known : ids) {
        if (known == id) {
            return true;
        }
    }

    return ids.TryPushBack(id).IsOk();
}

// 소유자가 owner인 출력으로 적은 Leaf 패키지다(빈 배열은 실패).
Array<uint8> WriteOwnedLeaf(AssetEnv& env, Sources& sources, uint64 owner) noexcept {
    ImportRecordInput record;
    record.owner = FixedId(owner);
    auto bytes = WriteImportRecord(env.allocator, FixedId(LeafId), record);
    if (!bytes) {
        return Array<uint8>(env.allocator);
    }

    const PackageDependencyEntry dependency[] = {
        {FixedId(owner), PackageDependencyKind::ImportOwner, TypeId{}, false}};
    PackageWriteOptions options = EditorOptions();
    options.importRecord = bytes.Value().View();
    options.extraDependencies = dependency;
    return Write(env.allocator, *env.source, sources.packages[4].Handle(), options);
}

// 빠른 조회(참조자, 소유자, id, 폴더 아래)가 모든 항목을 훑은 것과 같은지다.
bool QueriesMatchScan(Allocator& allocator, const AssetIndex& index,
                      Span<const AssetId> ids) noexcept {
    const auto same = [](const Array<const AssetIndexEntry*>& left,
                         const Array<const AssetIndexEntry*>& right) noexcept {
        if (left.Size() != right.Size()) {
            return false;
        }

        for (usize at = 0; at < left.Size(); ++at) {
            if (left[at] != right[at]) {
                return false;
            }
        }

        return true;
    };
    constexpr uint32 KindMasks[] = {AllDependencyKinds,
                                    DependencyKindBit(PackageDependencyKind::Hard),
                                    DependencyKindBit(PackageDependencyKind::Soft)};
    for (const AssetId id : ids) {
        for (const uint32 kinds : KindMasks) {
            Array<const AssetIndexEntry*> scanned(allocator);
            Array<const AssetIndexEntry*> found(allocator);
            for (usize at = 0; at < index.Count(); ++at) {
                bool isReferencer = false;
                for (const PackageDependencyEntry& dependency : index.At(at).dependencies) {
                    isReferencer =
                        isReferencer || (dependency.asset == id &&
                                         (kinds & DependencyKindBit(dependency.kind)) != 0);
                }

                if (isReferencer && !scanned.TryPushBack(&index.At(at))) {
                    return false;
                }
            }

            if (!index.Referencers(id, kinds, found) || !same(scanned, found)) {
                return false;
            }
        }

        Array<const AssetIndexEntry*> scanned(allocator);
        Array<const AssetIndexEntry*> found(allocator);
        usize count = 0;
        for (usize at = 0; at < index.Count(); ++at) {
            const AssetIndexEntry& entry = index.At(at);
            count += entry.id == id ? 1 : 0;
            if (entry.importRecord.present && entry.importRecord.owner == id && !(entry.id == id) &&
                !scanned.TryPushBack(&entry)) {
                return false;
            }
        }

        const ErrorCode expected = count == 0   ? ErrorCode::NotFound
                                   : count == 1 ? ErrorCode::None
                                                : ErrorCode::AlreadyExists;
        const auto byId = index.FindById(id);
        if ((byId ? ErrorCode::None : byId.Error()) != expected || !index.FindByOwner(id, found) ||
            !same(scanned, found)) {
            return false;
        }
    }

    Array<const AssetIndexEntry*> scanned(allocator);
    Array<const AssetIndexEntry*> found(allocator);
    for (usize at = 0; at < index.Count(); ++at) {
        if (index.At(at).key.View().StartsWith("game/a/", StringComparison::CaseSensitive) &&
            !scanned.TryPushBack(&index.At(at))) {
            return false;
        }
    }

    return index.ListUnder("/Game/A", true, found) && same(scanned, found);
}

} // namespace

// 몇 개의 이름에 몇 개의 에셋을 되풀이해 놓으므로 같은 id와 같은 경로의 무리가 생기고 사라진다.
// 이름에는 대소문자만 다른 것과, 폴더 이름을 앞부분으로 가진 파일("A", "A-1", "A/B")이 있다.
TEST(AssetIndexUpdate_MatchesRebuild) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    // 같은 에셋을 다른 소유자로 적은 둘이다. 한 이름의 소유자가 바뀌고 한 소유자의 출력이 여럿이
    // 된다.
    const Array<uint8> ownedByHero = WriteOwnedLeaf(env, sources, HeroId);
    const Array<uint8> ownedByHub = WriteOwnedLeaf(env, sources, HubId);
    REQUIRE(!ownedByHero.IsEmpty() && !ownedByHub.IsEmpty());
    ProjectLayout layout(env.allocator);
    REQUIRE(layout.Initialize(MemoryRoot, StringView()));
    MemoryFileSystem files(env.allocator, layout.ContentDirectory(AssetMount::Game));
    REQUIRE(files.Ready());
    REQUIRE(files.AddDirectory("A"));
    REQUIRE(files.AddDirectory("A/Deep"));
    REQUIRE(files.AddDirectory("Ab"));
    const StringView names[] = {"A.rasset",        "a.rasset",     "A-1.rasset",  "A/B.rasset",
                                "A/b.rasset",      "A/C.rasset",   "Ab/B.rasset", "Ab.rasset",
                                "A/Deep/D.rasset", "Bad#1.rasset", "Z.rasset",    "z.rasset"};
    const Span<const uint8> contents[] = {
        sources.base.View(),    sources.hero.View(),
        sources.leaf.View(),    sources.villain.View(),
        sources.derived.View(), ownedByHero.View(),
        ownedByHub.View(),      Span<const uint8>(sources.leaf.Data(), 40)};
    AssetIndex index(env.allocator, layout);
    REQUIRE(index.Rebuild(files, ReadOptions()));

    Sequence random;
    Array<AssetId> ids(env.allocator);
    const StringView trees[] = {"A", "Ab", "A/Deep"};
    usize largest = 0;
    usize mostOwned = 0;
    for (uint32 round = 0; round < 600; ++round) {
        AssetIndexRefreshPaths paths;
        AssetIndexRefresh plan(env.allocator);
        const usize kind = random.Next(8);
        const StringView from = names[random.Next(12)];
        const StringView to = names[random.Next(12)];
        const AssetIndexMove move{from, to};
        StringView changed[5];
        if (kind == 0) {
            // 지우기: 읽지 않고 준비한 뒤 파일을 지우고 확정한다.
            paths.removed = Span<const StringView>(&from, 1);
            REQUIRE(index.PrepareRefreshPaths(files, paths, ReadOptions(), plan));
            files.Remove(from);
            index.CommitRefresh(plan);
        } else if (kind == 1 && files.Has(from) && !files.Has(to)) {
            // 옮기기: 지금 이름에서 읽어 준비한 뒤 파일을 옮기고 확정한다.
            paths.moves = Span<const AssetIndexMove>(&move, 1);
            REQUIRE(index.PrepareRefreshPaths(files, paths, ReadOptions(), plan));
            StringBuilder<512> fromPath(env.allocator);
            StringBuilder<512> toPath(env.allocator);
            const StringView content = layout.ContentDirectory(AssetMount::Game);
            REQUIRE(fromPath.TryAppend(content) && fromPath.TryAppend("/") &&
                    fromPath.TryAppend(from));
            REQUIRE(toPath.TryAppend(content) && toPath.TryAppend("/") && toPath.TryAppend(to));
            REQUIRE(files.Move(fromPath.View().Data(), fromPath.View().ByteCount(),
                               toPath.View().Data(), toPath.View().ByteCount(), false));
            index.CommitRefresh(plan);
        } else {
            // 여러 파일을 바꾸고 이름이나 폴더로 알린다.
            const usize count = 1 + random.Next(5);
            for (usize at = 0; at < count; ++at) {
                changed[at] = names[random.Next(12)];
                files.Remove(changed[at]);
                if (random.Next(3) != 0) {
                    REQUIRE(files.AddFile(changed[at], contents[random.Next(8)]));
                }
            }

            paths.files = Span<const StringView>(changed, count);
            paths.normalizesNames = random.Next(2) == 0;
            if (kind == 2) {
                paths.subtrees = trees;
            }

            if (kind == 3 && count == 1) {
                REQUIRE(index.Refresh(files, AssetMount::Game, changed[0], ReadOptions()));
            } else {
                REQUIRE(index.RefreshPaths(files, paths, ReadOptions()));
            }
        }

        AssetIndex fresh(env.allocator, layout);
        REQUIRE(fresh.Rebuild(files, ReadOptions()));
        for (usize at = 0; at < fresh.Count(); ++at) {
            const AssetIndexEntry& entry = fresh.At(at);
            REQUIRE(AddUnique(ids, entry.id) && AddUnique(ids, entry.importRecord.owner));
            for (const PackageDependencyEntry& dependency : entry.dependencies) {
                REQUIRE(AddUnique(ids, dependency.asset));
            }
        }

        largest = index.Count() > largest ? index.Count() : largest;
        for (const uint64 owner : {HeroId, HubId}) {
            Array<const AssetIndexEntry*> owned(env.allocator);
            REQUIRE(index.FindByOwner(FixedId(owner), owned));
            mostOwned = owned.Size() > mostOwned ? owned.Size() : mostOwned;
        }

        if (!SameIndex(fresh, index) || !SameFolders(fresh, index) ||
            !QueriesMatchScan(env.allocator, index, ids.View())) {
            printf("  round %u kind %zu from %.*s\n", round, kind,
                   static_cast<int>(from.ByteCount()), from.Data());
            CHECK(false);
            break;
        }
    }

    // 여러 항목과 한 소유자의 여러 출력이 함께 있었고, 색인에 없는 에셋을 가리키는 의존도 지났다.
    CHECK(largest >= 8 && mostOwned >= 2 && ids.Size() > 5);
}

// 파일 하나를 고쳐도 다른 항목은 그 자리에 있고, 바뀐 것이 없는 갱신은 세대를 올리지 않는다.
TEST(AssetIndexUpdate_KeepsOtherEntries) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ProjectLayout layout(env.allocator);
    REQUIRE(layout.Initialize(MemoryRoot, StringView()));
    MemoryFileSystem files(env.allocator, layout.ContentDirectory(AssetMount::Game));
    REQUIRE(files.Ready());
    REQUIRE(files.AddFile("Base.rasset", sources.base.View()));
    REQUIRE(files.AddFile("Hero.rasset", sources.hero.View()));
    REQUIRE(files.AddFile("Villain.rasset", sources.villain.View()));
    AssetIndex index(env.allocator, layout);
    REQUIRE(index.Rebuild(files, ReadOptions()));
    REQUIRE(index.Count() == 3);
    const AssetIndexEntry* base = &index.At(0);
    const AssetIndexEntry* villain = &index.At(2);

    REQUIRE(index.Refresh(files, AssetMount::Game, "Hero.rasset", ReadOptions()));
    CHECK(&index.At(0) == base && &index.At(2) == villain);
    REQUIRE(files.AddFile("Chest.rasset", sources.leaf.View()));
    REQUIRE(index.Refresh(files, AssetMount::Game, "Chest.rasset", ReadOptions()));
    REQUIRE(index.Count() == 4);
    CHECK(&index.At(0) == base && &index.At(3) == villain);

    // 지운 파일을 감시가 다시 알린 것과 같다.
    files.Remove("Chest.rasset");
    REQUIRE(index.Refresh(files, AssetMount::Game, "Chest.rasset", ReadOptions()));
    const uint64 revision = index.Revision();
    REQUIRE(index.Refresh(files, AssetMount::Game, "Chest.rasset", ReadOptions()));
    const StringView gone[] = {"Chest.rasset"};
    AssetIndexRefreshPaths paths;
    paths.files = gone;
    REQUIRE(index.RefreshPaths(files, paths, ReadOptions()));
    CHECK(index.Revision() == revision && index.Count() == 3);
    CHECK(&index.At(0) == base && &index.At(2) == villain);
}

// 이미 아는 폴더를 다시 검색하면 바뀐 것이 없다. 빈 폴더가 생기거나 사라지면 바뀐 것이다.
TEST(AssetIndexUpdate_RescanKeepsFolders) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ProjectLayout layout(env.allocator);
    REQUIRE(layout.Initialize(MemoryRoot, StringView()));
    MemoryFileSystem files(env.allocator, layout.ContentDirectory(AssetMount::Game));
    REQUIRE(files.Ready());
    REQUIRE(files.AddDirectory("Empty"));
    REQUIRE(files.AddDirectory("Empty/Inner"));
    REQUIRE(files.AddDirectory("Empty-2"));
    AssetIndex index(env.allocator, layout);
    REQUIRE(index.Rebuild(files, ReadOptions()));
    const StringView trees[] = {"Empty", "Empty/Inner"};
    AssetIndexRefreshPaths paths;
    paths.subtrees = trees;
    const uint64 revision = index.Revision();
    REQUIRE(index.RefreshPaths(files, paths, ReadOptions()));
    CHECK(index.Revision() == revision);

    const auto matches = [&]() noexcept {
        AssetIndex fresh(env.allocator, layout);
        return fresh.Rebuild(files, ReadOptions()) && SameFolders(fresh, index);
    };
    REQUIRE(files.AddDirectory("Empty/New"));
    REQUIRE(index.RefreshPaths(files, paths, ReadOptions()));
    CHECK(index.Revision() == revision + 1 && matches());
    files.Remove("Empty/Inner");
    REQUIRE(index.RefreshPaths(files, paths, ReadOptions()));
    CHECK(index.Revision() == revision + 2 && matches());
}

// 확정은 할당하지 않는다: 준비한 뒤로는 어떤 할당도 일어나지 않는다.
TEST(AssetIndexUpdate_CommitDoesNotAllocate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    ProjectLayout layout(env.allocator);
    REQUIRE(layout.Initialize(MemoryRoot, StringView()));
    MemoryFileSystem files(env.allocator, layout.ContentDirectory(AssetMount::Game));
    REQUIRE(files.Ready());
    REQUIRE(files.AddDirectory("A"));
    REQUIRE(files.AddFile("A/Hero.rasset", sources.hero.View()));
    REQUIRE(files.AddFile("Base.rasset", sources.base.View()));
    test::NFailAllocator counting(env.allocator);
    AssetIndex index(counting, layout);
    REQUIRE(index.Rebuild(files, ReadOptions()));

    // 항목, 같은 id 진단, 새 참조 대상, 새 폴더가 함께 바뀐다.
    REQUIRE(files.AddDirectory("B"));
    REQUIRE(files.AddFile("B/Hero.rasset", sources.hero.View()));
    REQUIRE(files.AddFile("B/Hub.rasset", sources.hub.View()));
    REQUIRE(files.AddFile("B/Villain.rasset", sources.villain.View()));
    files.Remove("Base.rasset");
    const StringView changed[] = {"Base.rasset"};
    const StringView trees[] = {"B"};
    AssetIndexRefreshPaths paths;
    paths.files = changed;
    paths.subtrees = trees;
    AssetIndexRefresh plan(counting);
    REQUIRE(index.PrepareRefreshPaths(files, paths, ReadOptions(), plan));
    counting.FailOnAttempt(1);
    index.CommitRefresh(plan);
    const uint64 attempts = counting.Attempts();
    counting.DisableFailure();
    CHECK(attempts == 0);
    AssetIndex fresh(env.allocator, layout);
    REQUIRE(fresh.Rebuild(files, ReadOptions()));
    CHECK(SameIndex(fresh, index) && SameFolders(fresh, index));
}

} // namespace asset_index_update_tests_file
