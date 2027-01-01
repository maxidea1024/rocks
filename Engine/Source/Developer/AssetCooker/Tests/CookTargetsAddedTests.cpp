#include "CookTestSupport.h"

#include <Base/InitializerList.h>
#include <AssetCooker/CookKeys.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ContentHashing/ContentHasher.h>

// 저장하지 않은 의존의 시험이다(Docs/Design/SparksRelease.ko.md 4.1절, 색인에서 유도한 것은
// Docs/Design/AssetSystem 10.7절): 처리기가 더한 Hard 의존은 저장한 Hard처럼 대상이 되고(그
// 너머도), 없거나 쿠킹에서 뺀 에셋이면 오류이며, 쿠킹 키에 든다. 함께 싣는 Sparks 프로그램의
// 에셋은 전체·부분 쿠킹 모두 뿌리다.
using namespace rocks;

namespace cook_targets_added_tests_file {

using namespace rocks::cook_test;

namespace {

constexpr StringView UseTagKey = "Use.Asset";

// 태그 `Use.Asset`(값 = AssetId 표준 문자열)의 에셋을 Hard로 더하는 처리기다. 쿠커가 정리하는지
// 보도록 빈 id·자기·같은 id 두 번을 함께 준다.
class UseProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x5553455052434553ull, 1}, Guid{0x5553455052434553ull, 2}};
    }

    Result<void> AppendCookDependencies(const AssetIndexEntry& entry,
                                        Array<AssetId>& out) const noexcept override {
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        if (!enabled) {
            return Result<void>::Success();
        }

        if (!out.TryPushBack(entry.id) || !out.TryPushBack(AssetId{})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const PackageTag& tag : entry.tags) {
            if (tag.key.View() != UseTagKey) {
                continue;
            }

            auto id = AssetId::TryParse(tag.value.View());
            if (!id || !out.TryPushBack(id.Value()) || !out.TryPushBack(id.Value())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override {
        (void)entry;
        (void)profile;
        return dependency.asset == through ? CookDependencyRule::Through
                                           : CookDependencyRule::Default;
    }

    // 거쳐 가기만 할 에셋이다.
    AssetId through{};
    bool enabled = true;
    ErrorCode failure = ErrorCode::None;
};

// 장면: L(Maps/L — Hard → H, 태그 = B·A·H), A(Lit/A — 태그 = C), B·C·H, P(Other/P — 프로그램만
// 쓴다, Hard → C), 없는 Gone, 쿠킹에서 뺀 N(Never/N), 같은 id 파일 둘 D. L과 A만 시험 처리기
// 타입이다. M(Broken/M)은 태그 = Gone·N이다. R(Pass/R)은 Hard → A, 태그 = B다.
constexpr uint64 LevelId = 800;
constexpr uint64 FirstId = 801;
constexpr uint64 SecondId = 802;
constexpr uint64 ThirdId = 803;
constexpr uint64 HardId = 804;
constexpr uint64 ProgramId = 805;
constexpr uint64 GoneId = 806;
constexpr uint64 NeverId = 807;
constexpr uint64 TwiceId = 808;
constexpr uint64 BrokenId = 809;
constexpr uint64 PassId = 810;
const uint64 TextIds[] = {FirstId, SecondId, ThirdId, HardId, GoneId, NeverId};
const Dep LevelDeps[] = {{HardId, K::Hard}};
const Dep ProgramDeps[] = {{ThirdId, K::Hard}};
const Dep PassDeps[] = {{FirstId, K::Hard}};

struct AddedScene {
    explicit AddedScene(AssetEnv& sceneEnv, bool withEngine = false) noexcept
        : ids(sceneEnv.allocator, TextIds), scene(sceneEnv, withEngine),
          table(sceneEnv.allocator, sceneEnv.types, fallback), profile(sceneEnv.allocator) {
        const PackageTagInput levelTags[] = {
            {UseTagKey, ids(SecondId)}, {UseTagKey, ids(FirstId)}, {UseTagKey, ids(HardId)}};
        const PackageTagInput firstTags[] = {{UseTagKey, ids(ThirdId)}};
        const PackageTagInput brokenTags[] = {{UseTagKey, ids(GoneId)}, {UseTagKey, ids(NeverId)}};
        const PackageTagInput passTags[] = {{UseTagKey, ids(SecondId)}};
        const Node game[] = {{"Maps/L.rasset", LevelId, NodeType::Test, LevelDeps, levelTags},
                             {"Lit/A.rasset", FirstId, NodeType::Test, {}, firstTags},
                             {"Lit/B.rasset", SecondId, NodeType::Base},
                             {"Lit/C.rasset", ThirdId, NodeType::Base},
                             {"Lit/H.rasset", HardId, NodeType::Base},
                             {"Other/P.rasset", ProgramId, NodeType::Base, ProgramDeps},
                             {"Never/N.rasset", NeverId, NodeType::Base},
                             {"Dup/One.rasset", TwiceId, NodeType::Base},
                             {"Dup/Two.rasset", TwiceId, NodeType::Base},
                             {"Broken/M.rasset", BrokenId, NodeType::Test, {}, brokenTags},
                             {"Pass/R.rasset", PassId, NodeType::Test, PassDeps, passTags}};
        const Node source[] = {
            {"Project/Content/Maps/L.rasset", LevelId, NodeType::Test, LevelDeps, levelTags},
            {"Project/Content/Lit/A.rasset", FirstId, NodeType::Test, {}, firstTags},
            {"Project/Content/Lit/B.rasset", SecondId, NodeType::Base},
            {"Project/Content/Lit/C.rasset", ThirdId, NodeType::Base},
            {"Project/Content/Lit/H.rasset", HardId, NodeType::Base}};
        ready = ids.ready &&
                (withEngine ? scene.Build(source)
                            : scene.Build(game) && Push(scene.settings.alwaysCook, "/Game/Maps/") &&
                                  Push(scene.settings.neverCook, "/Game/Never/")) &&
                table.Register(IdOf<TestAsset>(), uses) && profile.id.TryAssign("Windows");
    }

    CookTargetRequest Request(Span<const StringView> paths = {}) noexcept {
        CookTargetRequest request = scene.Request(paths);
        request.processors = &table;
        request.profile = &profile;
        return request;
    }

    IdTexts ids;
    CookScene scene;
    DefaultCookProcessor fallback;
    UseProcessor uses;
    CookProcessorTable table;
    TargetProfile profile;
    bool ready = false;
};

constexpr StringView NeedTagKey = "Need.Name";
constexpr StringView ProvideTagKey = "Provide.Name";

// 색인에서 유도한 의존만 더하는 처리기다(Docs/Design/AssetSystem 10.7절): 태그 `Need.Name`의
// 값마다 색인에서 태그 `Provide.Name`이 같은 에셋을 모두 더한다.
class IndexProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x494E444558505243ull, 1}, Guid{0x494E444558505243ull, 2}};
    }

    Result<void> AppendIndexedCookDependencies(const AssetIndexEntry& entry,
                                               const AssetIndex& index,
                                               Array<AssetId>& out) const noexcept override {
        if (failure != ErrorCode::None) {
            return Result<void>::Failure(failure);
        }

        for (const PackageTag& tag : entry.tags) {
            if (tag.key.View() != NeedTagKey) {
                continue;
            }

            Array<const AssetIndexEntry*> found(out.GetAllocator());
            if (auto listed = index.FindByTag(ProvideTagKey, tag.value.View(), found); !listed) {
                return listed;
            }

            for (const AssetIndexEntry* const provider : found) {
                if (!out.TryPushBack(provider->id)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        return Result<void>::Success();
    }

    ErrorCode failure = ErrorCode::None;
};

// 장면: Q(Need/Q — 태그 Need = alpha, Hard → E), E·F(Provide = alpha), G(Provide = beta). Q만 시험
// 처리기 타입이다.
constexpr uint64 NeedId = 820;
constexpr uint64 EastId = 821;
constexpr uint64 FarId = 822;
constexpr uint64 GammaId = 823;
const Dep NeedDeps[] = {{EastId, K::Hard}};

struct IndexScene {
    explicit IndexScene(AssetEnv& sceneEnv) noexcept
        : scene(sceneEnv), table(sceneEnv.allocator, sceneEnv.types, fallback),
          profile(sceneEnv.allocator) {
        const PackageTagInput needTags[] = {{NeedTagKey, "alpha"}};
        const PackageTagInput alphaTags[] = {{ProvideTagKey, "alpha"}};
        const PackageTagInput betaTags[] = {{ProvideTagKey, "beta"}};
        const Node game[] = {{"Need/Q.rasset", NeedId, NodeType::Test, NeedDeps, needTags},
                             {"Lit/E.rasset", EastId, NodeType::Base, {}, alphaTags},
                             {"Lit/F.rasset", FarId, NodeType::Base, {}, alphaTags},
                             {"Lit/G.rasset", GammaId, NodeType::Base, {}, betaTags}};
        ready = scene.Build(game) && table.Register(IdOf<TestAsset>(), finds) &&
                profile.id.TryAssign("Windows");
    }

    CookTargetRequest Request(Span<const StringView> paths) noexcept {
        CookTargetRequest request = scene.Request(paths);
        request.processors = &table;
        request.profile = &profile;
        return request;
    }

    CookScene scene;
    DefaultCookProcessor fallback;
    IndexProcessor finds;
    CookProcessorTable table;
    TargetProfile profile;
    bool ready = false;
};

bool AddedAre(const CookTargetSet& set, uint64 id, Span<const uint64> expected) noexcept {
    const CookTarget* target = TargetOf(set, id);
    return target != nullptr && SameIds(target->added, expected);
}

// targets의 쿠킹 키다(실패하면 빈 집합).
bool KeysOf(AddedScene& scene, const CookTargetSet& targets, CookKeySet& out) noexcept {
    CookKeyRequest request;
    request.index = &scene.scene.index;
    request.files = &scene.scene.files;
    request.types = &scene.scene.env.types;
    request.processors = &scene.table;
    request.targets = &targets;
    request.profileSettings = ContentHasher::Hash(Span<const uint8>());
    return ComputeCookKeys(scene.scene.env.allocator, request, out).IsOk();
}

const CookKey* KeyOf(const CookKeySet& set, uint64 id) noexcept {
    for (const CookKey& key : set.keys) {
        if (key.asset == FixedId(id) && key.hasKey) {
            return &key;
        }
    }

    return nullptr;
}

} // namespace

// 더한 의존은 대상이 되고 그 대상이 더한 것도 따라간다. added는 AssetId 순이고 빈 id·자기·중복·
// 이미 저장한 Hard가 없다. 처리기가 더하지 않으면 저장한 의존만이다. 처리기 표가 없어도 그렇다.
TEST(CookTargets_AddedDependencies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AddedScene scene(env);
    REQUIRE(scene.ready);
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    const uint64 everything[] = {LevelId, FirstId, SecondId, ThirdId, HardId};
    const uint64 level[] = {FirstId, SecondId};
    const uint64 first[] = {ThirdId};
    CHECK(SameTargets(out, everything) && out.diagnostics.IsEmpty() && out.excluded.IsEmpty());
    CHECK(AddedAre(out, LevelId, level) && AddedAre(out, FirstId, first));
    CHECK(AddedAre(out, SecondId, {}) && AddedAre(out, HardId, {}));

    const uint64 saved[] = {LevelId, HardId};
    REQUIRE(ComputeCookTargets(env.allocator, scene.scene.Request(), out));
    CHECK(SameTargets(out, saved) && AddedAre(out, LevelId, {}));
    scene.uses.enabled = false;
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), out));
    CHECK(SameTargets(out, saved) && AddedAre(out, LevelId, {}));

    // 처리기의 오류는 함수의 실패다.
    scene.uses.failure = ErrorCode::OutOfMemory;
    CHECK(ComputeCookTargets(env.allocator, scene.Request(), out).Error() ==
          ErrorCode::OutOfMemory);
}

// 거쳐 가는 에셋(CookDependencyRule::Through)은 대상이 아니지만 처리기가 그 에셋에 더한 의존은
// 대상이다. 그 간선은 다른 대상의 added에 섞이지 않는다(A의 id가 R보다 작다).
TEST(CookTargets_AddedDependenciesThrough) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AddedScene scene(env);
    REQUIRE(scene.ready);
    const StringView paths[] = {"/Game/Pass/R"};
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(paths), out));
    const uint64 plain[] = {FirstId, SecondId, ThirdId, PassId};
    const uint64 root[] = {SecondId};
    const uint64 first[] = {ThirdId};
    CHECK(SameTargets(out, plain) && out.diagnostics.IsEmpty());
    CHECK(AddedAre(out, PassId, root) && AddedAre(out, FirstId, first));

    scene.uses.through = FixedId(FirstId);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(paths), out));
    const uint64 passed[] = {SecondId, ThirdId, PassId};
    CHECK(SameTargets(out, passed) && out.diagnostics.IsEmpty());
    CHECK(AddedAre(out, PassId, root) && AddedAre(out, ThirdId, {}));
}

// 더한 의존이 색인에 없으면 MissingDependency, 쿠킹에서 뺀 에셋이면 NeverCookReferenced 오류다
// (저장한 Hard와 같다 — 경고가 아니다).
TEST(CookTargets_AddedDependencyErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AddedScene scene(env);
    REQUIRE(scene.ready);
    CookTargetSet out(env.allocator);
    const StringView paths[] = {"/Game/Broken/M"};
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(paths), out));
    const ExpectedDiagnostic expected[] = {{C::MissingDependency, false, BrokenId, GoneId, 0},
                                           {C::NeverCookReferenced, false, BrokenId, NeverId, 0}};
    CHECK(out.HasErrors() && SameDiagnostics(out.diagnostics, expected));
}

// 더한 의존은 cookKey에 든다: 더한 대상의 내용이 바뀌면 참조자의 cookKey가 바뀌고 build key는
// 그대로다. 더하지 않으면 바뀌지 않는다.
TEST(CookTargets_AddedDependencyKeys) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AddedScene scene(env);
    REQUIRE(scene.ready);
    CookTargetSet with(env.allocator);
    CookTargetSet without(env.allocator);
    CookKeySet withKeys(env.allocator);
    CookKeySet withoutKeys(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), with));
    scene.uses.enabled = false;
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), without));
    scene.uses.enabled = true;
    REQUIRE(KeysOf(scene, with, withKeys) && KeysOf(scene, without, withoutKeys));
    const CookKey* before = KeyOf(withKeys, LevelId);
    const CookKey* plain = KeyOf(withoutKeys, LevelId);
    REQUIRE(before != nullptr && plain != nullptr);
    CHECK(before->cookKey != plain->cookKey && before->buildKey == plain->buildKey);

    // 두 단계 아래의 C를 바꾼다(L → A → C — 둘 다 더한 간선이다).
    const PackageTagInput changed[] = {{"Changed", "1"}};
    REQUIRE(scene.scene.Replace({"Lit/C.rasset", ThirdId, NodeType::Base, {}, changed}));
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(), with));
    CookKeySet after(env.allocator);
    REQUIRE(KeysOf(scene, with, after));
    const CookKey* level = KeyOf(after, LevelId);
    const CookKey* second = KeyOf(after, SecondId);
    const CookKey* secondBefore = KeyOf(withKeys, SecondId);
    REQUIRE(level != nullptr && second != nullptr && secondBefore != nullptr);
    CHECK(level->cookKey != before->cookKey && level->buildKey == before->buildKey);
    CHECK(second->cookKey == secondBefore->cookKey);
}

// 색인에서 유도한 의존(AppendIndexedCookDependencies — AssetSystem 10.7절)은 더한 의존과 같다:
// 대상이 되고 added에 들며(저장한 Hard E는 빠진다) 쿠킹 키에 든다. 색인이 바뀌어 더하는 집합이
// 바뀌면 cookKey가 바뀐다. 처리기 오류는 함수 실패다.
TEST(CookTargets_IndexedDependencies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    IndexScene scene(env);
    REQUIRE(scene.ready);
    const StringView paths[] = {"/Game/Need/Q"};
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(paths), out));
    const uint64 targets[] = {NeedId, EastId, FarId};
    const uint64 added[] = {FarId};
    CHECK(SameTargets(out, targets) && out.diagnostics.IsEmpty());
    CHECK(AddedAre(out, NeedId, added));

    CookKeyRequest keys;
    keys.index = &scene.scene.index;
    keys.files = &scene.scene.files;
    keys.types = &scene.scene.env.types;
    keys.processors = &scene.table;
    keys.targets = &out;
    keys.profileSettings = ContentHasher::Hash(Span<const uint8>());
    CookKeySet before(env.allocator);
    REQUIRE(ComputeCookKeys(env.allocator, keys, before));
    const CookKey* first = KeyOf(before, NeedId);
    REQUIRE(first != nullptr);

    // G가 alpha를 내놓으면 Q가 G도 더한다(Q의 내용은 그대로).
    const PackageTagInput alphaTags[] = {{ProvideTagKey, "alpha"}};
    REQUIRE(scene.scene.Replace({"Lit/G.rasset", GammaId, NodeType::Base, {}, alphaTags}));
    CookTargetSet grown(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, scene.Request(paths), grown));
    const uint64 grownTargets[] = {NeedId, EastId, FarId, GammaId};
    const uint64 grownAdded[] = {FarId, GammaId};
    CHECK(SameTargets(grown, grownTargets) && AddedAre(grown, NeedId, grownAdded));
    keys.targets = &grown;
    CookKeySet after(env.allocator);
    REQUIRE(ComputeCookKeys(env.allocator, keys, after));
    const CookKey* second = KeyOf(after, NeedId);
    REQUIRE(second != nullptr);
    CHECK(second->cookKey != first->cookKey && second->buildKey == first->buildKey);

    scene.finds.failure = ErrorCode::OutOfMemory;
    CHECK(ComputeCookTargets(env.allocator, scene.Request(paths), out).Error() ==
          ErrorCode::OutOfMemory);
}

// 프로그램의 에셋은 전체·부분 쿠킹 모두 뿌리이고 의존도 따라간다. 색인에 없음·같은 id 둘·쿠킹에서
// 뺀 에셋은 그 에셋의 오류다.
TEST(CookTargets_ProgramAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AddedScene scene(env);
    REQUIRE(scene.ready);
    scene.uses.enabled = false;
    CookTargetSet out(env.allocator);
    const AssetId good[] = {FixedId(ProgramId)};
    CookTargetRequest request = scene.Request();
    request.programAssets = good;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 full[] = {LevelId, ThirdId, HardId, ProgramId};
    CHECK(SameTargets(out, full) && out.diagnostics.IsEmpty());

    const StringView paths[] = {"/Game/Lit/B"};
    request = scene.Request(paths);
    request.programAssets = good;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 partial[] = {SecondId, ThirdId, ProgramId};
    CHECK(SameTargets(out, partial) && out.diagnostics.IsEmpty());

    const AssetId bad[] = {FixedId(GoneId), FixedId(NeverId), FixedId(TwiceId)};
    request.programAssets = bad;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const ExpectedDiagnostic expected[] = {{C::MissingDependency, false, GoneId, 0, 0},
                                           {C::NeverCookReferenced, false, NeverId, 0, 0},
                                           {C::DuplicateAssetId, false, TwiceId, 0, 0}};
    CHECK(SameDiagnostics(out.diagnostics, expected));
}

// 에디터 원천 모드도 더한 의존을 따라간다. 프로그램 에셋은 받지 않는다(InvalidArgument).
TEST(CookTargets_AddedDependenciesEditorSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AddedScene scene(env, true);
    REQUIRE(scene.ready);
    const StringView paths[] = {"/Game/Maps/L"};
    CookTargetRequest request = scene.Request(paths);
    request.mode = CookTargetMode::EditorSource;
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    const uint64 everything[] = {LevelId, FirstId, SecondId, ThirdId, HardId};
    CHECK(SameTargets(out, everything) && out.diagnostics.IsEmpty());

    const AssetId program[] = {FixedId(SecondId)};
    request.programAssets = program;
    CHECK(ComputeCookTargets(env.allocator, request, out).Error() == ErrorCode::InvalidArgument);
    CHECK(out.targets.IsEmpty());
}

// 부분 쿠킹이 지난 Sparks 프로그램을 이어받으려면 사라진 에셋이 없어야 한다. 새 프로그램을 주거나
// 지난 쿠킹에 프로그램이 없으면 상관없다.
TEST(CookTargets_KeptProgramNeedsItsAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AddedScene added(env);
    REQUIRE(added.ready);
    CookedManifest existing(env.allocator);
    for (const uint64 id : {HardId, GoneId}) {
        CookedManifestEntry entry(env.allocator);
        entry.asset = FixedId(id);
        REQUIRE(existing.entries.TryPushBack(Move(entry)));
    }

    const StringView paths[] = {"/Game/Lit/B"};
    CookTargetRequest request = added.Request(paths);
    request.existing = &existing;
    request.keepsScriptPrograms = true;
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    REQUIRE(out.removed.Size() == 1);
    CHECK(out.diagnostics.IsEmpty());

    CookedManifestArtifact program(env.allocator);
    program.kind = CookArtifactKind::ScriptProgram;
    REQUIRE(existing.artifacts.TryPushBack(Move(program)));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    REQUIRE(out.diagnostics.Size() == 1);
    CHECK(out.diagnostics[0].code == AssetDiagnosticCode::IncompatibleCook &&
          !out.diagnostics[0].warning && out.diagnostics[0].asset == FixedId(GoneId));

    request.keepsScriptPrograms = false;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(out.diagnostics.IsEmpty());

    request.keepsScriptPrograms = true;
    REQUIRE(existing.entries.TryRemoveAt(1));
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(out.removed.IsEmpty() && out.diagnostics.IsEmpty());
}

} // namespace cook_targets_added_tests_file
