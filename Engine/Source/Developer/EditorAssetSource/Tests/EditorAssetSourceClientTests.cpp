#include "EditorAssetSourceTestSupport.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetTestFixtures/BundleAssets.generated.h>
#include <AssetTestFixtures/BundleAssets.h>
#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 에디터 원천 client 시험이다(Docs/Design/AssetSystem 22.4절 5 "AS5d2 세부" — AS5d2a): handle·기록
// 표(새 기록·Pending 기록 붙기 — 다른 client 포함, Begin 순번이 이른 기록, 폐포의 Hard·bundle
// 구성원·처리기 판정의 Skip·Follow), Release(남은 handle·전부 놓으면 기록 버림), handle 칸 재사용과
// 세대, Status, Begin 오류 (없음·같은 id 둘·EditorOnly, 표 그대로), 조회
// 셋(FindByPath·AssetType·PrimaryInfo), Initialize 전· 다른 스레드, 할당 실패. 계약 위반 Fatal은
// EditorAssetSourceDeathTests.cpp다.
namespace rocks::test::editor_asset_source_client_tests_file {

using namespace rocks::editor_source_test;

constexpr uint64 ToolId = 2901;
constexpr uint64 LevelId = 2910;
constexpr uint64 BadId = 2911;
constexpr uint64 PlainId = 2912;
constexpr uint64 TwinId = 2914;
constexpr uint64 TwinOtherId = 2915;
constexpr uint64 LinkerId = 2916;

EditorAssetSourceStats Stats(const EditorAssetSource& source) noexcept {
    EditorAssetSourceStats stats;
    CHECK(source.Describe(stats));
    return stats;
}

// 상태별 기록 수와 handle 수를 본다.
bool Tables(const EditorAssetSource& source, usize handles, usize pending) noexcept {
    const EditorAssetSourceStats stats = Stats(source);
    return stats.handles == handles && stats.pendingRecords == pending &&
           stats.cookedRecords == 0 && stats.failedRecords == 0;
}

bool IsPending(const EditorAssetSourceClient& client, AssetPrepareHandle handle) noexcept {
    const AssetPrepareStatus status = client.Status(handle);
    return status.state == AssetPrepareState::Pending && status.error == ErrorCode::None;
}

// AssetId 텍스트다(태그 값).
struct IdText {
    IdText(Allocator& allocator, uint64 id) noexcept : text(allocator) {
        CHECK(text.TryAppendFormat("{}", FixedId(id)));
    }

    StringView View() const noexcept {
        return text.View();
    }

    StringBuilder<64> text;
};

// PrimaryAsset 장면이다: Maps/Level(규칙 안 — bundle Fx = Hero, Ui = Leaf·CycleA), Maps/Bad(규칙 안
// — 틀린 bundle 태그), Props/Plain(규칙 밖 — bundle 태그는 있다), Tools/Tool(EditorOnly 클래스),
// Twin·twin(같은 경로 키 둘).
bool AddPrimaryScene(SourceScene& scene) noexcept {
    Allocator& allocator = scene.env.allocator;
    const IdText leaf(allocator, LeafId);
    const IdText cycleA(allocator, CycleAId);
    const IdText hero(allocator, HeroId);
    const PackageTagInput levelTags[] = {
        {"Bundle.Fx", hero.View()}, {"Bundle.Ui", leaf.View()}, {"Bundle.Ui", cycleA.View()}};
    const PackageTagInput badTags[] = {{"Bundle.X", "nope"}};
    const PackageTagInput plainTags[] = {{"Bundle.Y", leaf.View()}};
    return scene.EnsureDirectory("Content/Maps") && scene.EnsureDirectory("Content/Props") &&
           scene.EnsureDirectory("Content/Tools") &&
           scene.AddAsset<TestAsset>("Content/Maps/Level.rasset", LevelId, levelTags) &&
           scene.AddAsset<TestAsset>("Content/Maps/Bad.rasset", BadId, badTags) &&
           scene.AddAsset<TestAsset>("Content/Props/Plain.rasset", PlainId, plainTags) &&
           scene.AddAsset<asset_fixture::EditorToolAsset>("Content/Tools/Tool.rasset", ToolId,
                                                          {}) &&
           scene.AddAsset<TestAsset>("Content/Twin.rasset", TwinId, {}) &&
           scene.AddAsset<TestAsset>("Content/twin.rasset", TwinOtherId, {}) &&
           scene.AddPrimaryRule("TestAsset", "/Game/Maps/") && scene.Reindex();
}

// 표: 새 기록, 폐포 안 에셋은 Pending 기록에 붙는다(다른 client도, 여럿이면 Begin 순번이 이른
// 것). Release는 남은 handle이 있으면 기록을 두고 모두 놓으면 버린다. 놓은 handle 칸은 다음 세대로
// 다시 쓴다.
TEST(EditorAssetSource_ClientTables) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-tables");
    REQUIRE(scene.ready);
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    auto first = source.CreateClient();
    auto second = source.CreateClient();
    REQUIRE(first && second);
    EditorAssetSourceClient& one = *first.Value();
    EditorAssetSourceClient& two = *second.Value();
    CHECK(Stats(source).clients == 2);
    CHECK(Tables(source, 0, 0));

    // Leaf 기록(순번 0)과 Hub 기록(순번 1 — Leaf 폐포에 Hub가 없다).
    auto leaf = one.Begin(FixedId(LeafId), LoadPriority::Low);
    REQUIRE(leaf);
    CHECK(leaf.Value().index == 0 && leaf.Value().generation == 1);
    auto hub = one.Begin(FixedId(HubId), LoadPriority::Normal);
    REQUIRE(hub);
    CHECK(Tables(source, 2, 2));
    // Villain은 Hub 폐포에 있다 — 다른 client의 기록에도 붙는다.
    auto villain = two.Begin(FixedId(VillainId), LoadPriority::High);
    REQUIRE(villain);
    CHECK(Tables(source, 3, 2));
    // Leaf는 두 기록 폐포에 다 있다 — Begin 순번이 이른 Leaf 기록에 붙는다.
    auto leafAgain = two.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leafAgain);
    CHECK(Tables(source, 4, 2));
    // Hard 폐포 끝(CycleA ↔ CycleB)도 Hub 기록에 붙는다.
    auto cycle = one.Begin(FixedId(CycleBId), LoadPriority::Low);
    REQUIRE(cycle);
    CHECK(Tables(source, 5, 2));
    for (const AssetPrepareHandle handle : {leaf.Value(), hub.Value(), cycle.Value()}) {
        CHECK(IsPending(one, handle));
    }

    CHECK(IsPending(two, villain.Value()) && IsPending(two, leafAgain.Value()));

    // 첫 Leaf handle을 놓아도 Leaf 기록은 남는다(두 번째 client의 handle).
    one.Release(leaf.Value());
    CHECK(Tables(source, 4, 2));
    two.Release(leafAgain.Value());
    CHECK(Tables(source, 3, 1));
    one.Release(hub.Value());
    one.Release(cycle.Value());
    CHECK(Tables(source, 1, 1));
    two.Release(villain.Value());
    CHECK(Tables(source, 0, 0));

    // 놓은 칸을 다시 쓴다(다음 세대 — 옛 handle과 다르다).
    auto reused = one.Begin(FixedId(HeroId), LoadPriority::Normal);
    REQUIRE(reused);
    CHECK(reused.Value().index < 5 && reused.Value().generation == 2);
    CHECK(Tables(source, 1, 1));
    // 다른 client의 handle이 남아 있어도 handle 없는 client는 파괴된다(나중에 만든 client 먼저).
    source.DestroyClient(two);
    CHECK(Stats(source).clients == 1);
    CHECK(Tables(source, 1, 1));
    one.Release(reused.Value());
    const EditorAssetSourceStats stats = Stats(source);
    CHECK(stats.preparations == 0 && stats.cookedPackages == 0 && stats.reusedPackages == 0 &&
          stats.lastRoot.IsNull());
    source.DestroyClient(one);
    CHECK(Stats(source).clients == 0);
}

// Hub의 Hard 의존 Leaf를 늘 Skip한다(AssetSystem 10.2절 "IG1c1 개정" — 준비 폐포 판정 시험).
class ClientSkipLeafProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override {
        (void)profile;
        return entry.id == FixedId(HubId) && dependency.asset == FixedId(LeafId)
                   ? CookDependencyRule::Skip
                   : CookDependencyRule::Default;
    }
};

// 준비 폐포는 대상 계산과 같은 처리기 판정을 쓴다(AssetSystem 10.2절 "IG1c1 개정"): 처리기가
// Hub의 Leaf 간선을 Skip하면 Leaf Begin은 Hub 기록에 붙지 않고 새 기록이다. 판정하지 않은 간선의
// Villain은 그대로 붙는다.
TEST(EditorAssetSource_ClientClosureClassifier) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-classifier");
    REQUIRE(scene.ready);
    ClientSkipLeafProcessor skipLeaf;
    REQUIRE(scene.project.processors.Register(IdOf<TestAsset>(), skipLeaf));
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    auto created = source.CreateClient();
    REQUIRE(created);
    EditorAssetSourceClient& client = *created.Value();

    auto hub = client.Begin(FixedId(HubId), LoadPriority::Normal);
    REQUIRE(hub);
    CHECK(Tables(source, 1, 1));
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    CHECK(Tables(source, 2, 2));
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    CHECK(Tables(source, 3, 2));
    for (const AssetPrepareHandle handle : {hub.Value(), leaf.Value(), villain.Value()}) {
        client.Release(handle);
    }

    CHECK(Tables(source, 0, 0));
    source.DestroyClient(client);
}

// Soft → target인 Linker(TestAsset)를 장면에 더하고 색인을 다시 만든다(원천 Initialize 전에).
bool AddSoftLinker(SourceScene& scene, uint64 target = LeafId) noexcept {
    RootRef<Package> package;
    ObjectRegistry& registry = *scene.env.source;
    const ObjectHandle linker = MakeAsset<TestAsset>(registry, LinkerId, package);
    TestAsset* value = Pointer<TestAsset>(registry, linker);
    if (value == nullptr || !value->soft.TryAssign(FixedId(target), "")) {
        return false;
    }

    const Array<uint8> bytes =
        Write(scene.env.allocator, registry, package.Handle(), EditorOptions());
    return !bytes.IsEmpty() && scene.project.files.AddFile("Content/Linker.rasset", bytes.View()) &&
           scene.Reindex();
}

// Linker의 Soft 의존 Leaf를 Follow한다(AssetSystem 10.2절 "IG1c1 개정" — 준비 폐포 판정 시험).
class ClientFollowLeafProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override {
        (void)profile;
        return entry.id == FixedId(LinkerId) && dependency.asset == FixedId(LeafId)
                   ? CookDependencyRule::Follow
                   : CookDependencyRule::Default;
    }
};

// Linker를 Begin한 뒤 other를 Begin해 기록 수가 pendingAfterOther인지 본다(모두 놓고 끝낸다).
bool JoinsLinker(SourceScene& scene, usize pendingAfterOther, uint64 other = LeafId) noexcept {
    EditorAssetSource source;
    if (!source.Initialize(scene.Config())) {
        return false;
    }

    auto created = source.CreateClient();
    if (!created) {
        return false;
    }

    EditorAssetSourceClient& client = *created.Value();
    auto linker = client.Begin(FixedId(LinkerId), LoadPriority::Normal);
    const bool linkerAlone = linker && Tables(source, 1, 1);
    auto second = client.Begin(FixedId(other), LoadPriority::Normal);
    const bool matched = linkerAlone && second && Tables(source, 2, pendingAfterOther);
    if (linker) {
        client.Release(linker.Value());
    }

    if (second) {
        client.Release(second.Value());
    }

    const bool released = Tables(source, 0, 0);
    source.DestroyClient(client);
    return matched && released;
}

// 원천은 Soft를 따라가지 않지만 처리기가 Follow한 Soft 대상은 준비 폐포에 든다(AssetSystem 10.2절
// "IG1c1 개정"): Leaf Begin이 Linker 기록에 붙는다. 처리기가 판정하지 않으면(기본) Leaf는 새
// 기록이다.
TEST(EditorAssetSource_ClientClosureFollow) {
    // 장면마다 env를 따로 둔다(같은 Linker id 패키지를 다시 만든다).
    {
        AssetEnv plainEnv;
        REQUIRE(plainEnv.Ready());
        SourceScene scene(plainEnv, "source-client-follow-default");
        REQUIRE(scene.ready && AddSoftLinker(scene));
        CHECK(JoinsLinker(scene, 2));
    }

    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-follow");
    REQUIRE(scene.ready && AddSoftLinker(scene));
    ClientFollowLeafProcessor followLeaf;
    REQUIRE(scene.project.processors.Register(IdOf<TestAsset>(), followLeaf));
    CHECK(JoinsLinker(scene, 1));
}

// Linker가 Hub를 거쳐 가게 하는 처리기다.
class ClientThroughHubProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile&,
                           const PackageDependencyEntry& dependency) const noexcept override {
        return entry.id == FixedId(LinkerId) && dependency.asset == FixedId(HubId)
                   ? CookDependencyRule::Through
                   : CookDependencyRule::Default;
    }
};

// 거쳐 가는 Hub는 준비 폐포에 없어 새 기록이고, Hub의 Hard 의존 Leaf는 폐포에 들어 Linker 기록에
// 붙는다.
TEST(EditorAssetSource_ClientClosureThrough) {
    for (const uint64 other : {HubId, LeafId}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        SourceScene scene(env, "source-client-through");
        REQUIRE((scene.ready && AddSoftLinker(scene, HubId)));
        ClientThroughHubProcessor throughHub;
        REQUIRE(scene.project.processors.Register(IdOf<TestAsset>(), throughHub));
        CHECK(JoinsLinker(scene, other == HubId ? 2 : 1, other));
    }
}

// Begin 오류는 표를 바꾸지 않는다: 색인에 없음 NotFound, 같은 id 파일 둘 AlreadyExists, EditorOnly
// 클래스 InvalidArgument. 같은 id 둘인 대상은 폐포에 넣지 않는다(Hero 기록은 된다). Initialize 전
// CreateClient·Describe는 InvalidArgument다.
TEST(EditorAssetSource_ClientBeginRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-rejects");
    REQUIRE(scene.ready);
    REQUIRE(AddPrimaryScene(scene));
    REQUIRE(scene.project.files.AddFile("Content/BaseCopy.rasset",
                                        scene.project.Copy("Content/Base.rasset").View()));
    REQUIRE(scene.Reindex());
    EditorAssetSource source;
    EditorAssetSourceStats stats;
    CHECK(source.CreateClient().Error() == ErrorCode::InvalidArgument);
    CHECK(source.Describe(stats).Error() == ErrorCode::InvalidArgument);
    REQUIRE(source.Initialize(scene.Config()));
    auto made = source.CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& client = *made.Value();
    CHECK(client.Begin(FixedId(NowhereId), LoadPriority::Normal).Error() == ErrorCode::NotFound);
    CHECK(client.Begin(FixedId(BaseId), LoadPriority::Normal).Error() == ErrorCode::AlreadyExists);
    CHECK(client.Begin(FixedId(ToolId), LoadPriority::Normal).Error() ==
          ErrorCode::InvalidArgument);
    // LoadPriority 값이 아닌 우선순위다.
    CHECK(client.Begin(FixedId(LeafId), static_cast<LoadPriority>(LoadPriorityCount)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(Tables(source, 0, 0));
    auto hero = client.Begin(FixedId(HeroId), LoadPriority::Normal);
    REQUIRE(hero);
    CHECK(Tables(source, 1, 1));
    // 틀린 bundle 태그는 폐포에서 건너뛴다(쿠킹이 답한다).
    auto bad = client.Begin(FixedId(BadId), LoadPriority::Normal);
    REQUIRE(bad);
    CHECK(Tables(source, 2, 2));
    client.Release(hero.Value());
    client.Release(bad.Value());
    source.DestroyClient(client);
}

// bundle 구성원: PrimaryAsset 기록의 폐포는 bundle 구성원과 그 Hard 폐포를 품는다(Ui → CycleA →
// CycleB, Fx → Hero → Base). 규칙 밖 에셋의 bundle 태그는 따르지 않는다(Plain → Leaf).
TEST(EditorAssetSource_ClientBundleClosure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-bundles");
    REQUIRE(scene.ready);
    REQUIRE(AddPrimaryScene(scene));
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    auto made = source.CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& client = *made.Value();
    auto level = client.Begin(FixedId(LevelId), LoadPriority::Normal);
    REQUIRE(level);
    Array<AssetPrepareHandle> attached(env.allocator);
    for (const uint64 id : {LeafId, CycleAId, CycleBId, HeroId, BaseId}) {
        auto handle = client.Begin(FixedId(id), LoadPriority::Normal);
        REQUIRE(handle);
        REQUIRE(attached.TryPushBack(handle.Value()));
    }

    CHECK(Tables(source, 6, 1));
    // Hub·Villain은 폐포 밖이다(새 기록).
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    CHECK(Tables(source, 7, 2));
    // Plain은 규칙 밖이라 bundle을 따르지 않는다 — Level 기록을 다 놓은 뒤의 Leaf는 Plain 기록에
    // 붙지 않고 새 기록이다(Plain 폐포에 Leaf가 없다).
    auto plain = client.Begin(FixedId(PlainId), LoadPriority::Normal);
    REQUIRE(plain);
    CHECK(Tables(source, 8, 3));
    client.Release(level.Value());
    for (const AssetPrepareHandle handle : attached) {
        client.Release(handle);
    }

    CHECK(Tables(source, 2, 2));
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    CHECK(Tables(source, 3, 3));
    for (const AssetPrepareHandle handle : {villain.Value(), plain.Value(), leaf.Value()}) {
        client.Release(handle);
    }

    CHECK(Tables(source, 0, 0));
    source.DestroyClient(client);
}

// 조회 셋: FindByPath(대소문자 다른 경로도 같은 키, 형식 위반 InvalidArgument, 없음 NotFound, 같은
// 경로 키 둘 AlreadyExists), AssetType(EditorOnly 클래스도 답, 없음 NotFound, 같은 id 둘
// AlreadyExists), PrimaryInfo(bundle 이름 순·구성원 id 순, 규칙 밖 primary 거짓, 틀린 bundle 태그
// CorruptData, 오류면 out 빔).
TEST(EditorAssetSource_ClientQueries) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-queries");
    REQUIRE(scene.ready);
    REQUIRE(AddPrimaryScene(scene));
    REQUIRE(scene.project.files.AddFile("Content/BaseCopy.rasset",
                                        scene.project.Copy("Content/Base.rasset").View()));
    REQUIRE(scene.Reindex());
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    auto made = source.CreateClient();
    REQUIRE(made);
    const EditorAssetSourceClient& client = *made.Value();

    auto level = client.FindByPath("/Game/Maps/Level");
    REQUIRE(level);
    CHECK(level.Value() == FixedId(LevelId));
    auto lower = client.FindByPath("/game/maps/level");
    REQUIRE(lower);
    CHECK(lower.Value() == FixedId(LevelId));
    CHECK(client.FindByPath("Game/Maps/Level").Error() == ErrorCode::InvalidArgument);
    CHECK(client.FindByPath("").Error() == ErrorCode::InvalidArgument);
    CHECK(client.FindByPath("/Game/Maps/Nope").Error() == ErrorCode::NotFound);
    CHECK(client.FindByPath("/Game/Twin").Error() == ErrorCode::AlreadyExists);

    auto levelType = client.AssetType(FixedId(LevelId));
    auto toolType = client.AssetType(FixedId(ToolId));
    REQUIRE(levelType && toolType);
    CHECK(levelType.Value() == IdOf<TestAsset>());
    CHECK(toolType.Value() == IdOf<asset_fixture::EditorToolAsset>());
    CHECK(client.AssetType(FixedId(NowhereId)).Error() == ErrorCode::NotFound);
    CHECK(client.AssetType(FixedId(BaseId)).Error() == ErrorCode::AlreadyExists);

    AssetPrimaryInfo info(env.allocator);
    REQUIRE(client.PrimaryInfo(FixedId(LevelId), info));
    CHECK(info.primary);
    REQUIRE(info.bundles.Size() == 2);
    CHECK(info.bundles[0].name.View() == "Fx" && info.bundles[1].name.View() == "Ui");
    REQUIRE(info.bundles[0].members.Size() == 1 && info.bundles[1].members.Size() == 2);
    CHECK(info.bundles[0].members[0] == FixedId(HeroId));
    CHECK(info.bundles[1].members[0] == FixedId(LeafId) &&
          info.bundles[1].members[1] == FixedId(CycleAId));
    // 규칙 밖은 primary 거짓이고 bundle이 없다(out은 먼저 비운다).
    REQUIRE(client.PrimaryInfo(FixedId(PlainId), info));
    CHECK(!info.primary && info.bundles.IsEmpty());
    // 실패하면 out이 빈다.
    REQUIRE(client.PrimaryInfo(FixedId(LevelId), info));
    CHECK(client.PrimaryInfo(FixedId(BadId), info).Error() == ErrorCode::CorruptData);
    CHECK(!info.primary && info.bundles.IsEmpty());
    REQUIRE(client.PrimaryInfo(FixedId(LevelId), info));
    CHECK(client.PrimaryInfo(FixedId(NowhereId), info).Error() == ErrorCode::NotFound);
    CHECK(!info.primary && info.bundles.IsEmpty());
    CHECK(client.PrimaryInfo(FixedId(BaseId), info).Error() == ErrorCode::AlreadyExists);
    source.DestroyClient(*made.Value());
}

// 규칙이 없어도 PrimaryAsset인 타입이다(AssetSystem 10.2절 "AB6a 개정").
class ClientAlwaysPrimaryProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    bool AlwaysPrimary(const TargetProfile& profile) const noexcept override {
        return !profile.graphicsBackends.IsEmpty();
    }
};

bool SameIds(const Array<AssetId>& found, Span<const uint64> expected) noexcept {
    if (found.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (found[index] != FixedId(expected[index])) {
            return false;
        }
    }

    return true;
}

// 목록은 규칙에 맞는 것을 id 순으로 앞 내용 뒤에 붙인다. 기반 타입으로 물으면 파생도 준다.
TEST(EditorAssetSource_ClientListsPrimaryAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-list");
    REQUIRE(scene.ready && AddPrimaryScene(scene));
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    auto made = source.CreateClient();
    REQUIRE(made);
    const EditorAssetSourceClient& client = *made.Value();
    Array<AssetId> found(env.allocator);
    REQUIRE(found.TryPushBack(FixedId(1)));
    REQUIRE(client.ListPrimaryAssets(IdOf<TestAsset>(), found));
    const uint64 expected[] = {1, LevelId, BadId};
    CHECK(SameIds(found, expected));
    REQUIRE(client.ListPrimaryAssets(IdOf<asset_fixture::EditorToolAsset>(), found));
    CHECK(SameIds(found, expected));
    CHECK(client.ListPrimaryAssets(TypeId{}, found).Error() == ErrorCode::InvalidArgument);

    Array<AssetId> derived(env.allocator);
    REQUIRE(client.ListPrimaryAssets(TypeIdOf<Asset>(), derived));
    const uint64 both[] = {LevelId, BadId};
    CHECK(SameIds(derived, both));

    test::NFailAllocator failing(env.allocator);
    Array<AssetId> none(failing);
    failing.FailOnAttempt(1);
    CHECK(client.ListPrimaryAssets(IdOf<TestAsset>(), none).Error() == ErrorCode::OutOfMemory);
    CHECK(none.IsEmpty());
    source.DestroyClient(*made.Value());
}

// 처리기가 늘 PrimaryAsset이라고 답한 타입은 규칙 밖에서도 나온다. 같은 id의 파일이 둘이면 뺀다.
TEST(EditorAssetSource_ClientListsAlwaysPrimaryTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-list-always");
    REQUIRE(scene.ready && AddPrimaryScene(scene));
    REQUIRE(scene.project.files.AddFile("Content/TwinCopy.rasset",
                                        scene.project.Copy("Content/Twin.rasset").View()) &&
            scene.Reindex());
    ClientAlwaysPrimaryProcessor always;
    REQUIRE(scene.project.processors.Register(IdOf<TestAsset>(), always));
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    auto made = source.CreateClient();
    REQUIRE(made);
    Array<AssetId> found(env.allocator);
    REQUIRE(made.Value()->ListPrimaryAssets(IdOf<TestAsset>(), found));
    bool sorted = true;
    bool hasPlain = false;
    bool hasTwin = false;
    for (usize index = 0; index < found.Size(); ++index) {
        sorted = sorted && (index == 0 || GuidLess(found[index - 1].value, found[index].value));
        hasPlain = hasPlain || found[index] == FixedId(PlainId);
        hasTwin = hasTwin || found[index] == FixedId(TwinId);
    }

    CHECK(sorted && hasPlain && !hasTwin && found.Size() > 2);
    AssetPrimaryInfo info(env.allocator);
    REQUIRE(made.Value()->PrimaryInfo(FixedId(PlainId), info));
    CHECK(info.primary);
    source.DestroyClient(*made.Value());
}

// 다른 스레드: Result를 돌려주는 원천·client 함수는 WrongThread다(PrimaryInfo는 out을 비운다). 표는
// 그대로다.
TEST(EditorAssetSource_ClientWrongThread) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-thread");
    REQUIRE(scene.ready);
    REQUIRE(AddPrimaryScene(scene));
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    auto made = source.CreateClient();
    REQUIRE(made);
    struct OffThread {
        EditorAssetSource* source = nullptr;
        EditorAssetSourceClient* client = nullptr;
        AssetPrimaryInfo* info = nullptr;
        ErrorCode create = ErrorCode::None;
        ErrorCode describe = ErrorCode::None;
        ErrorCode begin = ErrorCode::None;
        ErrorCode find = ErrorCode::None;
        ErrorCode type = ErrorCode::None;
        ErrorCode primary = ErrorCode::None;
        ErrorCode list = ErrorCode::None;
        Array<AssetId>* listed = nullptr;
    };

    AssetPrimaryInfo info(env.allocator);
    REQUIRE(info.bundles.TryEmplaceBack(env.allocator));
    info.primary = true;
    OffThread off;
    off.source = &source;
    off.client = made.Value();
    off.info = &info;
    Array<AssetId> listed(env.allocator);
    off.listed = &listed;
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<OffThread*>(context);
                    EditorAssetSourceStats stats;
                    state.create = state.source->CreateClient().Error();
                    state.describe = state.source->Describe(stats).Error();
                    state.begin =
                        state.client->Begin(FixedId(LeafId), LoadPriority::Normal).Error();
                    state.find = state.client->FindByPath("/Game/Leaf").Error();
                    state.type = state.client->AssetType(FixedId(LeafId)).Error();
                    state.primary =
                        state.client->PrimaryInfo(FixedId(LevelId), *state.info).Error();
                    state.list =
                        state.client->ListPrimaryAssets(IdOf<TestAsset>(), *state.listed).Error();
                },
                &off) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    for (const ErrorCode error :
         {off.create, off.describe, off.begin, off.find, off.type, off.primary, off.list}) {
        CHECK(error == ErrorCode::WrongThread);
    }

    CHECK(!info.primary && info.bundles.IsEmpty() && listed.IsEmpty());
    CHECK(Stats(source).clients == 1);
    CHECK(Tables(source, 0, 0));
    source.DestroyClient(*made.Value());
}

// 할당 실패: CreateClient·Begin(새 기록 — 폐포·bundle, 붙기)·PrimaryInfo의 모든 할당 지점이
// OutOfMemory이고 표는 그대로다. 지나면 기준 결과다.
TEST(EditorAssetSource_ClientAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-oom");
    REQUIRE(scene.ready);
    REQUIRE(AddPrimaryScene(scene));
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    EditorAssetSource source;
    REQUIRE(source.Initialize(config));

    uint32 failures = 0;
    EditorAssetSourceClient* client = nullptr;
    for (uint64 attempt = 1; client == nullptr; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made = source.CreateClient();
        failing.DisableFailure();
        if (made) {
            client = made.Value();
            break;
        }

        CHECK(made.Error() == ErrorCode::OutOfMemory);
        CHECK(Stats(source).clients == 0);
        ++failures;
        REQUIRE(attempt < 1000);
    }

    CHECK(failures > 0);
    // 새 기록(폐포·bundle)과 그 기록에 붙는 Begin.
    const uint64 begins[] = {LevelId, CycleBId, HubId};
    Array<AssetPrepareHandle> handles(env.allocator);
    for (usize at = 0; at < 3; ++at) {
        failures = 0;
        const usize pendingBefore = Stats(source).pendingRecords;
        for (uint64 attempt = 1;; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto begun = client->Begin(FixedId(begins[at]), LoadPriority::Normal);
            failing.DisableFailure();
            if (begun) {
                REQUIRE(handles.TryPushBack(begun.Value()));
                break;
            }

            CHECK(begun.Error() == ErrorCode::OutOfMemory);
            CHECK(Stats(source).handles == at);
            CHECK(Stats(source).pendingRecords == pendingBefore);
            ++failures;
            REQUIRE(attempt < 10000);
        }

        // 첫 Begin은 표 칸·폐포를 할당한다(붙기는 이미 잡은 용량을 쓸 수 있다).
        if (at == 0) {
            CHECK(failures > 0);
        }
    }

    const usize records = 2;
    CHECK(Tables(source, 3, records));
    failures = 0;
    // out도 실패하는 allocator로 둬서 호출자 쪽 복사 실패도 본다.
    AssetPrimaryInfo info(failing);
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto filled = client->PrimaryInfo(FixedId(LevelId), info);
        failing.DisableFailure();
        if (filled) {
            CHECK(info.primary && info.bundles.Size() == 2);
            break;
        }

        CHECK(filled.Error() == ErrorCode::OutOfMemory);
        CHECK(!info.primary && info.bundles.IsEmpty());
        ++failures;
        REQUIRE(attempt < 1000);
    }

    CHECK(failures > 0);
    // Release는 할당하지 않는다(남은 handle이 있는 기록·전부 놓아 버리는 기록 모두 — AssetManager가
    // 실패 경로에서 부른다). 첫 할당을 실패로 두고 할당 시도가 없음을 본다.
    failing.FailOnAttempt(1);
    client->Release(handles[1]);
    CHECK(Tables(source, 2, 2));
    client->Release(handles[0]);
    CHECK(Tables(source, 1, 1));
    client->Release(handles[2]);
    CHECK(Tables(source, 0, 0));
    CHECK(failing.Attempts() == 0);
    failing.DisableFailure();
    source.DestroyClient(*client);
}

} // namespace rocks::test::editor_asset_source_client_tests_file
