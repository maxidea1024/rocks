#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Core/Memory/UniquePtr.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 기준·중첩 걷기 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.13절 PF6b): 해석 키의
// 기준·중첩 반영, 순환·깊이·노드 한도의 점진 판정(처음 만남·완료 표·키 메모 경로), 없음·손상
// 진단, 키 메모의 구성·저장·Forget 무효화, 입력 모으기(대각선 공유 한 번·캐시 적중·기억한 실패).
// 잎 prefab은 SaveActor 하나를 저장해 만들고, variant·중첩만 prefab은 빈 패키지의 칸을 바꿔 만든다
// (저장을 흉내 내 contentRevision도 바꾼다).
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::SaveActor;

namespace prefab_resolve_tests_file {

namespace {

// 잎 prefab id다(LeafSecond는 기준 바꾸기용).
constexpr uint64 LeafFirst = 6101;
constexpr uint64 LeafSecond = 6102;
// 사슬·중첩 prefab id의 시작이다(id = 시작 + 번호).
constexpr uint64 BaseChain = 6200;
constexpr uint64 NestChain = 6300;
constexpr uint64 Doubling = 6400;
// 그 밖의 prefab id다.
constexpr uint64 Variant = 6501;
constexpr uint64 Holder = 6502;
constexpr uint64 CycleA = 6503;
constexpr uint64 CycleB = 6504;
constexpr uint64 SelfVariant = 6505;
constexpr uint64 AddedCycle = 6506;
constexpr uint64 PlusTwoOk = 6507;
constexpr uint64 PlusTwoDeep = 6508;
constexpr uint64 MissingBaseHolder = 6509;
constexpr uint64 MissingNestedHolder = 6510;
constexpr uint64 MissingAddedHolder = 6511;
constexpr uint64 WrongTypeHolder = 6512;
constexpr uint64 BrokenChild = 6513;
constexpr uint64 BrokenHolder = 6514;
constexpr uint64 MemoOuter = 6515;
constexpr uint64 MemoShared = 6516;
constexpr uint64 MemoDeep = 6517;
constexpr uint64 MemoRoot = 6518;
constexpr uint64 DiamondRoot = 6519;
constexpr uint64 DiamondLeft = 6520;
constexpr uint64 DiamondRight = 6521;
constexpr uint64 OrderRoot = 6522;
constexpr uint64 Missing = 6599;
// 공급 감싸개가 touch할 호출 번호다(1부터 — 1단계 머리 다음의 2단계 복사).
constexpr uint32 SecondCall = 2;
// 기준 사슬·중첩 깊이 한도를 한 칸 넘는 길이다.
constexpr uint32 BaseOver = MaxPrefabBaseDepth + 1;
constexpr uint32 NestOver = MaxPrefabNestingDepth + 1;
// 배열 크기용 상한이다(배가 사슬 — 잎 노드 1이면 2^13 > 4096).
constexpr uint32 MaxDoubling = 14;
// 잎을 다시 저장할 때의 점수다.
constexpr int32 FirstScore = 1;
constexpr int32 SecondScore = 2;
constexpr int32 ChangedScore = 5;
// 배치 인스턴스·추가 노드 NodeGuid다.
constexpr Guid FirstInstance{0x5245534full, 1};
constexpr Guid SecondInstance{0x5245534full, 2};
constexpr Guid AddedNode{0x52455341ull, 1};

// with 호출을 AssetId마다 세는 공급 감싸개다.
struct Counting {
    explicit Counting(Allocator& allocator, PrefabResolveSources sources) noexcept
        : inner(sources), calls(allocator) {
    }

    static Result<void> With(AssetId asset, PrefabResolveSources::Visit visit, void* context,
                             AssetDiagnostic* failure, void* user) noexcept {
        auto* self = static_cast<Counting*>(user);
        CHECK(self->calls.TryPushBack(asset));
        return self->inner.with(asset, visit, context, failure, self->inner.user);
    }

    PrefabResolveSources Sources() noexcept {
        // 감싼 공급의 칸(메모 대조·Name pool)은 그대로 두고 with만 바꾼다.
        PrefabResolveSources sources = inner;
        sources.with = &Counting::With;
        sources.user = this;
        return sources;
    }

    uint32 Count(uint64 id) const noexcept {
        uint32 count = 0;
        for (const AssetId asset : calls) {
            count += asset == FixedId(id) ? 1 : 0;
        }

        return count;
    }

    PrefabResolveSources inner;
    Array<AssetId> calls;
};

// 걷기 장면이다: Prefab hook을 건 편집기 패키지 집합, 쓰기 잠금, 잎을 저장하는 편집 World.
struct ResolveScene {
    explicit ResolveScene(const char* name) noexcept
        : sources(env.allocator), root(name), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types) {
        ready = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterPrefabTypes(env.modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk() &&
                MakeSources(env, sources) && root.made && project.ready && project.files.Ready() &&
                project.files.AddFile("Base.rasset", sources.base.View()) && project.Rebuild();
        if (!ready) {
            return;
        }

        auto hooked = RegisterPrefabAssetHooks(hooks);
        ready = hooked.IsOk();
        if (!ready) {
            return;
        }

        registration = Move(hooked.Value());
        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator, config);
        if (!made) {
            ready = false;
            return;
        }

        set = Move(made.Value());
        source.set = set.Get();
        source.types = &env.types;
        source.allocator = &env.allocator;
        ready = set->Initialize().IsOk() && lock.Acquire(project.layout, 0).IsOk() && MakeWorld();
    }

    ~ResolveScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    bool MakeWorld() noexcept {
        WorldDesc desc;
        desc.name = "PrefabResolve";
        desc.kind = WorldKind::Editor;
        desc.context = {0x50525356ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        auto created = world->CreateLevel("Resolve");
        if (!created) {
            return false;
        }

        level = created.Value();
        return true;
    }

    // id의 패키지 경로다("/Game/Prefabs/P<id>").
    static void PathOf(uint64 id, char (&out)[32]) noexcept {
        const char prefix[] = "/Game/Prefabs/P";
        usize length = 0;
        for (const char c : prefix) {
            if (c != '\0') {
                out[length++] = c;
            }
        }

        char digits[20];
        usize count = 0;
        do {
            digits[count++] = static_cast<char>('0' + id % 10);
            id /= 10;
        } while (id != 0);

        while (count != 0) {
            out[length++] = digits[--count];
        }

        out[length] = '\0';
    }

    // 빈 prefab 패키지를 만든다(저장하지 않는다 — variant·중첩만 prefab의 바탕).
    bool Empty(uint64 id) noexcept {
        char path[32];
        PathOf(id, path);
        auto logical = ParseLogicalPath(env.allocator, path);
        return logical &&
               set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id)).IsOk();
    }

    // SaveActor 하나(score)를 root로 잎 prefab을 만든다.
    bool Leaf(uint64 id, int32 score) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<SaveActor>(params);
        if (!actor || !Empty(id)) {
            return false;
        }

        leafActors[id == LeafFirst ? 0 : 1] = actor.Value();
        return Resave(id, score);
    }

    // 잎을 score로 다시 저장한다(contentRevision이 바뀐다).
    bool Resave(uint64 id, int32 score) noexcept {
        const ObjectHandle actor = leafActors[id == LeafFirst ? 0 : 1];
        if (!world->With<SaveActor>(actor, [&](SaveActor& value) noexcept {
                value.score = score;
                return true;
            })) {
            return false;
        }

        const ObjectHandle roots[] = {actor};
        return SavePrefab(env.allocator, *set, lock, *world, roots, PrefabNodeGuids{}, FixedId(id))
            .IsOk();
    }

    PrefabAsset* Mutable(uint64 id) noexcept {
        auto package = set->Open(FixedId(id));
        if (!package) {
            return nullptr;
        }

        auto representative =
            set->Registry().FindChild(set->Access(), package.Value(), StringView());
        return representative ? Pointer<PrefabAsset>(set->Registry(), representative.Value())
                              : nullptr;
    }

    // 저장을 흉내 내 contentRevision을 새 값으로 바꾼다.
    void Touch(PrefabAsset& asset) noexcept {
        ++touches;
        for (usize index = 0; index < sizeof(touches); ++index) {
            asset.contentRevision.bytes[index] = static_cast<uint8>(touches >> (index * 8));
        }

        asset.contentRevision.bytes[ContentHash::Bytes - 1] = 0x7F;
    }

    bool Touch(uint64 id) noexcept {
        PrefabAsset* asset = Mutable(id);
        if (asset == nullptr) {
            return false;
        }

        Touch(*asset);
        return true;
    }

    // id를 base의 variant로 만든다(본문 빔).
    bool MakeVariant(uint64 id, uint64 base) noexcept {
        PrefabAsset* asset = Mutable(id);
        if (asset == nullptr) {
            return false;
        }

        asset->base.asset = FixedId(base);
        Touch(*asset);
        return true;
    }

    // id에 target 중첩 배치를 더한다(instance는 GuidLess 순으로 더한다).
    bool AddNested(uint64 id, uint64 target, Guid instance) noexcept {
        PrefabAsset* asset = Mutable(id);
        if (asset == nullptr) {
            return false;
        }

        PrefabPlacement placement(asset->nested.GetAllocator());
        placement.instanceGuid = instance;
        placement.prefab.asset = FixedId(target);
        Touch(*asset);
        return asset->nested.TryPushBack(Move(placement)).IsOk();
    }

    // overrides에 target 추가 중첩 인스턴스 하나만 둔다(set — 자기 overrides 또는 nested[i]의).
    static bool FillAddedNested(PrefabOverrideSet& set, uint64 target) noexcept {
        PrefabNodeAddress address(set.addresses.GetAllocator());
        address.node = AddedNode;
        PrefabAddedNode node(set.added.GetAllocator());
        node.kind = PrefabAddedNodeKind::NestedInstance;
        node.prefab.asset = FixedId(target);
        return set.addresses.TryPushBack(Move(address)).IsOk() &&
               set.added.TryPushBack(Move(node)).IsOk();
    }

    // id에 inner 중첩 배치 하나를 더하고 그 배치 overrides에 target 추가 중첩을 둔다(깊이 +2).
    bool AddNestedAdded(uint64 id, uint64 inner, uint64 target) noexcept {
        if (!AddNested(id, inner, FirstInstance)) {
            return false;
        }

        PrefabAsset* asset = Mutable(id);
        return FillAddedNested(asset->nested[asset->nested.Size() - 1].overrides, target);
    }

    PrefabResolveSources EditorSources(PrefabArchetypeCache& cache) noexcept {
        source.cache = &cache;
        return MakeEditorPrefabResolveSources(source);
    }

    Result<void> Collect(
        PrefabArchetypeCache& cache, uint64 id, PrefabResolveInput& out,
        AssetDiagnostic* failure = nullptr, Counting* counting = nullptr,
        ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor) noexcept {
        PrefabResolveSources sources = EditorSources(cache);
        if (counting != nullptr) {
            counting->inner = sources;
            sources = counting->Sources();
        }

        return CollectPrefabResolveInput(sources, cache, env.allocator, env.types, configuration,
                                         FixedId(id), out, failure);
    }

    // 걷기 뿌리 키다(실패면 빈 해시와 CHECK 실패).
    ContentHash RootKey(PrefabArchetypeCache& cache, uint64 id) noexcept {
        PrefabResolveInput input(env.allocator);
        auto collected = Collect(cache, id, input);
        CHECK(collected);
        return collected ? input.rootKey : ContentHash{};
    }

    // 잎의 직접 키다(기준·참조 없음 — GetPrefabArchetype과 같은 키).
    ContentHash LeafKey(uint64 id) noexcept {
        PrefabAsset* asset = Mutable(id);
        auto key = ComputePrefabResolvedRevision(env.allocator, env.types,
                                                 ClassDefaultsConfiguration::Editor,
                                                 MakePrefabResolveKeyInput(*asset));
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    AssetEnv env;
    Sources sources;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration registration;
    UniquePtr<EditorPackageSet> set;
    AssetDatabaseLock lock;
    UniquePtr<World> world;
    ObjectHandle level{};
    ObjectHandle leafActors[2] = {};
    PrefabEditorArchetypes source;
    uint64 touches = 0;
    bool ready = false;
};

// target을 열 때 저장을 흉내 내는 공급 감싸개다(target의 touchOn번째 호출만, EveryCall이면 매번).
struct Touching {
    static constexpr uint32 EveryCall = 0;

    Touching(ResolveScene& owner, PrefabResolveSources sources, uint64 id, uint32 on) noexcept
        : scene(owner), inner(sources), target(id), touchOn(on) {
    }

    static Result<void> With(AssetId asset, PrefabResolveSources::Visit visit, void* context,
                             AssetDiagnostic* failure, void* user) noexcept {
        auto* self = static_cast<Touching*>(user);
        if (asset == FixedId(self->target)) {
            ++self->calls;
            if (self->touchOn == EveryCall || self->calls == self->touchOn) {
                CHECK(self->scene.Touch(self->target));
            }
        }

        return self->inner.with(asset, visit, context, failure, self->inner.user);
    }

    PrefabResolveSources Sources() noexcept {
        PrefabResolveSources sources = inner;
        sources.with = &Touching::With;
        sources.user = this;
        return sources;
    }

    ResolveScene& scene;
    PrefabResolveSources inner;
    uint64 target = 0;
    uint32 touchOn = EveryCall;
    uint32 calls = 0;
};

const PrefabResolveEntry* EntryOf(const PrefabResolveInput& input, uint64 id) noexcept {
    for (const PrefabResolveEntry& entry : input.entries) {
        if (entry.asset == FixedId(id)) {
            return &entry;
        }
    }

    return nullptr;
}

void CheckFailure(const AssetDiagnostic& failure, ErrorCode error, AssetDiagnosticCode code,
                  uint64 asset, uint64 related) noexcept {
    CHECK(failure.error == error);
    CHECK(failure.code == code);
    CHECK(failure.asset == FixedId(asset));
    CHECK(failure.related == FixedId(related));
}

} // namespace

// 해석 키는 기준·중첩의 키를 담는다: 잎을 다시 저장하면 variant·중첩 holder 키가 바뀌고(키 메모가
// 있어도 — contentRevision 대조), 기준을 바꾸거나 중첩을 더해도 바뀐다. 잎 항목 키는 직접 키와
// 같고, 같은 내용이면 새 캐시로 걸어도 같은 키다.
TEST(PrefabRevision_ResolvedChangesWithBaseAndNested) {
    ResolveScene scene("prefab-resolve-key");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Leaf(LeafSecond, SecondScore));
    REQUIRE(scene.Empty(Variant));
    REQUIRE(scene.MakeVariant(Variant, LeafFirst));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    PrefabResolveInput input(scene.env.allocator);
    REQUIRE(scene.Collect(cache, Variant, input));
    REQUIRE(input.entries.Size() == 2);
    CHECK(input.entries[0].asset == FixedId(Variant));
    CHECK(input.root == FixedId(Variant));
    CHECK(input.rootKey == input.entries[0].key);
    const PrefabResolveEntry* leaf = EntryOf(input, LeafFirst);
    REQUIRE(leaf != nullptr);
    CHECK(leaf->key == scene.LeafKey(LeafFirst));
    CHECK(!(input.rootKey == leaf->key));
    const ContentHash variantFirst = input.rootKey;
    const ContentHash holderFirst = scene.RootKey(cache, Holder);
    CHECK(!(holderFirst == variantFirst));
    CHECK(cache.FindKeyMemo(FixedId(Variant), ClassDefaultsConfiguration::Editor) != nullptr);

    // 같은 내용 — 새 캐시도 같은 키다.
    {
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, Variant) == variantFirst);
        CHECK(scene.RootKey(fresh, Holder) == holderFirst);
    }

    // 잎 다시 저장(Forget 없음) — 메모 대조가 알아챈다.
    REQUIRE(scene.Resave(LeafFirst, ChangedScore));
    const ContentHash variantSecond = scene.RootKey(cache, Variant);
    const ContentHash holderSecond = scene.RootKey(cache, Holder);
    CHECK(!(variantSecond == variantFirst));
    CHECK(!(holderSecond == holderFirst));
    {
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, Variant) == variantSecond);
        CHECK(scene.RootKey(fresh, Holder) == holderSecond);
    }

    // 기준 바꾸기·중첩 더하기.
    REQUIRE(scene.MakeVariant(Variant, LeafSecond));
    CHECK(!(scene.RootKey(cache, Variant) == variantSecond));
    REQUIRE(scene.AddNested(Holder, LeafSecond, SecondInstance));
    CHECK(!(scene.RootKey(cache, Holder) == holderSecond));
}

// 순환은 CorruptData·PrefabCycle이다(asset은 다시 가리킨 쪽, related는 스택에 있던 prefab): 중첩
// 둘의 순환, 자기 자신을 기준으로 둔 variant, 중첩 안 추가 중첩(+2 간선)으로 닫힌 순환.
TEST(PrefabChain_CycleRejected) {
    ResolveScene scene("prefab-resolve-cycle");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(CycleA));
    REQUIRE(scene.Empty(CycleB));
    REQUIRE(scene.AddNested(CycleA, CycleB, FirstInstance));
    REQUIRE(scene.AddNested(CycleB, CycleA, FirstInstance));
    REQUIRE(scene.Empty(SelfVariant));
    REQUIRE(scene.MakeVariant(SelfVariant, SelfVariant));
    REQUIRE(scene.Empty(AddedCycle));
    REQUIRE(scene.AddNestedAdded(AddedCycle, LeafFirst, AddedCycle));

    PrefabArchetypeCache cache(scene.env.allocator);
    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    auto cycle = scene.Collect(cache, CycleA, input, &failure);
    REQUIRE(!cycle);
    CHECK(cycle.Error() == ErrorCode::CorruptData);
    CheckFailure(failure, ErrorCode::CorruptData, AssetDiagnosticCode::PrefabCycle, CycleB, CycleA);
    CHECK(input.entries.IsEmpty());

    auto self = scene.Collect(cache, SelfVariant, input, &failure);
    REQUIRE(!self);
    CheckFailure(failure, ErrorCode::CorruptData, AssetDiagnosticCode::PrefabCycle, SelfVariant,
                 SelfVariant);

    auto added = scene.Collect(cache, AddedCycle, input, &failure);
    REQUIRE(!added);
    CheckFailure(failure, ErrorCode::CorruptData, AssetDiagnosticCode::PrefabCycle, AddedCycle,
                 AddedCycle);
    // 실패한 걷기는 메모를 남기지 않는다.
    CHECK(cache.FindKeyMemo(FixedId(CycleA), ClassDefaultsConfiguration::Editor) == nullptr);
}

// 한도는 처음 만남 경로에서 점진적으로 멈춘다: 기준 사슬 16은 통과·17은 PrefabDepthExceeded이고
// 넘는 칸의 잎은 열지 않는다. 중첩 깊이도 같다. 중첩 안 추가 중첩은 깊이 +2다(14단 중첩을 +2로
// 달면 16 통과, 15단이면 17 실패). 층마다 사슬을 새로 센다(중첩 안 16단 variant 사슬 통과).
TEST(PrefabChain_LimitsStopIncrementally) {
    ResolveScene scene("prefab-resolve-limits");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    for (uint32 index = 1; index <= BaseOver; ++index) {
        REQUIRE(scene.Empty(BaseChain + index));
        REQUIRE(
            scene.MakeVariant(BaseChain + index, index == 1 ? LeafFirst : BaseChain + index - 1));
        REQUIRE(scene.Empty(NestChain + index));
        REQUIRE(scene.AddNested(NestChain + index, index == 1 ? LeafFirst : NestChain + index - 1,
                                FirstInstance));
    }

    REQUIRE(scene.Empty(PlusTwoOk));
    REQUIRE(scene.AddNestedAdded(PlusTwoOk, LeafFirst, NestChain + MaxPrefabNestingDepth - 2));
    REQUIRE(scene.Empty(PlusTwoDeep));
    REQUIRE(scene.AddNestedAdded(PlusTwoDeep, LeafFirst, NestChain + MaxPrefabNestingDepth - 1));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, BaseChain + MaxPrefabBaseDepth, FirstInstance));

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, BaseChain + MaxPrefabBaseDepth, input, &failure));
        CHECK(input.entries.Size() == MaxPrefabBaseDepth + 1);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Counting counting(scene.env.allocator, {});
        auto deep = scene.Collect(cache, BaseChain + BaseOver, input, &failure, &counting);
        REQUIRE(!deep);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     BaseChain + 1, LeafFirst);
        CHECK(counting.Count(LeafFirst) == 0);
        CHECK(counting.Count(BaseChain + 1) == 1);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, NestChain + MaxPrefabNestingDepth, input, &failure));
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Counting counting(scene.env.allocator, {});
        auto deep = scene.Collect(cache, NestChain + NestOver, input, &failure, &counting);
        REQUIRE(!deep);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     NestChain + 1, LeafFirst);
        CHECK(counting.Count(LeafFirst) == 0);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, PlusTwoOk, input, &failure));
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        auto deep = scene.Collect(cache, PlusTwoDeep, input, &failure);
        REQUIRE(!deep);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     NestChain + 1, LeafFirst);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, Holder, input, &failure));
    }
}

// 없음·손상 진단이다: 없는 기준 PrefabMissingBase, 없는 중첩·추가 중첩 PrefabMissingNested(asset은
// 가리킨 prefab, related는 없는 id), prefab이 아닌 대상은 편집기 공급 진단 TypeMismatch, 형식이
// 어긋난 중첩은 ValidatePrefabComposition(Loaded) 진단 그대로(CorruptData·CorruptPackage), 없는
// 뿌리는 공급 오류, 빈 공급·뿌리는 InvalidArgument.
TEST(PrefabChain_MissingBaseAndNested) {
    ResolveScene scene("prefab-resolve-missing");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(MissingBaseHolder));
    REQUIRE(scene.MakeVariant(MissingBaseHolder, Missing));
    REQUIRE(scene.Empty(MissingNestedHolder));
    REQUIRE(scene.AddNested(MissingNestedHolder, Missing, FirstInstance));
    REQUIRE(scene.Empty(MissingAddedHolder));
    REQUIRE(scene.AddNestedAdded(MissingAddedHolder, LeafFirst, Missing));
    REQUIRE(scene.Empty(WrongTypeHolder));
    REQUIRE(scene.AddNested(WrongTypeHolder, BaseId, FirstInstance));
    // 기준과 중첩을 함께 둔 꼴은 형식 위반이다.
    REQUIRE(scene.Empty(BrokenChild));
    REQUIRE(scene.MakeVariant(BrokenChild, LeafFirst));
    REQUIRE(scene.AddNested(BrokenChild, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(BrokenHolder));
    REQUIRE(scene.AddNested(BrokenHolder, BrokenChild, FirstInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    auto base = scene.Collect(cache, MissingBaseHolder, input, &failure);
    REQUIRE(!base);
    CHECK(failure.error != ErrorCode::None);
    CHECK(failure.code == AssetDiagnosticCode::PrefabMissingBase);
    CHECK(failure.asset == FixedId(MissingBaseHolder));
    CHECK(failure.related == FixedId(Missing));

    auto nested = scene.Collect(cache, MissingNestedHolder, input, &failure);
    REQUIRE(!nested);
    CHECK(failure.code == AssetDiagnosticCode::PrefabMissingNested);
    CHECK(failure.asset == FixedId(MissingNestedHolder));
    CHECK(failure.related == FixedId(Missing));

    // 실패 로그 기록이 남았다. 고쳐서 걷기가 성공하면 뿌리의 기록이 지워진다(다시 깨지면 다시
    // 로그).
    const AssetId nestedRoot = FixedId(MissingNestedHolder);
    CHECK(!cache.NoteFirstFailure(nestedRoot, AssetDiagnosticCode::PrefabMissingNested,
                                  FixedId(Missing)));
    {
        PrefabAsset* holder = scene.Mutable(MissingNestedHolder);
        REQUIRE(holder != nullptr);
        holder->nested[0].prefab.asset = FixedId(LeafFirst);
        scene.Touch(*holder);
    }

    REQUIRE(scene.Collect(cache, MissingNestedHolder, input, &failure));
    CHECK(cache.NoteFirstFailure(nestedRoot, AssetDiagnosticCode::PrefabMissingNested,
                                 FixedId(Missing)));

    auto added = scene.Collect(cache, MissingAddedHolder, input, &failure);
    REQUIRE(!added);
    CHECK(failure.code == AssetDiagnosticCode::PrefabMissingNested);
    CHECK(failure.asset == FixedId(MissingAddedHolder));
    CHECK(failure.related == FixedId(Missing));

    auto wrong = scene.Collect(cache, WrongTypeHolder, input, &failure);
    REQUIRE(!wrong);
    CHECK(wrong.Error() == ErrorCode::TypeMismatch);
    CHECK(failure.code == AssetDiagnosticCode::TypeMismatch);
    CHECK(failure.asset == FixedId(BaseId));

    auto broken = scene.Collect(cache, BrokenHolder, input, &failure);
    REQUIRE(!broken);
    CHECK(broken.Error() == ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
    CHECK(failure.asset == FixedId(BrokenChild));

    auto root = scene.Collect(cache, Missing, input, &failure);
    REQUIRE(!root);
    CHECK(failure.asset == FixedId(Missing));
    CHECK(failure.code != AssetDiagnosticCode::PrefabMissingBase);
    CHECK(failure.code != AssetDiagnosticCode::PrefabMissingNested);

    PrefabResolveSources empty;
    auto none = CollectPrefabResolveInput(empty, cache, scene.env.allocator, scene.env.types,
                                          ClassDefaultsConfiguration::Editor, FixedId(Holder),
                                          input, &failure);
    REQUIRE(!none);
    CHECK(none.Error() == ErrorCode::InvalidArgument);
    auto null = CollectPrefabResolveInput(scene.EditorSources(cache), cache, scene.env.allocator,
                                          scene.env.types, ClassDefaultsConfiguration::Editor,
                                          AssetId{}, input, &failure);
    REQUIRE(!null);
    CHECK(null.Error() == ErrorCode::InvalidArgument);
}

// 대각선 공유와 키 메모 경로도 깊이·노드를 판정한다:
// - 배가 사슬(P_i가 P_{i-1}을 두 번 중첩): 노드 2^i·n이 4096을 넘는 첫 i에서 PrefabNodeLimit(두
// 번째
//   배치 — 완료 표 경로). 각 prefab은 한 번만 걷는다(머리 1 + 입력 1).
// - 같은 실패를 키 메모 경로로도 낸다(P_{i-1}을 먼저 걸어 메모를 남긴 캐시).
// - 메모로 건너뛴 16단 중첩을 한 층 더 감싸면 메모 자리에서 PrefabDepthExceeded(related = 16단
// 뿌리).
// - 메모에서 옮긴 의존을 같은 걷기의 더 깊은 자리에서 다시 만나도 판정한다.
TEST(PrefabChain_DiagonalReuseStillChecksDepthAndNodes) {
    ResolveScene scene("prefab-resolve-diagonal");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    const uint32 leafNodes = scene.Mutable(LeafFirst)->objectCount;
    REQUIRE(leafNodes > 0);
    uint32 over = 0;
    uint64 nodes = leafNodes;
    while (nodes <= MaxPrefabNodes) {
        nodes *= 2;
        ++over;
    }

    REQUIRE(over >= 2);
    REQUIRE(over <= MaxDoubling);
    for (uint32 index = 1; index <= over; ++index) {
        const uint64 child = index == 1 ? LeafFirst : Doubling + index - 1;
        REQUIRE(scene.Empty(Doubling + index));
        REQUIRE(scene.AddNested(Doubling + index, child, FirstInstance));
        REQUIRE(scene.AddNested(Doubling + index, child, SecondInstance));
    }

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Counting counting(scene.env.allocator, {});
        REQUIRE(scene.Collect(cache, Doubling + over - 1, input, &failure, &counting));
        CHECK(input.entries.Size() == over);
        CHECK(counting.Count(LeafFirst) == 2);
        CHECK(counting.Count(Doubling + 1) == 2);
        const PrefabKeyMemo* memo =
            cache.FindKeyMemo(FixedId(Doubling + over - 1), ClassDefaultsConfiguration::Editor);
        REQUIRE(memo != nullptr);
        CHECK(memo->dependencies.Size() == over);

        // 메모 경로: 바깥 한 단은 메모 P_{over-1}을 옮기고 두 번째 배치(완료 표)에서 넘는다.
        auto viaMemo = scene.Collect(cache, Doubling + over, input, &failure);
        REQUIRE(!viaMemo);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit,
                     Doubling + over, Doubling + over - 1);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        auto fresh = scene.Collect(cache, Doubling + over, input, &failure);
        REQUIRE(!fresh);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit,
                     Doubling + over, Doubling + over - 1);
    }

    // 깊이: 16단 중첩을 메모로 남긴 뒤 한 층 감싼다.
    for (uint32 index = 1; index <= MaxPrefabNestingDepth; ++index) {
        REQUIRE(scene.Empty(NestChain + index));
        REQUIRE(scene.AddNested(NestChain + index, index == 1 ? LeafFirst : NestChain + index - 1,
                                FirstInstance));
    }

    REQUIRE(scene.Empty(MemoOuter));
    REQUIRE(scene.AddNested(MemoOuter, NestChain + MaxPrefabNestingDepth, FirstInstance));
    // 같은 걷기 재회: MemoShared가 14단을 중첩하고(메모 — MemoRoot 아래 깊이 1 + 1 + 14 = 16 통과),
    // MemoDeep은 잎 배치 안 추가 중첩(+2)으로 14단을 단다. MemoRoot가 둘을 차례로 중첩하면 메모에서
    // 옮긴 14단을 두 번째 자리에서 다시 만나 깊이 1 + 2 + 14 = 17로 넘는다.
    const uint64 shared = NestChain + MaxPrefabNestingDepth - 2;
    REQUIRE(scene.Empty(MemoShared));
    REQUIRE(scene.AddNested(MemoShared, shared, FirstInstance));
    REQUIRE(scene.Empty(MemoDeep));
    REQUIRE(scene.AddNestedAdded(MemoDeep, LeafFirst, shared));
    REQUIRE(scene.Empty(MemoRoot));
    REQUIRE(scene.AddNested(MemoRoot, MemoShared, FirstInstance));
    REQUIRE(scene.AddNested(MemoRoot, MemoDeep, SecondInstance));
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, NestChain + MaxPrefabNestingDepth, input, &failure));
        auto wrapped = scene.Collect(cache, MemoOuter, input, &failure);
        REQUIRE(!wrapped);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     MemoOuter, NestChain + MaxPrefabNestingDepth);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, MemoShared, input, &failure));
        auto again = scene.Collect(cache, MemoRoot, input, &failure);
        REQUIRE(!again);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     MemoDeep, shared);
        CHECK(cache.FindKeyMemo(FixedId(MemoShared), ClassDefaultsConfiguration::Editor) !=
              nullptr);
    }
}

// 키 메모 무효화다: 기준·중첩 있는 prefab만 메모가 있고 구성이 다르면 쓰지 않는다(Cooked 걷기 키는
// Editor와 다르고, 다시 Editor로 걸면 처음 키). 저장(Forget 없음)은 contentRevision 대조가
// 알아챈다. Forget(의존)은 그 의존을 담은 메모를 지운다. 실패 로그 기록은 (뿌리, 코드, related)마다
// 한 번이고 Forget(뿌리 또는 related)이 지운다.
TEST(PrefabRevision_KeyMemoInvalidatedOnSaveAndDiscard) {
    ResolveScene scene("prefab-resolve-memo");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    const ContentHash editorFirst = scene.RootKey(cache, Holder);
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor) != nullptr);
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Cooked) == nullptr);
    CHECK(cache.FindKeyMemo(FixedId(LeafFirst), ClassDefaultsConfiguration::Editor) == nullptr);

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    REQUIRE(
        scene.Collect(cache, Holder, input, &failure, nullptr, ClassDefaultsConfiguration::Cooked));
    CHECK(!(input.rootKey == editorFirst));
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor) == nullptr);
    CHECK(scene.RootKey(cache, Holder) == editorFirst);

    // 저장(Forget 없음): 잎 contentRevision만 바꿔도 키가 바뀐다.
    REQUIRE(scene.Touch(LeafFirst));
    const ContentHash touched = scene.RootKey(cache, Holder);
    CHECK(!(touched == editorFirst));
    const PrefabKeyMemo* memo =
        cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor);
    REQUIRE(memo != nullptr);
    bool leafCurrent = false;
    for (const PrefabKeyMemoDependency& dependency : memo->dependencies) {
        leafCurrent = leafCurrent ||
                      (dependency.asset == FixedId(LeafFirst) &&
                       dependency.contentRevision == scene.Mutable(LeafFirst)->contentRevision);
    }

    CHECK(leafCurrent);

    // 의존 Forget·자기 Forget.
    cache.Forget(FixedId(LeafFirst));
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor) == nullptr);
    CHECK(scene.RootKey(cache, Holder) == touched);
    cache.Forget(FixedId(Holder));
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor) == nullptr);

    // 실패 로그 기록.
    const AssetId root = FixedId(Holder);
    const AssetId related = FixedId(Missing);
    CHECK(cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, related));
    CHECK(!cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, related));
    CHECK(
        cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, FixedId(LeafFirst)));
    cache.Forget(related);
    CHECK(cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, related));
    cache.Forget(root);
    CHECK(cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, related));

    // 자기가 의존에 없는 메모는 넣지 않는다.
    PrefabKeyMemo orphan(scene.env.allocator);
    CHECK(!cache.RememberKeyMemo(root, Move(orphan)));
}

// 입력 모으기다: 마름모(R → 왼·오 → 잎)는 AssetId마다 항목 하나(뿌리 먼저)이고 잎은 머리 1 +
// 입력 1번만 연다. 캐시에 원형이 있는 잎은 원형 항목이고 입력을 복사하지 않는다. 기억한 실패는 그
// 오류·진단이다. 중첩만 prefab의 입력은 본문 없이 구성 칸의 깊은 사본이고, PF6c 전에는 원형 해석이
// 구성 칸을 거부한다(GetPrefabArchetype·ResolvePrefabArchetype 모두 Unsupported).
TEST(PrefabResolve_CollectsEachInputOnce) {
    ResolveScene scene("prefab-resolve-collect");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(DiamondLeft));
    REQUIRE(scene.AddNested(DiamondLeft, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(DiamondRight));
    REQUIRE(scene.AddNested(DiamondRight, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(DiamondRoot));
    REQUIRE(scene.AddNested(DiamondRoot, DiamondLeft, FirstInstance));
    REQUIRE(scene.AddNested(DiamondRoot, DiamondRight, SecondInstance));

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Counting counting(scene.env.allocator, {});
        REQUIRE(scene.Collect(cache, DiamondRoot, input, &failure, &counting));
        REQUIRE(input.entries.Size() == 4);
        CHECK(input.entries[0].asset == FixedId(DiamondRoot));
        // 편집기 공급의 Name pool(편집 패키지 Registry의 pool)을 걷기가 입력에 옮긴다(감싼 공급도
        // 그대로 넘긴다 — 15.16절).
        CHECK(input.names != nullptr);
        CHECK(input.names == scene.source.set->Registry().Names());
        CHECK(counting.Count(LeafFirst) == 2);
        for (const PrefabResolveEntry& entry : input.entries) {
            CHECK(entry.input.Get() != nullptr);
            CHECK(entry.archetype.Get() == nullptr);
        }

        // 중첩만 prefab 입력: 본문 없음, 구성 칸 깊은 사본.
        const PrefabResolveEntry* root = EntryOf(input, DiamondRoot);
        REQUIRE(root != nullptr);
        const PrefabArchetypeInput& copied = *root->input;
        const PrefabAsset* asset = scene.Mutable(DiamondRoot);
        CHECK(copied.objectCount == 0);
        CHECK(copied.body.Size() == 0);
        REQUIRE(copied.nested.Size() == 2);
        CHECK(copied.nested.Data() != asset->nested.Data());
        CHECK(copied.nested[0].prefab.asset == FixedId(DiamondLeft));
        CHECK(copied.nested[1].instanceGuid == SecondInstance);
        CHECK(copied.contentRevision == asset->contentRevision);

        // PF6c 전 원형 해석은 구성 칸을 거부한다.
        auto resolved = ResolvePrefabArchetype(scene.env.allocator, scene.env.types,
                                               ClassDefaultsConfiguration::Editor,
                                               Move(*input.entries[0].input), &failure);
        REQUIRE(!resolved);
        CHECK(resolved.Error() == ErrorCode::Unsupported);
        const Package* package = nullptr;
        {
            auto opened = scene.set->Open(FixedId(DiamondRoot));
            REQUIRE(opened);
            package = Pointer<Package>(scene.set->Registry(), opened.Value());
        }

        REQUIRE(package != nullptr);
        auto composed = GetPrefabArchetype(cache, scene.env.allocator, scene.env.types,
                                           ClassDefaultsConfiguration::Editor, *package, *asset,
                                           FixedId(DiamondRoot), &failure);
        REQUIRE(!composed);
        CHECK(composed.Error() == ErrorCode::Unsupported);
    }
    {
        // 캐시 적중 잎: 원형 항목, 입력 복사 없음(머리 1번만).
        PrefabArchetypeCache cache(scene.env.allocator);
        PrefabEditorArchetypes& source = scene.source;
        source.cache = &cache;
        auto leaf =
            MakePrefabPlacementArchetypes(source).resolve(FixedId(LeafFirst), &failure, &source);
        REQUIRE(leaf);
        Counting counting(scene.env.allocator, {});
        REQUIRE(scene.Collect(cache, DiamondLeft, input, &failure, &counting));
        const PrefabResolveEntry* hit = EntryOf(input, LeafFirst);
        REQUIRE(hit != nullptr);
        CHECK(hit->archetype.Get() == leaf.Value().archetype.Get());
        CHECK(hit->input.Get() == nullptr);
        CHECK(counting.Count(LeafFirst) == 1);
    }
    {
        // 기억한 실패.
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(cache.RememberFailure(FixedId(LeafFirst), scene.LeafKey(LeafFirst),
                                      ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage));
        auto remembered = scene.Collect(cache, DiamondLeft, input, &failure);
        REQUIRE(!remembered);
        CHECK(remembered.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
        CHECK(failure.asset == FixedId(LeafFirst));
        CHECK(input.entries.IsEmpty());
    }
}

// 걷기 순서가 메모와 어긋나면 메모를 조용히 버리고 처음 만남으로 걷는다: Holder(잎 중첩)를 걸어
// 메모를 남기고 잎을 다시 저장한 뒤, 잎을 먼저 중첩한 OrderRoot를 걸면 잎이 먼저 끝나 Holder 메모의
// 잎 키와 다르다. 결과 키는 새 캐시로 건 키와 같고 Holder 메모는 지금 잎으로 다시 남는다.
TEST(PrefabRevision_KeyMemoDroppedWhenWalkOrderDisagrees) {
    ResolveScene scene("prefab-resolve-order");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(OrderRoot));
    REQUIRE(scene.AddNested(OrderRoot, LeafFirst, FirstInstance));
    REQUIRE(scene.AddNested(OrderRoot, Holder, SecondInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    const ContentHash holderFirst = scene.RootKey(cache, Holder);
    REQUIRE(scene.Resave(LeafFirst, ChangedScore));
    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    REQUIRE(scene.Collect(cache, OrderRoot, input, &failure));
    const PrefabResolveEntry* holder = EntryOf(input, Holder);
    REQUIRE(holder != nullptr);
    CHECK(!(holder->key == holderFirst));
    {
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, OrderRoot) == input.rootKey);
        CHECK(scene.RootKey(fresh, Holder) == holder->key);
    }

    const PrefabKeyMemo* memo =
        cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor);
    REQUIRE(memo != nullptr);
    bool leafCurrent = false;
    for (const PrefabKeyMemoDependency& dependency : memo->dependencies) {
        leafCurrent = leafCurrent ||
                      (dependency.asset == FixedId(LeafFirst) &&
                       dependency.contentRevision == scene.Mutable(LeafFirst)->contentRevision);
    }

    CHECK(leafCurrent);
}

// 2단계 복사가 낡은 메모를 잡으면 처음부터 한 번 더 걷는다:
// - 대조를 끈 공급(게임 형태)은 다시 저장을 메모로 놓친다 — 1차는 메모만 옮기고(머리 with 없음)
//   복사에서 잎이 어긋나 다시 걷는다(잎 with 1 + 2). 결과 키는 새 캐시 키와 같다.
// - 걷는 사이 잎이 한 번 바뀌면(2단계 복사 때) 다시 걸어 성공한다.
// - 걸을 때마다 바뀌면 Busy다(입력 비움).
TEST(PrefabResolve_StaleMemoWalksAgainOnce) {
    ResolveScene scene("prefab-resolve-stale");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        (void)scene.RootKey(cache, Holder);
        REQUIRE(scene.Resave(LeafFirst, ChangedScore));
        PrefabResolveSources unchecked = scene.EditorSources(cache);
        unchecked.memoRevisionsMayChange = false;
        Counting counting(scene.env.allocator, unchecked);
        REQUIRE(CollectPrefabResolveInput(counting.Sources(), cache, scene.env.allocator,
                                          scene.env.types, ClassDefaultsConfiguration::Editor,
                                          FixedId(Holder), input, &failure));
        CHECK(counting.Count(LeafFirst) == 3);
        CHECK(counting.Count(Holder) == 3);
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, Holder) == input.rootKey);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Touching touching(scene, scene.EditorSources(cache), LeafFirst, SecondCall);
        REQUIRE(CollectPrefabResolveInput(touching.Sources(), cache, scene.env.allocator,
                                          scene.env.types, ClassDefaultsConfiguration::Editor,
                                          FixedId(Holder), input, &failure));
        CHECK(touching.calls == SecondCall * 2);
        CHECK(input.entries.Size() == 2);
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, Holder) == input.rootKey);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Touching touching(scene, scene.EditorSources(cache), LeafFirst, Touching::EveryCall);
        auto busy = CollectPrefabResolveInput(touching.Sources(), cache, scene.env.allocator,
                                              scene.env.types, ClassDefaultsConfiguration::Editor,
                                              FixedId(Holder), input, &failure);
        REQUIRE(!busy);
        CHECK(busy.Error() == ErrorCode::Busy);
        CHECK(failure.error == ErrorCode::Busy);
        CHECK(input.entries.IsEmpty());
    }
}

} // namespace prefab_resolve_tests_file
