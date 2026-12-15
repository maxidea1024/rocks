#pragma once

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

// 기준·중첩 걷기·조회 길 시험의 공용 장면이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md
// 15.13·15.26절): prefab id·점수 상수, 공급 감싸개(Counting·Touching), 편집기 패키지 집합과 잎을
// 저장하는 편집 World를 담은 ResolveScene. 잎 prefab은 SaveActor 하나를 저장해 만들고, variant·
// 중첩만 prefab은 빈 패키지의 칸을 바꿔 만든다(저장을 흉내 내 contentRevision도 바꾼다).
namespace rocks::prefab_resolve_test_support {

// WorldTestFixtures 타입을 등록한다(모듈 생성 헤더는 PrefabResolveTestScene.cpp만 include한다).
Result<void> RegisterResolveFixtureTypes(ModuleRegistration& modules) noexcept;

using namespace rocks::editor_set_test;
using world_fixture::SaveActor;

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
// 노드 한도 사슬의 상한이다(4배 사슬 — 잎 노드 1이면 4^9 > MaxPrefabInstanceNodes).
constexpr uint32 MaxDoubling = 14;
// 노드 한도 사슬에서 한 prefab이 아래 prefab을 중첩하는 수다.
constexpr uint32 ChainFanOut = 4;
// 잎을 다시 저장할 때의 점수다.
constexpr int32 FirstScore = 1;
constexpr int32 SecondScore = 2;
constexpr int32 ChangedScore = 5;
// 배치 인스턴스·추가 노드 NodeGuid다.
constexpr Guid FirstInstance{0x5245534full, 1};
constexpr Guid SecondInstance{0x5245534full, 2};
constexpr Guid ThirdInstance{0x5245534full, 3};
constexpr Guid FourthInstance{0x5245534full, 4};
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
                RegisterResolveFixtureTypes(env.modules).IsOk() && MakeSources(env, sources) &&
                root.made && project.ready && project.files.Ready() &&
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
        return SavePrefab(env.allocator, *set, lock, *world, MakePrefabBodySaveInput(roots),
                          FixedId(id))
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

inline const PrefabResolveEntry* EntryOf(const PrefabResolveInput& input, uint64 id) noexcept {
    for (const PrefabResolveEntry& entry : input.entries) {
        if (entry.asset == FixedId(id)) {
            return &entry;
        }
    }

    return nullptr;
}

inline void CheckFailure(const AssetDiagnostic& failure, ErrorCode error, AssetDiagnosticCode code,
                         uint64 asset, uint64 related) noexcept {
    CHECK(failure.error == error);
    CHECK(failure.code == code);
    CHECK(failure.asset == FixedId(asset));
    CHECK(failure.related == FixedId(related));
}

} // namespace rocks::prefab_resolve_test_support
