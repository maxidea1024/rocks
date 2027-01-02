#include <Base/Compiler.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/CookUnavailableType.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageWriter.h>
#include <Prefab/PrefabCookFlatten.h>
#include <PrefabEditor/PrefabCook.h>
#include <AssetNugget/ScriptClassCookSource.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <Base/InitializerList.h>
#include "PrefabLayeredTestScene.h"
#include "PrefabLevelCookTestRig.h"

// PrefabAsset 쿠킹 평탄화 시험이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.5절 PF8a): 편집기
// 패키지 집합에 저장한 prefab(기준·중첩·별칭·EditorOnly 노드)을 쿠킹 처리기로 쿠킹하고, 쿠킹
// 패키지를 따로 Registry에 읽어 Cooked 구성으로 해석한 원형을 편집기 원형에 평탄화를 직접 부른
// 결과·편집기 spawn과 대조한다. 의존 다시 분류·Hard 예산·닫힘 부분집합·유도 키·평탄화 판을 본다.
namespace rocks::prefab_placement_test::cook_test_file {

using namespace layered_test;
using world_fixture::CommandShapeKind;
using world_fixture::CommandShapeKindPlain;
using world_fixture::CommandShapeProbeComponent;
using world_fixture::EditorMarkerActor;
using world_fixture::EditorMarkerComponent;
using world_fixture::EditorMarkerScene;
using world_fixture::PrefabSoftActor;
using world_fixture::ReferenceProbeComponent;

namespace {

// 등록되지 않은 struct 시험의 프리팹이다.
constexpr uint64 UnknownStructId = 5861;
constexpr const char* UnknownStructPath = "/Game/Prefabs/UnknownStruct";
// 시험 prefab id·경로다(OuterId는 SaveScene이 만든다).
constexpr uint64 CookSecondOuterId = 5781;
constexpr const char* CookSecondOuterPath = "/Game/Prefabs/CookSecondOuter";
constexpr uint64 CookVariantId = 5782;
constexpr const char* CookVariantPath = "/Game/Prefabs/CookVariant";
constexpr uint64 CookSoftLeafId = 5783;
constexpr const char* CookSoftLeafPath = "/Game/Prefabs/CookSoftLeaf";
constexpr uint64 CookSoftOuterId = 5784;
constexpr const char* CookSoftOuterPath = "/Game/Prefabs/CookSoftOuter";
constexpr uint64 CookStripId = 5785;
constexpr const char* CookStripPath = "/Game/Prefabs/CookStrip";
constexpr uint64 CookStrongId = 5786;
constexpr const char* CookStrongPath = "/Game/Prefabs/CookStrong";
constexpr uint64 CookRootId = 5787;
constexpr const char* CookRootPath = "/Game/Prefabs/CookRoot";
constexpr uint64 CookAttachId = 5788;
constexpr const char* CookAttachPath = "/Game/Prefabs/CookAttach";
constexpr uint64 CookEditorOnlyId = 5790;
constexpr const char* CookEditorOnlyPath = "/Game/Prefabs/CookEditorOnly";
constexpr uint64 CookEditorHolderId = 5791;
constexpr const char* CookEditorHolderPath = "/Game/Prefabs/CookEditorHolder";
constexpr uint64 CookStaleId = 5792;
constexpr const char* CookStalePath = "/Game/Prefabs/CookStale";
// 4096 노드를 넘는 쿠킹 시험의 안쪽 prefab(SaveActor CookBigInnerNodes개)과 바깥 본문 크기다(본문 +
// 첫 중첩이 4096을 넘어 본문·중첩마다 그래프가 된다 — Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
// 16.38.1절 E6).
constexpr uint64 CookBigInnerId = 5793;
constexpr const char* CookBigInnerPath = "/Game/Prefabs/CookBigInner";
constexpr uint32 CookBigInnerNodes = 3000;
constexpr uint32 CookBigBodyNodes = 1100;
constexpr usize CookBigGraphs = 3;
// 낡은 저장 시험의 패키지 파일 이름이다(논리 경로 /Game/Prefabs/CookStale).
constexpr StringView CookStaleFile = "Prefabs/CookStale.rasset";
// 바깥 prefab 본문 Actor part 값이다.
constexpr int32 CookOuterSetting = 11;
// 옛 주소 원소다(노드 별칭 from 경로·접두 별칭 from).
constexpr Guid CookOldNode{0x434f4f4bull, 1};
constexpr Guid CookOldNested{0x434f4f4bull, 2};
constexpr Guid CookOldLayer{0x434f4f4bull, 3};
// variant가 더한 Actor의 NodeGuid다.
constexpr Guid CookAddedNode{0x434f4f4bull, 4};
// SavePrefab이 더한 Component에 주는 NodeGuid의 앞 절반이다(뒤 절반은 번호).
constexpr uint64 CookComponentNodeHigh = 0x434f4f4b43000000ull;
// 더한 Component NodeGuid 표의 크기다.
constexpr usize MaxCookComponents = 4;
// 쿠킹 패키지 로드 Registry 문맥이다.
constexpr uint64 CookLoadContextHigh = 0x434f4f4b4c4f4144ull;
// 게임 World 장면 salt다(저장 World 1, 열기 World 2).
constexpr uint64 CookGameSalt = 7;
// 시험 예산·한도다(닫힘 {Hero, Base} 둘을 넘게 한다).
constexpr usize CookTightBudget = 1;
constexpr usize CookTightClosure = 1;

// 쿠킹 한 번의 출력이다.
struct PrefabCookOutput {
    explicit PrefabCookOutput(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator), bodyTypes(allocator) {
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
    // 처리기가 알린 본문 타입이다(CookContext::bodyTypes).
    Array<TypeId> bodyTypes;
    ContentHash contentHash{};
};

// 처리기와 그 등록 표다(시험 한도를 바꾼 둘째 처리기도 같은 모양).
struct PrefabCookRig {
    PrefabCookRig(Allocator& allocator, TypeRegistry& types) noexcept
        : table(allocator, types, fallback), processor(allocator) {
        ready = RegisterPrefabCookProcessor(&processor, table).IsOk();
    }

    DefaultCookProcessor fallback;
    CookProcessorTable table;
    PrefabCookProcessor processor;
    bool ready = false;
};

// SavePrefab이 더한 Component마다 NodeGuid를 준다(handle 순 표).
struct CookComponentGuids {
    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const CookComponentGuids*>(user);
        for (usize index = 0; index < self->count; ++index) {
            if (self->handles[index] == handle) {
                return Result<Guid>::Success(Guid{CookComponentNodeHigh, index + 1});
            }
        }

        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    bool Add(ObjectHandle handle) noexcept {
        if (handle.IsNull() || count == MaxCookComponents) {
            return false;
        }

        handles[count++] = handle;
        return true;
    }

    PrefabNodeGuids Guids() noexcept {
        return PrefabNodeGuids{&CookComponentGuids::Lookup, this};
    }

    ObjectHandle handles[MaxCookComponents] = {};
    usize count = 0;
};

bool CookHasImport(const PackageContents& contents, uint64 asset) noexcept {
    for (const PackageImportEntry& entry : contents.imports) {
        if (entry.asset == FixedId(asset)) {
            return true;
        }
    }

    return false;
}

bool CookHasDependency(const PackageContents& contents, uint64 asset,
                       PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset) && entry.kind == kind) {
            return true;
        }
    }

    return false;
}

bool CookMentions(const PackageContents& contents, uint64 asset) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset)) {
            return true;
        }
    }

    return CookHasImport(contents, asset);
}

bool CookSameGuids(Span<const Guid> a, Span<const Guid> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!(a[index] == b[index])) {
            return false;
        }
    }

    return true;
}

bool CookSameAddress(const PrefabNodeAddress& a, const PrefabNodeAddress& b) noexcept {
    return a.node == b.node && CookSameGuids(a.instancePath.View(), b.instancePath.View());
}

// 두 쿠킹 원형이 같은 byte·같은 칸(노드 정보·경로 행·경로 번호·별칭)·같은 키인지다.
bool CookSameArchetype(Allocator& allocator, const PrefabArchetype& a,
                       const PrefabArchetype& b) noexcept {
    PrefabCookedFields left(allocator);
    PrefabCookedFields right(allocator);
    if (!MakePrefabCookedFields(a, left) || !MakePrefabCookedFields(b, right)) {
        return false;
    }

    // 쿠킹 원형은 그래프 하나 이하다(PF8c2).
    const Span<const uint8> leftBody =
        a.Graphs().IsEmpty() ? Span<const uint8>() : a.Graphs()[0].body.View();
    const Span<const uint8> rightBody =
        b.Graphs().IsEmpty() ? Span<const uint8>() : b.Graphs()[0].body.View();
    if (!(left.cookedRevision == right.cookedRevision) || leftBody.Size() != rightBody.Size() ||
        (!leftBody.IsEmpty() && memcmp(leftBody.Data(), rightBody.Data(), leftBody.Size()) != 0) ||
        left.objectCount != right.objectCount || left.nodeInfo.Size() != right.nodeInfo.Size() ||
        left.cookedPaths.Size() != right.cookedPaths.Size() ||
        left.cookedNodePaths.Size() != right.cookedNodePaths.Size() ||
        left.cookedAliases.Size() != right.cookedAliases.Size() ||
        left.cookedPathAliases.Size() != right.cookedPathAliases.Size()) {
        return false;
    }

    for (usize index = 0; index < left.nodeInfo.Size(); ++index) {
        if (!(left.nodeInfo[index].node == right.nodeInfo[index].node) ||
            left.nodeInfo[index].kind != right.nodeInfo[index].kind) {
            return false;
        }
    }

    for (usize index = 0; index < left.cookedPaths.Size(); ++index) {
        const PrefabCookedPath& l = left.cookedPaths[index];
        const PrefabCookedPath& r = right.cookedPaths[index];
        if (!CookSameGuids(l.path.View(), r.path.View()) ||
            !CookSameGuids(l.entityPath.View(), r.entityPath.View()) || !(l.prefab == r.prefab) ||
            l.transforms.Size() != r.transforms.Size()) {
            return false;
        }
    }

    for (usize index = 0; index < left.cookedNodePaths.Size(); ++index) {
        if (left.cookedNodePaths[index] != right.cookedNodePaths[index]) {
            return false;
        }
    }

    for (usize index = 0; index < left.cookedAliases.Size(); ++index) {
        if (!CookSameAddress(left.cookedAliases[index].from, right.cookedAliases[index].from) ||
            !CookSameAddress(left.cookedAliases[index].to, right.cookedAliases[index].to)) {
            return false;
        }
    }

    for (usize index = 0; index < left.cookedPathAliases.Size(); ++index) {
        if (!CookSameGuids(left.cookedPathAliases[index].from.View(),
                           right.cookedPathAliases[index].from.View()) ||
            !CookSameGuids(left.cookedPathAliases[index].to.View(),
                           right.cookedPathAliases[index].to.View())) {
            return false;
        }
    }

    auto shape = SamePrefabArchetypeShape(allocator, a, b);
    return shape && shape.Value();
}

// 로드 Registry에 읽은 쿠킹 패키지다.
struct CookLoaded {
    const Package* package = nullptr;
    ObjectHandle asset{};
};

// 쿠킹 장면이다: 저장 장면(편집기 패키지 집합·편집 World), 처리기, 쿠킹 패키지를 읽는 Registry와
// Cooked 원형 캐시, 게임 World.
struct PrefabCookScene {
    explicit PrefabCookScene(const char* name) noexcept
        : save(name), profile(save.scene.env.allocator),
          rig(save.scene.env.allocator, save.scene.env.types), gameCache(save.scene.env.allocator),
          loaded(save.scene.env.allocator) {
        ready = save.ready && rig.ready && profile.id.TryAssign("Windows").IsOk() && MakeLoad();
    }

    ~PrefabCookScene() {
        gamePrefabs.Reset();
        if (game.Get() != nullptr) {
            CHECK(game->Shutdown());
        }

        game.Reset();
        loaded.Clear();
        load.Reset();
    }

    Allocator& Alloc() noexcept {
        return save.scene.env.allocator;
    }

    TypeRegistry& Types() noexcept {
        return save.scene.env.types;
    }

    World& Editor() noexcept {
        return *save.side.world;
    }

    bool MakeLoad() noexcept {
        RegistryOptions options;
        options.names = &save.scene.env.names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(Alloc(), Alloc(), Types(),
                                                       ContextId{CookLoadContextHigh, 1}, options);
        if (!made) {
            return false;
        }

        load = Move(made.Value());
        return true;
    }

    bool NewPrefab(uint64 id, const char* path) noexcept {
        return save.NewPrefab(id, path);
    }

    // id를 처리기(null이면 장면 처리기)로 쿠킹한다.
    Result<void> Cook(uint64 id, PrefabCookOutput& out,
                      const PrefabCookProcessor* processor = nullptr) noexcept {
        EditorPackageSet& set = *save.scene.set;
        auto package = set.Open(FixedId(id));
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        auto entry = save.scene.project.index.FindById(FixedId(id));
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        const EditorPackageInfo* info = set.Find(FixedId(id));
        uint64 opens = 0;
        EditorDependencyOpener opener(set, opens);
        CookContext context;
        context.allocator = &Alloc();
        context.registry = &set.Registry();
        context.access = set.Access();
        context.package = package.Value();
        context.entry = entry.Value();
        context.index = &save.scene.project.index;
        context.hooks = &save.scene.hooks;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = info != nullptr ? info->store : nullptr;
        context.sink = &out.sink;
        context.sidecar = &out.sidecar;
        context.failure = &out.failure;
        context.dependencies = &opener;
        context.warnings = &out.warnings;
        context.bodyTypes = &out.bodyTypes;
        auto cooked = (processor != nullptr ? *processor : rig.processor).Cook(context);
        out.contentHash = context.contentHash;
        return cooked;
    }

    // 쿠킹 패키지 byte를 로드 Registry에 읽는다(import 없는 패키지만).
    bool LoadCooked(Span<const uint8> bytes, CookLoaded& out) noexcept {
        Array<uint8> copy(Alloc());
        if (!copy.TryAppend(bytes)) {
            return false;
        }

        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made = UniquePtr<PackageLoadState>::TryMake(Alloc(), Alloc(), *load, Types(),
                                                         load->OwnerAccess(), options);
        if (!made || !made.Value()->Prepare(Move(copy), nullptr)) {
            return false;
        }

        ConstructionContext transaction(*load, load->OwnerAccess());
        PackageLoadState* states[] = {made.Value().Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(states, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots)) ||
            !loaded.TryPushBack(Move(roots[0]))) {
            return false;
        }

        out.package = Pointer<Package>(*load, handles[0]);
        auto child = load->FindChild(load->OwnerAccess(), handles[0], StringView());
        out.asset = child ? child.Value() : ObjectHandle{};
        return out.package != nullptr && CookedAsset(out) != nullptr;
    }

    // 읽은 쿠킹 패키지의 PrefabAsset이다.
    const PrefabAsset* CookedAsset(const CookLoaded& cooked) noexcept {
        return Pointer<PrefabAsset>(*load, cooked.asset);
    }

    // 읽은 쿠킹 패키지를 cache로 Cooked 구성 해석한다.
    SharedPtr<const PrefabArchetype> GameOf(const CookLoaded& cooked, uint64 id,
                                            PrefabArchetypeCache& cache) noexcept {
        const PrefabAsset* asset = CookedAsset(cooked);
        if (cooked.package == nullptr || asset == nullptr) {
            return {};
        }

        AssetDiagnostic failure;
        auto archetype =
            GetPrefabArchetype(cache, Alloc(), Types(), ClassDefaultsConfiguration::Cooked,
                               *cooked.package, *asset, FixedId(id), &failure);
        return archetype ? archetype.Value() : SharedPtr<const PrefabArchetype>();
    }

    // 쿠킹 패키지 byte를 로드 Registry에 읽고 Cooked 구성으로 해석한다(import 없는 패키지만).
    SharedPtr<const PrefabArchetype> Game(Span<const uint8> bytes, uint64 id) noexcept {
        CookLoaded cooked;
        return LoadCooked(bytes, cooked) ? GameOf(cooked, id, gameCache)
                                         : SharedPtr<const PrefabArchetype>();
    }

    // id의 편집기 패키지와 그 PrefabAsset이다.
    bool EditorPackage(uint64 id, const Package*& package, const PrefabAsset*& asset) noexcept {
        EditorPackageSet& set = *save.scene.set;
        auto opened = set.Open(FixedId(id));
        if (!opened) {
            return false;
        }

        auto child = set.Registry().FindChild(set.Access(), opened.Value(), StringView());
        package = Pointer<Package>(set.Registry(), opened.Value());
        asset = child ? Pointer<PrefabAsset>(set.Registry(), child.Value()) : nullptr;
        return package != nullptr && asset != nullptr;
    }

    // id의 편집기 원형이다(편집기 배치 공급 — Editor 구성).
    SharedPtr<const PrefabArchetype> EditorArchetype(uint64 id) noexcept {
        auto source = save.Archetype(id);
        return source ? source.Value().archetype : SharedPtr<const PrefabArchetype>();
    }

    // 편집기 원형에 쿠킹 평탄화를 직접 부른다(쿠킹 키는 편집기 공급으로 센 같은 걷기).
    bool Direct(uint64 id, PrefabCookedArchetype& out,
                uint32 flattenVersion = PrefabCookFlattenVersion) noexcept {
        SharedPtr<const PrefabArchetype> editor = EditorArchetype(id);
        const PrefabResolveSources sources = MakeEditorPrefabResolveSources(save.side.source);
        auto revision = ComputePrefabCookedRevision(sources, Alloc(), Types(), FixedId(id), nullptr,
                                                    flattenVersion);
        return editor.Get() != nullptr && revision &&
               CookPrefabArchetype(Alloc(), Types(), &save.scene.env.names, *editor,
                                   revision.Value(), out)
                   .IsOk();
    }

    // id의 유도 키다(처리기 WriteDerivedKey — 색인 항목 그대로).
    Result<ContentHash> Derived(uint64 id, const PrefabCookProcessor& processor) noexcept {
        auto entry = save.scene.project.index.FindById(FixedId(id));
        if (!entry) {
            return Result<ContentHash>::Failure(entry.Error());
        }

        NuggetKeyWriter writer;
        auto wrote = processor.WriteDerivedKey(writer, *entry.Value(), save.scene.project.index);
        if (!wrote) {
            return Result<ContentHash>::Failure(wrote.Error());
        }

        return writer.Finish();
    }

    // Cooked 구성 PrefabWorld를 묶은 게임 World를 만든다(처음 한 번).
    bool StartGame() noexcept {
        if (game.Get() != nullptr) {
            return true;
        }

        game = save.scene.MakeWorld("PrefabCookGame", CookGameSalt, WorldKind::Game);
        if (game.Get() == nullptr) {
            return false;
        }

        PrefabWorldDesc desc;
        desc.world = game.Get();
        desc.cache = &gameCache;
        desc.configuration = ClassDefaultsConfiguration::Cooked;
        auto made = PrefabWorld::Create(Alloc(), desc);
        if (!made) {
            return false;
        }

        gamePrefabs = Move(made.Value());
        return true;
    }

    // 쿠킹 원형을 게임 World에, 편집기 원형을 편집 World에 spawn한다.
    Result<PrefabSpawnResult>
    SpawnGame(const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        if (!StartGame()) {
            return Result<PrefabSpawnResult>::Failure(ErrorCode::InvalidArgument);
        }

        SpawnPrefabParams params;
        params.level = game->PersistentLevel();
        return SpawnPrefabArchetype(*gamePrefabs, archetype, params);
    }

    Result<PrefabSpawnResult>
    SpawnEditor(const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        SpawnPrefabParams params;
        params.level = save.side.level;
        return SpawnPrefabArchetype(*save.side.prefabs, archetype, params);
    }

    SaveScene save;
    TargetProfile profile;
    PrefabCookRig rig;
    UniquePtr<ObjectRegistry> load;
    PrefabArchetypeCache gameCache;
    Array<RootRef<Object>> loaded;
    UniquePtr<World> game;
    UniquePtr<PrefabWorld> gamePrefabs;
    bool ready = false;
};

// 바깥 prefab을 저장한다: 본문 SubobjectActor 하나(part = CookOuterSetting)와 PrefabId 중첩
// 하나(instance, x = FirstX). 본문 Actor를 body에 둔다.
Result<void> SaveCookOuter(SaveScene& save, uint64 id, Guid instance, ObjectHandle& body,
                           Span<const PrefabNodeAlias> aliases = {},
                           Span<const PrefabPathAlias> pathAliases = {}) noexcept {
    auto nested = save.Place(instance, PrefabId, At(FirstX, 0.0, 0.0));
    if (!nested) {
        return Result<void>::Failure(nested.Error());
    }

    if (body.IsNull()) {
        body = save.Spawn<SubobjectActor>();
    }

    if (body.IsNull() || !SetPartSetting(*save.side.world, body, CookOuterSetting)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {body};
    PrefabSaveInput input = save.Input(ids, roots);
    input.aliases = aliases;
    input.pathAliases = pathAliases;
    auto saved = save.Save(input, id);
    return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
}

// 저작 잎 prefab(PrefabId) root Actor의 NodeGuid다.
Guid CookLeafNode(SaveScene& save) noexcept {
    return EntityOf(*save.scene.author, save.scene.authored);
}

// OuterId를 노드 별칭([CookOldNode], 본문 Actor) → 본문 Actor와 접두 별칭 [CookOldNested,
// CookOldLayer] → [FirstInstance]과 함께 저장한다.
Result<void> SaveAliasedOuter(SaveScene& save, ObjectHandle& body) noexcept {
    Allocator& allocator = save.scene.env.allocator;
    body = save.Spawn<SubobjectActor>();
    if (body.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PrefabNodeAlias alias(allocator);
    alias.from.node = EntityOf(*save.side.world, body);
    alias.to = alias.from.node;
    PrefabPathAlias path(allocator);
    path.to = FirstInstance;
    const Guid old[] = {CookOldNested, CookOldLayer};
    if (!alias.from.instancePath.TryPushBack(CookOldNode) || !path.from.TryAppend(old)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const PrefabNodeAlias aliases[] = {Move(alias)};
    const PrefabPathAlias pathAliases[] = {Move(path)};
    return SaveCookOuter(save, OuterId, FirstInstance, body, aliases, pathAliases);
}

// 바깥 prefab variant를 저장한다(본문 Actor part 값을 setting으로 바꾼 override 하나).
Result<void> SaveCookVariant(SaveScene& save, uint64 variant, uint64 base, Guid bodyNode,
                             int32 setting) noexcept {
    auto edit = PlaceVariantEdit(save, base, variant);
    if (!edit) {
        return Result<void>::Failure(edit.Error());
    }

    auto actor = FindPrefabNode(*save.side.prefabs, edit.Value(), bodyNode);
    if (!actor || !SetPartSetting(*save.side.world, actor.Value(), setting)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto saved = save.Save(VariantInput(save, edit.Value()), variant);
    return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
}

// level에 실행 중 spawn한 Actor 수다(프리팹 spawn은 SpawnedActors에 든다).
usize CookActorCount(World& world, ObjectHandle level) noexcept {
    auto count = world.With<Level>(
        level, [](Level& value) noexcept { return value.SpawnedActors().Size(); });
    return count ? count.Value() : 0;
}

// level에 spawn한 Actor 가운데 SubobjectActor의 part 값 합이다(값 비교).
int64 CookPartSum(World& world, ObjectHandle level) noexcept {
    Array<ObjectHandle> actors(world.Objects().ObjectAllocator());
    (void)world.With<Level>(
        level, [&](Level& value) noexcept { (void)actors.TryAppend(value.SpawnedActors()); });
    int64 sum = 0;
    for (const ObjectHandle actor : actors) {
        const int32 setting = PartSetting(world, actor);
        sum += setting < 0 ? 0 : setting;
    }

    return sum;
}

} // namespace

// 기준·중첩·별칭이 있는 prefab(variant V → 바깥 O → 잎 L)을 쿠킹하면 쿠킹 패키지를 게임 해석한
// 원형이 같은 편집기 원천의 편집기 원형에 평탄화를 직접 부른 결과와 같은 byte·같은 경로 행·같은
// 별칭·같은 키다(16.37.2절 C3·C5 — 쿠커와 게임이 같은 함수로 같은 키). 쿠킹 패키지는 기준·중첩
// prefab을 import하지도 의존하지도 않는다.
TEST(PrefabCook_FlattenedEqualsCookedConfigResolved) {
    PrefabCookScene scene("prefab-cook-flattened");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookVariantId, CookVariantPath));
    ObjectHandle body{};
    REQUIRE(SaveAliasedOuter(scene.save, body));
    const Guid bodyNode = EntityOf(scene.Editor(), body);
    REQUIRE(SaveCookVariant(scene.save, CookVariantId, OuterId, bodyNode, ChangedSetting));

    for (const uint64 id : {static_cast<uint64>(OuterId), CookVariantId}) {
        PrefabCookOutput out(scene.Alloc());
        REQUIRE(scene.Cook(id, out));
        CHECK(out.failure.code == AssetDiagnosticCode::None);
        CHECK(out.warnings.IsEmpty());
        SharedPtr<const PrefabArchetype> game = scene.Game(out.sink.Bytes(), id);
        REQUIRE(game.Get() != nullptr);
        CHECK(game->Configuration() == ClassDefaultsConfiguration::Cooked);
        CHECK(game->VariantBase().IsNull());
        CHECK(game->ResolveIssues().IsEmpty());
        CHECK(game->LayeredNested().IsEmpty());
        PrefabCookedArchetype direct(scene.Alloc());
        REQUIRE(scene.Direct(id, direct));
        CHECK(direct.omitted == 0);
        CHECK(CookSameArchetype(scene.Alloc(), *game, *direct.archetype));

        PackageReadOptions read;
        auto contents = ReadPackage(scene.Alloc(), out.sink.Bytes(), read);
        REQUIRE(contents);
        CHECK(!CookMentions(contents.Value(), OuterId));
        CHECK(!CookMentions(contents.Value(), PrefabId));
    }
}

// 같은 원천을 두 번 쿠킹하면 같은 byte다(키 포함 — 별칭 정렬·경로 행 순서가 결정적이다).
TEST(PrefabCook_IsDeterministic) {
    PrefabCookScene scene("prefab-cook-deterministic");
    REQUIRE(scene.ready);
    ObjectHandle body{};
    REQUIRE(SaveAliasedOuter(scene.save, body));
    PrefabCookOutput first(scene.Alloc());
    PrefabCookOutput second(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, first));
    REQUIRE(scene.Cook(OuterId, second));
    const Span<const uint8> a = first.sink.Bytes();
    const Span<const uint8> b = second.sink.Bytes();
    REQUIRE(a.Size() == b.Size());
    CHECK(memcmp(a.Data(), b.Data(), a.Size()) == 0);
}

// 콘텐츠 해시는 만들 객체로만 정해진다(Docs/Design/GameNetworking 6.69절). 값 하나를 고치면
// 달라지고 되돌리면 같다. EditorOnly 노드를 더하면 편집 원본의 개정이 바뀌어 패키지 byte는 다르지만
// 게임이 만드는 것은 같으므로 해시도 같다.
TEST(PrefabCook_ContentHashFollowsTheGameObjects) {
    PrefabCookScene scene("prefab-cook-content");
    REQUIRE(scene.ready);
    CHECK(scene.rig.processor.HasContentHash());
    REQUIRE(scene.NewPrefab(CookStripId, CookStripPath));
    World& world = scene.Editor();
    const ObjectHandle kept = scene.save.Spawn<SubobjectActor>();
    REQUIRE(SetPartSetting(world, kept, CookOuterSetting));
    CookComponentGuids guids;
    const auto cook = [&](PrefabCookOutput& out) noexcept {
        const ObjectHandle roots[] = {kept};
        PrefabSaveInput input = scene.save.Input({}, roots);
        input.guids = guids.Guids();
        return scene.save.Save(input, CookStripId) && scene.Cook(CookStripId, out) &&
               !(out.contentHash == ContentHash{});
    };
    PrefabCookOutput base(scene.Alloc());
    REQUIRE(cook(base));

    REQUIRE(SetPartSetting(world, kept, ChangedSetting));
    PrefabCookOutput changed(scene.Alloc());
    REQUIRE(cook(changed));
    CHECK(changed.contentHash != base.contentHash);

    REQUIRE(SetPartSetting(world, kept, CookOuterSetting));
    PrefabCookOutput restored(scene.Alloc());
    REQUIRE(cook(restored));
    CHECK(restored.contentHash == base.contentHash);

    auto marker = world.AddComponent<EditorMarkerComponent>(kept);
    REQUIRE((marker && guids.Add(marker.Value())));
    PrefabCookOutput marked(scene.Alloc());
    REQUIRE(cook(marked));
    CHECK(marked.contentHash == base.contentHash);
    const Span<const uint8> before = base.sink.Bytes();
    const Span<const uint8> after = marked.sink.Bytes();
    CHECK(
        (before.Size() != after.Size() || memcmp(before.Data(), after.Data(), before.Size()) != 0));
}

// EditorOnly Actor·Component와 그 아래 노드는 쿠킹 원형에 없다(16.37.2절 C5 3·4): 남은 노드의 weak
// 참조는 null, EditorOnly 필드 값은 없음, 남은 Actor components에 빈 자리가 없다. 게임 World
// spawn이 그 모양이다.
TEST(PrefabCook_EditorOnlyStripped) {
    PrefabCookScene scene("prefab-cook-strip");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookStripId, CookStripPath));
    World& world = scene.Editor();
    const ObjectHandle kept = scene.save.Spawn<SubobjectActor>();
    const ObjectHandle editorActor = scene.save.Spawn<EditorMarkerActor>();
    auto marker = world.AddComponent<EditorMarkerComponent>(kept);
    auto probe = world.AddComponent<ReferenceProbeComponent>(kept);
    auto under = world.AddComponent<SubobjectSceneComponent>(editorActor);
    REQUIRE(marker && probe && under);
    const auto refer = [&](ReferenceProbeComponent& value) noexcept {
        value.weak = WeakObjectRef<Object>(marker.Value());
#if ROCKS_WITH_EDITOR_DATA
        return world.Objects().SetReference(world.Access(), probe.Value(), value.editorStrong,
                                            marker.Value());
#else
        return Result<void>::Success();
#endif
    };
    REQUIRE(world.With<ReferenceProbeComponent>(probe.Value(), refer));
    CookComponentGuids guids;
    REQUIRE(guids.Add(marker.Value()) && guids.Add(probe.Value()) && guids.Add(under.Value()));
    const ObjectHandle roots[] = {kept, editorActor};
    PrefabSaveInput input = scene.save.Input({}, roots);
    input.guids = guids.Guids();
    REQUIRE(scene.save.Save(input, CookStripId));

    SharedPtr<const PrefabArchetype> editor = scene.EditorArchetype(CookStripId);
    REQUIRE(editor.Get() != nullptr);
    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(CookStripId, out));
    SharedPtr<const PrefabArchetype> game = scene.Game(out.sink.Bytes(), CookStripId);
    REQUIRE(game.Get() != nullptr);
    // 빠지는 노드: EditorMarkerComponent, EditorMarkerActor, 그 아래 SubobjectSceneComponent.
    CHECK(game->NodeInfo().Size() + 3 == editor->NodeInfo().Size());
    REQUIRE(game->Graphs().Size() == 1);
    for (const WorldBodyType& row : game->Graphs()[0].types) {
        CHECK(row.type != GeneratedType<EditorMarkerComponent>::Id());
        CHECK(row.type != GeneratedType<EditorMarkerActor>::Id());
    }

    // 실행기에 알리는 타입은 쿠킹 원형의 표다(BuildTargets 3.15절 BD66 — 빠진 노드의 타입은 없다).
    REQUIRE(out.bodyTypes.Size() >= game->Graphs()[0].types.Size());
    bool hasActor = false;
    for (const TypeId& type : out.bodyTypes) {
        CHECK(type != GeneratedType<EditorMarkerComponent>::Id() &&
              type != GeneratedType<EditorMarkerActor>::Id());
        hasActor = hasActor || type == GeneratedType<SubobjectActor>::Id();
    }

    CHECK(hasActor);
    auto spawned = scene.SpawnGame(game);
    REQUIRE(spawned);
    World& gameWorld = *scene.game;
    // 남는 루트는 kept 하나다(EditorMarkerActor 루트는 빠진다).
    REQUIRE(spawned.Value().actors.Size() == 1);
    const ObjectHandle spawnedActor = spawned.Value().actors[0];
    Array<ObjectHandle> components(scene.Alloc());
    REQUIRE(gameWorld.With<Actor>(spawnedActor, [&](Actor& value) noexcept {
        return components.TryAppend(value.Components());
    }));
    // root·part·logic과 probe다(EditorMarkerComponent 자리는 남지 않는다).
    CHECK(components.Size() == 4);
    ObjectHandle spawnedProbe{};
    for (const ObjectHandle component : components) {
        CHECK(!component.IsNull());
        if (gameWorld.With<ReferenceProbeComponent>(component,
                                                    [](ReferenceProbeComponent&) noexcept {})) {
            spawnedProbe = component;
        }
    }

    REQUIRE(!spawnedProbe.IsNull());
    const auto refersToNothing = [](ReferenceProbeComponent& value) noexcept {
        bool empty = value.weak.Handle().IsNull();
#if ROCKS_WITH_EDITOR_DATA
        empty = empty && value.editorStrong.Handle().IsNull();
#endif
        return empty;
    };
    CHECK(gameWorld.With<ReferenceProbeComponent>(spawnedProbe, refersToNothing).Value());
}

// EditorOnly 검증 위반 셋은 각각 쿠킹 오류이고 진단 코드가 그 위반이다(16.37.2절 C5 2 —
// EditorOnly 클래스 선언 subobject는 MetaCompiler RMC3002가 막는다).
TEST(PrefabCook_EditorOnlyViolationsFail) {
    PrefabCookScene scene("prefab-cook-violations");
    REQUIRE(scene.ready);
    World& world = scene.Editor();
    const struct {
        uint64 id;
        const char* path;
    } prefabs[] = {
        {CookStrongId, CookStrongPath}, {CookRootId, CookRootPath}, {CookAttachId, CookAttachPath}};
    for (const auto& prefab : prefabs) {
        REQUIRE(scene.NewPrefab(prefab.id, prefab.path));
    }

    // 강한 참조: probe.strong → 같은 Actor의 EditorMarkerComponent.
    {
        const ObjectHandle actor = scene.save.Spawn<SubobjectActor>();
        auto marker = world.AddComponent<EditorMarkerComponent>(actor);
        auto probe = world.AddComponent<ReferenceProbeComponent>(actor);
        REQUIRE(marker && probe);
        REQUIRE(world.With<ReferenceProbeComponent>(
            probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
                return world.Objects().SetReference(world.Access(), probe.Value(), value.strong,
                                                    marker.Value());
            }));
        CookComponentGuids guids;
        REQUIRE(guids.Add(marker.Value()) && guids.Add(probe.Value()));
        const ObjectHandle roots[] = {actor};
        PrefabSaveInput input = scene.save.Input({}, roots);
        input.guids = guids.Guids();
        REQUIRE(scene.save.Save(input, CookStrongId));
    }

    // root: Actor root가 EditorMarkerScene.
    {
        const ObjectHandle actor = scene.save.Spawn<Actor>();
        auto marker = world.AddComponent<EditorMarkerScene>(actor);
        REQUIRE(marker);
        REQUIRE(world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(marker.Value()); }));
        CookComponentGuids guids;
        REQUIRE(guids.Add(marker.Value()));
        const ObjectHandle roots[] = {actor};
        PrefabSaveInput input = scene.save.Input({}, roots);
        input.guids = guids.Guids();
        REQUIRE(scene.save.Save(input, CookRootId));
    }

    // 부착: 일반 SceneComponent가 EditorMarkerScene에 붙는다(그 Scene은 일반 root에 붙는다).
    {
        const ObjectHandle actor = scene.save.Spawn<Actor>();
        auto root = world.AddComponent<SceneComponent>(actor);
        auto marker = world.AddComponent<EditorMarkerScene>(actor);
        auto child = world.AddComponent<SceneComponent>(actor);
        REQUIRE(root && marker && child);
        REQUIRE(world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
        REQUIRE(world.With<SceneComponent>(marker.Value(), [&](SceneComponent& value) noexcept {
            return value.AttachTo(root.Value());
        }));
        REQUIRE(world.With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
            return value.AttachTo(marker.Value());
        }));
        CookComponentGuids guids;
        REQUIRE(guids.Add(root.Value()) && guids.Add(marker.Value()) && guids.Add(child.Value()));
        const ObjectHandle roots[] = {actor};
        PrefabSaveInput input = scene.save.Input({}, roots);
        input.guids = guids.Guids();
        REQUIRE(scene.save.Save(input, CookAttachId));
    }

    const AssetDiagnosticCode expected[] = {AssetDiagnosticCode::EditorOnlyStrongReference,
                                            AssetDiagnosticCode::EditorOnlyRoot,
                                            AssetDiagnosticCode::EditorOnlyAttachment};
    for (usize index = 0; index < 3; ++index) {
        PrefabCookOutput out(scene.Alloc());
        auto cooked = scene.Cook(prefabs[index].id, out);
        CHECK(!cooked && cooked.Error() == ErrorCode::InvalidArgument);
        CHECK(out.failure.code == expected[index]);
        CHECK(out.failure.detail == 1);
        CHECK(out.sink.Bytes().IsEmpty());
    }
}

// EditorOnly 노드만 있는 prefab은 노드 0개로 쿠킹되고 Warning이다. 그것만 중첩한(본문 없는)
// prefab도 노드 0개로 쿠킹된다(16.37.2절 C5 오류 목록).
TEST(PrefabCook_OnlyEditorOnlyNodesCooksEmpty) {
    PrefabCookScene scene("prefab-cook-only-editor");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookEditorOnlyId, CookEditorOnlyPath));
    REQUIRE(scene.NewPrefab(CookEditorHolderId, CookEditorHolderPath));
    const ObjectHandle editorActor = scene.save.Spawn<EditorMarkerActor>();
    const ObjectHandle roots[] = {editorActor};
    REQUIRE(scene.save.Save(scene.save.Input({}, roots), CookEditorOnlyId));
    auto nested = scene.save.Place(FirstInstance, CookEditorOnlyId, Transform{});
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    REQUIRE(scene.save.Save(scene.save.Input(ids), CookEditorHolderId));

    for (const uint64 id : {CookEditorOnlyId, CookEditorHolderId}) {
        LogCount empty("has only editor-only nodes");
        PrefabCookOutput out(scene.Alloc());
        REQUIRE(scene.Cook(id, out));
        CHECK(empty.Count() == 1);
        SharedPtr<const PrefabArchetype> game = scene.Game(out.sink.Bytes(), id);
        REQUIRE(game.Get() != nullptr);
        CHECK(game->NodeInfo().IsEmpty());
        CHECK(game->Graphs().IsEmpty());
    }
}

// variant override가 기준에 없는 노드를 가리키면(기준을 그 노드 없이 다시 저장) 쿠킹
// 오류다(16.37.2절 C4 3 — 진단 코드 PrefabOverrideOrphaned).
TEST(PrefabCook_OrphanOverrideFails) {
    PrefabCookScene scene("prefab-cook-orphan");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookVariantId, CookVariantPath));
    ObjectHandle body{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, FirstInstance, body));
    REQUIRE(SaveCookVariant(scene.save, CookVariantId, OuterId, EntityOf(scene.Editor(), body),
                            ChangedSetting));
    // 기준 본문 Actor를 새 Actor로 바꿔 다시 저장한다(옛 NodeGuid는 고아).
    ObjectHandle replaced{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, SecondInstance, replaced));
    PrefabCookOutput out(scene.Alloc());
    auto cooked = scene.Cook(CookVariantId, out);
    CHECK(!cooked && cooked.Error() == ErrorCode::InvalidArgument);
    CHECK(out.failure.code == AssetDiagnosticCode::PrefabOverrideOrphaned);
    CHECK(out.sink.Bytes().IsEmpty());
}

namespace {

// 의존 시험 장면을 채운다: Hero·Leaf·Villain·Derived 원본을 프로젝트에 더하고, PrefabSoftActor
// 하나(plain = Hero Hard, lazy = Leaf Soft, EditorOnly = Villain, required = Hero)인 잎과 그것을
// 중첩한 바깥 prefab을 저장한다.
bool SaveCookSoftPrefabs(PrefabCookScene& scene) noexcept {
    PlacementScene& placement = scene.save.scene;
    if (!placement.project.files.AddFile("Derived.rasset", placement.sources.derived.View()) ||
        !placement.project.files.AddFile("Hero.rasset", placement.sources.hero.View()) ||
        !placement.project.files.AddFile("Villain.rasset", placement.sources.villain.View()) ||
        !placement.project.files.AddFile("Leaf.rasset", placement.sources.leaf.View()) ||
        !placement.project.Rebuild() || !scene.NewPrefab(CookSoftLeafId, CookSoftLeafPath) ||
        !scene.NewPrefab(CookSoftOuterId, CookSoftOuterPath)) {
        return false;
    }

    const ObjectHandle soft = scene.save.Spawn<PrefabSoftActor>();
    if (!scene.Editor().With<PrefabSoftActor>(soft, [](PrefabSoftActor& value) noexcept {
            return value.plain.TryAssign(FixedId(HeroId), "").IsOk() &&
                   value.lazy.TryAssign(FixedId(LeafId), "").IsOk() &&
#if ROCKS_WITH_EDITOR_DATA
                   value.editorOnly.TryAssign(FixedId(VillainId), "").IsOk() &&
#endif
                   value.required.TryAssign(FixedId(HeroId), "").IsOk();
        })) {
        return false;
    }

    const ObjectHandle roots[] = {soft};
    if (!scene.save.Save(scene.save.Input({}, roots), CookSoftLeafId)) {
        return false;
    }

    auto nested = scene.save.Place(FirstInstance, CookSoftLeafId, Transform{});
    if (!nested) {
        return false;
    }

    const PrefabInstanceId ids[] = {nested.Value()};
    return scene.save.Save(scene.save.Input(ids), CookSoftOuterId).IsOk();
}

} // namespace

// 쿠킹 의존은 펼친 본문의 Soft 쓰임을 다시 분류한 것이다(16.37.2절 C6): 중첩 본문의 plain 쓰임은
// Hard(import), LazyLoad 쓰임은 Soft(부분집합 규칙 — 중첩 prefab의 Soft 의존), EditorOnly 필드
// 대상은 의존이 아니고, 중첩 prefab은 import도 의존도 아니다.
TEST(PrefabCook_DependenciesFromFlattenedBody) {
    PrefabCookScene scene("prefab-cook-dependencies");
    REQUIRE(scene.ready);
    REQUIRE(SaveCookSoftPrefabs(scene));
    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(CookSoftOuterId, out));
    CHECK(out.warnings.IsEmpty());
    PackageReadOptions read;
    auto contents = ReadPackage(scene.Alloc(), out.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(CookHasImport(contents.Value(), HeroId));
    CHECK(CookHasDependency(contents.Value(), HeroId, PackageDependencyKind::Hard));
    CHECK(CookHasDependency(contents.Value(), LeafId, PackageDependencyKind::Soft));
    CHECK(!CookMentions(contents.Value(), VillainId));
    CHECK(!CookMentions(contents.Value(), CookSoftLeafId));
}

// Hard 닫힘({Hero, Base})이 예산을 넘으면 경고 진단(detail = 닫힘 수, related = 가장 큰 기여 직접
// 의존)이고 게시된다. 예산 안이면 경고가 없다(16.37.2절 C7).
TEST(PrefabCook_HardDependencyBudget) {
    PrefabCookScene scene("prefab-cook-budget");
    REQUIRE(scene.ready);
    REQUIRE(SaveCookSoftPrefabs(scene));
    PrefabCookRig tight(scene.Alloc(), scene.Types());
    REQUIRE(tight.ready);
    tight.processor.SetTestLimits(PrefabCookFlattenVersion, MaxPrefabCookClosure, CookTightBudget);
    PrefabCookOutput over(scene.Alloc());
    REQUIRE(scene.Cook(CookSoftOuterId, over, &tight.processor));
    REQUIRE(over.warnings.Size() == 1);
    CHECK(over.warnings[0].warning);
    CHECK(over.warnings[0].code == AssetDiagnosticCode::PrefabDependencyBudget);
    CHECK(over.warnings[0].setting == 2);
    CHECK(over.warnings[0].related == FixedId(HeroId));
    CHECK(!over.sink.Bytes().IsEmpty());

    PrefabCookOutput within(scene.Alloc());
    REQUIRE(scene.Cook(CookSoftOuterId, within));
    CHECK(within.warnings.IsEmpty());
}

// 저장 의존 표가 낡아(색인은 옛 저장, 메모리 본문은 새 대상) 닫힘 밖 대상을 쓰면
// MissingDependency다. 닫힘 걷기가 한도를 넘으면 쿠킹·유도 키가 CapacityExceeded다(16.37.2절
// C6·C8).
TEST(PrefabCook_StaleDependencyListFails) {
    PrefabCookScene scene("prefab-cook-stale");
    REQUIRE(scene.ready);
    PlacementScene& placement = scene.save.scene;
    REQUIRE(placement.project.files.AddFile("Derived.rasset", placement.sources.derived.View()));
    REQUIRE(placement.project.files.AddFile("Hero.rasset", placement.sources.hero.View()));
    REQUIRE(placement.project.files.AddFile("Leaf.rasset", placement.sources.leaf.View()));
    REQUIRE(placement.project.Rebuild());
    REQUIRE(scene.NewPrefab(CookStaleId, CookStalePath));
    const ObjectHandle actor = scene.save.Spawn<SaveActor>();
    auto assign = [&](uint64 target) noexcept {
        return scene.Editor()
            .With<SaveActor>(actor,
                             [&](SaveActor& value) noexcept {
                                 return value.asset.TryAssign(FixedId(target), "").IsOk();
                             })
            .IsOk();
    };
    const ObjectHandle roots[] = {actor};
    REQUIRE(assign(HeroId));
    REQUIRE(scene.save.Save(scene.save.Input({}, roots), CookStaleId));
    Array<uint8> old(scene.Alloc());
    REQUIRE(old.TryAppend(placement.project.files.Bytes(CookStaleFile)));
    REQUIRE(!old.IsEmpty());
    REQUIRE(assign(LeafId));
    REQUIRE(scene.save.Save(scene.save.Input({}, roots), CookStaleId));
    // 디스크를 옛 저장으로 되돌리고 색인만 다시 만든다(메모리 패키지는 새 본문).
    placement.project.files.Remove(CookStaleFile);
    REQUIRE(placement.project.files.AddFile(CookStaleFile, old.View()));
    REQUIRE(placement.project.Rebuild());
    PrefabCookOutput stale(scene.Alloc());
    auto cooked = scene.Cook(CookStaleId, stale);
    CHECK(!cooked && cooked.Error() == ErrorCode::NotFound);
    CHECK(stale.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(stale.failure.related == FixedId(LeafId));

    // 닫힘 한도: 대상과 Hero(색인 Hard)로 한도 하나를 넘는다.
    PrefabCookRig tight(scene.Alloc(), scene.Types());
    REQUIRE(tight.ready);
    tight.processor.SetTestLimits(PrefabCookFlattenVersion, CookTightClosure,
                                  PrefabCookHardDependencyBudget);
    PrefabCookOutput limited(scene.Alloc());
    auto capped = scene.Cook(CookStaleId, limited, &tight.processor);
    CHECK(!capped && capped.Error() == ErrorCode::CapacityExceeded);
    REQUIRE(scene.NewPrefab(CookSecondOuterId, CookSecondOuterPath));
    ObjectHandle body{};
    REQUIRE(SaveCookOuter(scene.save, CookSecondOuterId, FirstInstance, body));
    auto key = scene.Derived(CookSecondOuterId, tight.processor);
    CHECK(!key && key.Error() == ErrorCode::CapacityExceeded);
}

// 에셋은 있는데 안쪽 객체가 없는 값은 저장되고, 쿠킹도 없는 대상처럼 경고하고 뺀다(LevelPackage
// 2.4절).
TEST(PrefabCook_LostInnerObjectWarns) {
    PrefabCookScene scene("prefab-cook-inner-object");
    REQUIRE(scene.ready);
    PlacementScene& placement = scene.save.scene;
    REQUIRE(placement.project.files.AddFile("Leaf.rasset", placement.sources.leaf.View()));
    REQUIRE(placement.project.Rebuild());
    REQUIRE(scene.NewPrefab(CookStaleId, CookStalePath));
    const ObjectHandle actor = scene.save.Spawn<SaveActor>();
    REQUIRE(scene.Editor().With<SaveActor>(actor, [](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(LeafId), "Gone").IsOk();
    }));
    const ObjectHandle roots[] = {actor};
    REQUIRE(scene.save.Save(scene.save.Input({}, roots), CookStaleId));
    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(CookStaleId, out));
    REQUIRE(out.warnings.Size() == 1);
    CHECK(out.warnings[0].code == AssetDiagnosticCode::MissingDependency &&
          out.warnings[0].related == FixedId(LeafId));
    PackageReadOptions read;
    auto contents = ReadPackage(scene.Alloc(), out.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(!CookMentions(contents.Value(), LeafId));
}

// 쿠킹한 variant·중첩 prefab을 게임 World(Cooked)에 spawn하면 펼친 Actor 수·값이 편집기 spawn과
// 같고, 옛 주소(노드 별칭·접두 별칭)가 쿠킹 원형에서도 같은 노드로 간다(16.37.2절 C3).
TEST(PrefabCook_SpawnsInGameWorld) {
    PrefabCookScene scene("prefab-cook-spawn");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookVariantId, CookVariantPath));
    ObjectHandle body{};
    REQUIRE(SaveAliasedOuter(scene.save, body));
    const Guid bodyNode = EntityOf(scene.Editor(), body);
    REQUIRE(SaveCookVariant(scene.save, CookVariantId, OuterId, bodyNode, ChangedSetting));
    const Guid leafNode = CookLeafNode(scene.save);

    PrefabCookOutput outer(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, outer));
    SharedPtr<const PrefabArchetype> game = scene.Game(outer.sink.Bytes(), OuterId);
    REQUIRE(game.Get() != nullptr);
    const Guid oldNodePath[] = {CookOldNode};
    const Guid oldLayerPath[] = {CookOldNested, CookOldLayer};
    const Guid nestedPath[] = {FirstInstance};
    auto direct = game->FindNode(Span<const Guid>(), bodyNode);
    auto aliased = game->FindNode(Span<const Guid>(oldNodePath), bodyNode);
    auto leaf = game->FindNode(Span<const Guid>(nestedPath), leafNode);
    auto layered = game->FindNode(Span<const Guid>(oldLayerPath), leafNode);
    REQUIRE(direct && aliased && leaf && layered);
    CHECK(direct.Value() == aliased.Value());
    CHECK(leaf.Value() == layered.Value());

    PrefabCookOutput variant(scene.Alloc());
    REQUIRE(scene.Cook(CookVariantId, variant));
    SharedPtr<const PrefabArchetype> cookedVariant =
        scene.Game(variant.sink.Bytes(), CookVariantId);
    REQUIRE(cookedVariant.Get() != nullptr);
    SharedPtr<const PrefabArchetype> editorVariant = scene.EditorArchetype(CookVariantId);
    REQUIRE(editorVariant.Get() != nullptr);
    REQUIRE(scene.StartGame());
    World& gameWorld = *scene.game;
    // World가 처음부터 가진 Actor가 있을 수 있어 spawn 전후 증가분으로 비교한다.
    const usize gameActorsBefore = CookActorCount(gameWorld, gameWorld.PersistentLevel());
    const int64 gamePartsBefore = CookPartSum(gameWorld, gameWorld.PersistentLevel());
    REQUIRE(scene.SpawnGame(cookedVariant));
    const usize gameActors =
        CookActorCount(gameWorld, gameWorld.PersistentLevel()) - gameActorsBefore;
    const int64 gameParts = CookPartSum(gameWorld, gameWorld.PersistentLevel()) - gamePartsBefore;
    // 편집 World에는 저장에 쓴 Actor가 이미 있으므로 새 편집 World의 수·값으로 비교한다.
    UniquePtr<World> fresh = scene.save.scene.MakeWorld("PrefabCookEditorSpawn", 8);
    REQUIRE(fresh.Get() != nullptr);
    PrefabArchetypeCache freshCache(scene.Alloc());
    PrefabWorldDesc desc;
    desc.world = fresh.Get();
    desc.cache = &freshCache;
    desc.configuration = ClassDefaultsConfiguration::Editor;
    auto freshPrefabs = PrefabWorld::Create(scene.Alloc(), desc);
    REQUIRE(freshPrefabs);
    {
        const usize freshActorsBefore = CookActorCount(*fresh, fresh->PersistentLevel());
        const int64 freshPartsBefore = CookPartSum(*fresh, fresh->PersistentLevel());
        SpawnPrefabParams params;
        params.level = fresh->PersistentLevel();
        REQUIRE(SpawnPrefabArchetype(*freshPrefabs.Value(), editorVariant, params));
        CHECK(gameActors == CookActorCount(*fresh, fresh->PersistentLevel()) - freshActorsBefore);
        CHECK(gameActors == 2);
        CHECK(gameParts == CookPartSum(*fresh, fresh->PersistentLevel()) - freshPartsBefore);
        CHECK(gameParts == ChangedSetting + SubobjectActor::DefaultPartSetting);
    }

    freshPrefabs.Value().Reset();
    CHECK(fresh->Shutdown());
}

// 같은 처리기로 같은 중첩을 쓰는 두 prefab을 쿠킹하면 중첩 원형은 한 번만 해석한다(처리기 Editor
// 원형 캐시 — 16.37.2절 C4 2).
TEST(PrefabCook_SharedNestedResolvedOnce) {
    PrefabCookScene scene("prefab-cook-shared");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookSecondOuterId, CookSecondOuterPath));
    ObjectHandle first{};
    ObjectHandle second{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, FirstInstance, first));
    REQUIRE(SaveCookOuter(scene.save, CookSecondOuterId, SecondInstance, second));
    PrefabCookOutput a(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, a));
    const usize afterFirst = scene.rig.processor.Archetypes().Size();
    // 바깥과 중첩 잎이다.
    CHECK(afterFirst == 2);
    PrefabCookOutput b(scene.Alloc());
    REQUIRE(scene.Cook(CookSecondOuterId, b));
    CHECK(scene.rig.processor.Archetypes().Size() == afterFirst + 1);
}

// 중첩 prefab의 본문에 게임이 모르는 타입이 있으면 바깥의 유도 키가 바뀐다(Docs/Design/BuildTargets
// 3.15절 BD66). 본문에 없는 타입이면 그대로다.
TEST(PrefabCook_DerivedKeyFollowsUnavailableTypes) {
    PrefabCookScene scene("prefab-cook-unavailable");
    REQUIRE(scene.ready);
    ObjectHandle body{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, FirstInstance, body));
    // SaveActor는 중첩 잎(PrefabId)에만 있다.
    World& author = *scene.save.scene.author;
    auto level = author.With<Actor>(scene.save.scene.authored,
                                    [](Actor& value) noexcept { return value.GetLevel(); });
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto extra = author.SpawnActor<SaveActor>(params);
    REQUIRE(extra);
    const ObjectHandle leafRoots[] = {scene.save.scene.authored, extra.Value()};
    REQUIRE(SavePrefab(scene.Alloc(), *scene.save.scene.set, scene.save.scene.lock, author,
                       MakePrefabBodySaveInput(leafRoots), FixedId(PrefabId)));
    auto original = scene.Derived(OuterId, scene.rig.processor);
    REQUIRE(original);
    const struct {
        TypeId type;
        bool changes;
    } cases[] = {{GeneratedType<SubobjectActor>::Id(), true},
                 {GeneratedType<SaveActor>::Id(), true},
                 {GeneratedType<PrefabSoftActor>::Id(), false}};
    for (const auto& item : cases) {
        const CookUnavailableType row{.type = item.type,
                                      .typeName = String(scene.Alloc()),
                                      .plugin = String(scene.Alloc()),
                                      .module = String(scene.Alloc())};
        DefaultCookProcessor fallback;
        CookProcessorTable table(scene.Alloc(), scene.Types(), fallback);
        table.SetUnavailableTypes(Span<const CookUnavailableType>(&row, 1));
        PrefabCookProcessor processor(scene.Alloc());
        REQUIRE(RegisterPrefabCookProcessor(&processor, table));
        auto key = scene.Derived(OuterId, processor);
        REQUIRE(key);
        CHECK(!(key.Value() == original.Value()) == item.changes);
    }
}

// 유도 키는 대상 구성 닫힘 prefab들의 본문 타입을 따른다(16.37.2절 C8): 자기 본문 타입이 바뀌면
// 바뀌고, 중첩 prefab 본문 타입만 바뀌어도(바깥은 다시 저장하지 않음) 바깥 키가 바뀐다. 아무것도
// 바꾸지 않으면 그대로다.
TEST(PrefabCook_DerivedKeyFollowsBodyTypes) {
    PrefabCookScene scene("prefab-cook-derived");
    REQUIRE(scene.ready);
    ObjectHandle body{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, FirstInstance, body));
    auto before = scene.Derived(OuterId, scene.rig.processor);
    auto again = scene.Derived(OuterId, scene.rig.processor);
    REQUIRE(before && again);
    CHECK(before.Value() == again.Value());

    // 중첩 잎(PrefabId)에 SaveActor를 더해 다시 저장한다(본문 타입 SaveActor가 는다).
    World& author = *scene.save.scene.author;
    auto level = author.With<Actor>(scene.save.scene.authored,
                                    [](Actor& value) noexcept { return value.GetLevel(); });
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto extra = author.SpawnActor<SaveActor>(params);
    REQUIRE(extra);
    const ObjectHandle leafRoots[] = {scene.save.scene.authored, extra.Value()};
    REQUIRE(SavePrefab(scene.Alloc(), *scene.save.scene.set, scene.save.scene.lock, author,
                       MakePrefabBodySaveInput(leafRoots), FixedId(PrefabId)));
    auto nestedChanged = scene.Derived(OuterId, scene.rig.processor);
    REQUIRE(nestedChanged);
    CHECK(!(nestedChanged.Value() == before.Value()));

    // 자기 본문에 PrefabSoftActor를 더해 다시 저장한다.
    const ObjectHandle soft = scene.save.Spawn<PrefabSoftActor>();
    // required는 비울 수 없는 필드라 중첩 잎 prefab을 가리킨다.
    auto assigned = scene.Editor().With<PrefabSoftActor>(soft, [](PrefabSoftActor& value) noexcept {
        return value.required.TryAssign(FixedId(PrefabId), "").IsOk();
    });
    REQUIRE(assigned && assigned.Value());
    auto nested = scene.save.Place(SecondInstance, PrefabId, Transform{});
    REQUIRE(nested);
    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle roots[] = {body, soft};
    REQUIRE(scene.save.Save(scene.save.Input(ids, roots), OuterId));
    auto ownChanged = scene.Derived(OuterId, scene.rig.processor);
    REQUIRE(ownChanged);
    CHECK(!(ownChanged.Value() == nestedChanged.Value()));
}

// variant override가 더한 노드의 타입은 유도 키에 든다(16.37.2절 C8 — 태그가 추가 노드 타입을
// 담는다): 같은 기준·같은 닫힘이어도 SaveActor를 더한 variant의 유도 키가 다르다. 쿠킹 본문 표에도
// 그 타입이 든다.
TEST(PrefabCook_DerivedKeyFollowsAddedTypes) {
    PrefabCookScene scene("prefab-cook-derived-added");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookVariantId, CookVariantPath));
    REQUIRE(scene.NewPrefab(CookStrongId, CookStrongPath));
    ObjectHandle body{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, FirstInstance, body));
    REQUIRE(SaveCookVariant(scene.save, CookVariantId, OuterId, EntityOf(scene.Editor(), body),
                            ChangedSetting));
    auto edit = PlaceVariantEdit(scene.save, OuterId, CookStrongId);
    REQUIRE(edit);
    const ObjectHandle extra = scene.save.Spawn<SaveActor>();
    REQUIRE(!extra.IsNull());
    VariantFill fill{edit.Value(), {extra}, CookAddedNode};
    REQUIRE(scene.save.Save(VariantInput(scene.save, edit.Value(), fill.Inputs()), CookStrongId));

    auto plain = scene.Derived(CookVariantId, scene.rig.processor);
    auto added = scene.Derived(CookStrongId, scene.rig.processor);
    REQUIRE(plain && added);
    CHECK(!(plain.Value() == added.Value()));

    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(CookStrongId, out));
    SharedPtr<const PrefabArchetype> game = scene.Game(out.sink.Bytes(), CookStrongId);
    REQUIRE(game.Get() != nullptr);
    bool listed = false;
    REQUIRE(game->Graphs().Size() == 1);
    for (const WorldBodyType& row : game->Graphs()[0].types) {
        listed = listed || row.type == GeneratedType<SaveActor>::Id();
    }

    CHECK(listed);
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 유도 키가 묻는 클래스 공급이다: target만 Sparks 클래스로 답하고 그 함수가 쓰는 에셋은 asset이다.
class PrefabClassSource final : public ScriptClassCookSource {
public:
    Result<bool> WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept override {
        writer.WriteU32(salt);
        return Result<bool>::Success(type == target);
    }

    Result<void> AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept override {
        return type == target ? out.TryPushBack(asset) : Result<void>::Success();
    }

    TypeId target{};
    AssetId asset{};
    uint32 salt = 1;
};

// id의 쿠킹 대상에 처리기가 더하는 에셋이 wanted 하나인지(0이면 없는지) 본다.
bool CookAdds(PrefabCookScene& scene, uint64 id, uint64 wanted) noexcept {
    auto entry = scene.save.scene.project.index.FindById(FixedId(id));
    Array<AssetId> added(scene.Alloc());
    if (!entry || !scene.rig.processor.AppendCookDependencies(*entry.Value(), added)) {
        return false;
    }

    return wanted == 0 ? added.IsEmpty() : added.Size() == 1 && added[0] == FixedId(wanted);
}

} // namespace

// 본문에 든 클래스와 본문 값이 고른 클래스(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.4절): 중첩한
// prefab의 클래스 코드가 바뀌면 바깥 prefab의 유도 키도 바뀌고, 그 클래스가 함수에서 쓰는 에셋은
// 평탄화한 바깥 패키지의 Hard 의존이다. 값이 고른 클래스는 저장이 classTypes에 남긴다. 그 클래스가
// 없는 prefab은 키도 의존도 그대로다.
TEST(PrefabCook_ScriptClassesEnterKeysAndDependencies) {
    PrefabCookScene scene("prefab-cook-script-classes");
    REQUIRE(scene.ready);
    // 클래스가 쓰는 에셋(Hero)과 그 원형을 색인에 둔다.
    PlacementScene& placement = scene.save.scene;
    REQUIRE(placement.project.files.AddFile("Derived.rasset", placement.sources.derived.View()));
    REQUIRE(placement.project.files.AddFile("Hero.rasset", placement.sources.hero.View()));
    REQUIRE(placement.project.Rebuild());
    REQUIRE(scene.NewPrefab(CookSecondOuterId, CookSecondOuterPath));
    ObjectHandle body{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, FirstInstance, body));

    // CookSecondOuterId는 값이 CommandShapeKindPlain을 고른 Component를 지닌다.
    const ObjectHandle holder = scene.save.Spawn<SaveActor>();
    auto probe = scene.Editor().AddComponent<CommandShapeProbeComponent>(holder);
    REQUIRE(probe);
    REQUIRE(scene.Editor().With<CommandShapeProbeComponent>(
        probe.Value(), [](CommandShapeProbeComponent& value) noexcept {
            value.kind = ClassRef<CommandShapeKind>::Of<CommandShapeKindPlain>();
        }));
    CookComponentGuids guids;
    REQUIRE(guids.Add(probe.Value()));
    const ObjectHandle roots[] = {holder};
    PrefabSaveInput input = scene.save.Input({}, roots);
    input.guids = guids.Guids();
    REQUIRE(scene.save.Save(input, CookSecondOuterId));
    const PrefabAsset* picked = scene.save.Asset(CookSecondOuterId);
    REQUIRE(picked != nullptr);
    REQUIRE(picked->classTypes.Size() == 1);
    CHECK(picked->classTypes[0] == GeneratedType<CommandShapeKindPlain>::Id());
    CHECK(scene.save.Asset(OuterId)->classTypes.IsEmpty());

    // 중첩 잎의 본문 클래스(SubobjectActor)다. 바깥도 같은 클래스를 지니므로 잎만의 타입 대신 잎
    // 자신의 키로 다시 확인한다.
    PrefabClassSource source;
    source.target = GeneratedType<SubobjectActor>::Id();
    source.asset = FixedId(HeroId);
    auto bare = scene.Derived(OuterId, scene.rig.processor);
    auto bareLeaf = scene.Derived(PrefabId, scene.rig.processor);
    auto barePicked = scene.Derived(CookSecondOuterId, scene.rig.processor);
    REQUIRE(bare && bareLeaf && barePicked);
    CHECK(CookAdds(scene, OuterId, 0));
    scene.rig.processor.SetScriptClassCookSource(&source);
    auto keyed = scene.Derived(OuterId, scene.rig.processor);
    auto keyedLeaf = scene.Derived(PrefabId, scene.rig.processor);
    auto other = scene.Derived(CookSecondOuterId, scene.rig.processor);
    REQUIRE(keyed && keyedLeaf && other);
    CHECK(!(keyed.Value() == bare.Value()));
    CHECK(!(keyedLeaf.Value() == bareLeaf.Value()));
    CHECK(other.Value() == barePicked.Value());
    source.salt = 2;
    auto changed = scene.Derived(OuterId, scene.rig.processor);
    REQUIRE(changed);
    CHECK(!(changed.Value() == keyed.Value()));
    CHECK(CookAdds(scene, OuterId, HeroId));
    CHECK(CookAdds(scene, CookSecondOuterId, 0));

    // 평탄화한 바깥 패키지가 그 에셋을 Hard로 쥔다.
    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, out));
    auto contents = ReadPackage(scene.Alloc(), out.sink.Bytes(), PackageReadOptions{});
    REQUIRE(contents);
    CHECK(CookHasDependency(contents.Value(), HeroId, PackageDependencyKind::Hard));

    // 값이 고른 클래스도 같다. 공급을 다시 걸면 앞 프로그램의 에셋을 기억하지 않는다.
    source.target = GeneratedType<CommandShapeKindPlain>::Id();
    scene.rig.processor.SetScriptClassCookSource(&source);
    auto pickedKey = scene.Derived(CookSecondOuterId, scene.rig.processor);
    REQUIRE(pickedKey);
    CHECK(!(pickedKey.Value() == barePicked.Value()));
    CHECK(CookAdds(scene, CookSecondOuterId, HeroId));
    CHECK(CookAdds(scene, OuterId, 0));
    PrefabCookOutput pickedOut(scene.Alloc());
    REQUIRE(scene.Cook(CookSecondOuterId, pickedOut));
    auto pickedContents = ReadPackage(scene.Alloc(), pickedOut.sink.Bytes(), PackageReadOptions{});
    REQUIRE(pickedContents);
    CHECK(CookHasDependency(pickedContents.Value(), HeroId, PackageDependencyKind::Hard));
    PrefabCookOutput without(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, without));
    auto withoutContents = ReadPackage(scene.Alloc(), without.sink.Bytes(), PackageReadOptions{});
    REQUIRE(withoutContents);
    CHECK(!CookMentions(withoutContents.Value(), HeroId));
    // 공급을 떼면 본문 타입의 lease를 쥔 원형도 놓는다(그래야 프로그램을 닫을 수 있다).
    CHECK(scene.rig.processor.Archetypes().Size() != 0);
    CHECK(scene.rig.processor.CookSourceCount() != 0);
    scene.rig.processor.SetScriptClassCookSource(nullptr);
    CHECK(scene.rig.processor.Archetypes().Size() == 0);
    CHECK(scene.rig.processor.CookSourceCount() == 0);
}
#endif

// 노드 별칭의 대상이 EditorOnly 노드이고 접두 별칭이 그 별칭 from 경로로만 이어지면(대상 경로 행
// 없음), 쿠킹은 두 별칭을 모두 버리고 성공한다(옛 주소가 고아 — 16.37.2절 C5 5). 게임 해석도
// 통과한다.
TEST(PrefabCook_DroppedAliasDropsPathAlias) {
    PrefabCookScene scene("prefab-cook-dropped-alias");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookStripId, CookStripPath));
    Allocator& allocator = scene.Alloc();
    const ObjectHandle kept = scene.save.Spawn<SubobjectActor>();
    const ObjectHandle editorActor = scene.save.Spawn<EditorMarkerActor>();
    REQUIRE(!kept.IsNull() && !editorActor.IsNull());
    PrefabNodeAlias alias(allocator);
    alias.from.node = EntityOf(scene.Editor(), editorActor);
    alias.to = alias.from.node;
    PrefabPathAlias path(allocator);
    path.to = CookOldNode;
    const Guid old[] = {CookOldNested, CookOldLayer};
    REQUIRE(alias.from.instancePath.TryPushBack(CookOldNode));
    REQUIRE(path.from.TryAppend(old));
    const PrefabNodeAlias aliases[] = {Move(alias)};
    const PrefabPathAlias pathAliases[] = {Move(path)};
    const ObjectHandle roots[] = {kept, editorActor};
    PrefabSaveInput input = scene.save.Input({}, roots);
    input.aliases = aliases;
    input.pathAliases = pathAliases;
    REQUIRE(scene.save.Save(input, CookStripId));
    SharedPtr<const PrefabArchetype> editor = scene.EditorArchetype(CookStripId);
    REQUIRE(editor.Get() != nullptr);
    CHECK(editor->Aliases().Size() == 1);
    CHECK(editor->PathAliases().Size() == 1);

    PrefabCookOutput out(allocator);
    REQUIRE(scene.Cook(CookStripId, out));
    SharedPtr<const PrefabArchetype> game = scene.Game(out.sink.Bytes(), CookStripId);
    REQUIRE(game.Get() != nullptr);
    CHECK(game->Aliases().IsEmpty());
    CHECK(game->PathAliases().IsEmpty());
    CHECK(game->NodeInfo().Size() < editor->NodeInfo().Size());
}

// 평탄화 판(시험용 내부 인자)만 바꾸면 cookedRevision과 유도 키가 바뀐다(16.37.2절 C5 6).
TEST(PrefabCook_FlattenVersionChangesKeys) {
    PrefabCookScene scene("prefab-cook-flatten-version");
    REQUIRE(scene.ready);
    ObjectHandle body{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, FirstInstance, body));
    PrefabCookRig next(scene.Alloc(), scene.Types());
    REQUIRE(next.ready);
    next.processor.SetTestLimits(PrefabCookFlattenVersion + 1, MaxPrefabCookClosure,
                                 PrefabCookHardDependencyBudget);
    auto current = scene.Derived(OuterId, scene.rig.processor);
    auto bumped = scene.Derived(OuterId, next.processor);
    REQUIRE(current && bumped);
    CHECK(!(current.Value() == bumped.Value()));

    PrefabCookedArchetype now(scene.Alloc());
    PrefabCookedArchetype later(scene.Alloc());
    REQUIRE(scene.Direct(OuterId, now));
    REQUIRE(scene.Direct(OuterId, later, PrefabCookFlattenVersion + 1));
    CHECK(!(now.archetype->ResolvedRevision() == later.archetype->ResolvedRevision()));
    // 같은 판이면 쿠커가 쓴 키와 같다.
    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, out));
    SharedPtr<const PrefabArchetype> game = scene.Game(out.sink.Bytes(), OuterId);
    REQUIRE(game.Get() != nullptr);
    CHECK(game->ResolvedRevision() == now.archetype->ResolvedRevision());
}

namespace {

// 쿠킹 원형 시험이 쓰는 별칭 대상 밖 NodeGuid·경로 원소다.
constexpr Guid CookMissingNode{0x434f4f4b4d495353ull, 1};
// 정렬을 깨는 별칭 from 노드다(GuidLess로 가장 크다).
constexpr Guid CookLastNode{~0ull, ~0ull};

// 쿠킹 해석 입력의 한 칸을 바꿔 Cooked 구성으로 해석한 결과다.
struct CookedJudged {
    ErrorCode error = ErrorCode::None;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
};

template <class Edit>
CookedJudged JudgeCooked(PrefabCookScene& scene, const CookLoaded& cooked, uint64 id,
                         ClassDefaultsConfiguration configuration, Edit&& edit) noexcept {
    CookedJudged out;
    const PrefabAsset* asset = scene.CookedAsset(cooked);
    PrefabArchetypeInput input(scene.Alloc());
    if (asset == nullptr ||
        !CopyPrefabArchetypeInput(*cooked.package, *asset, FixedId(id), asset->cookedRevision,
                                  input) ||
        !edit(input)) {
        out.error = ErrorCode::InvalidArgument;
        out.code = AssetDiagnosticCode::None;
        CHECK(false);
        return out;
    }

    AssetDiagnostic failure;
    auto made =
        ResolvePrefabArchetype(scene.Alloc(), scene.Types(), configuration, Move(input), &failure);
    if (!made) {
        out.error = made.Error();
        out.code = failure.code;
        CHECK(failure.error == made.Error());
    }

    return out;
}

// 패키지 복사(CopyPrefabArchetypeInput)의 결과다.
CookedJudged CopyCooked(PrefabCookScene& scene, const Package& package, const PrefabAsset& asset,
                        uint64 id) noexcept {
    CookedJudged out;
    PrefabArchetypeInput input(scene.Alloc());
    AssetDiagnostic failure;
    auto copied = CopyPrefabArchetypeInput(package, asset, FixedId(id), asset.cookedRevision, input,
                                           &failure);
    if (!copied) {
        out.error = copied.Error();
        out.code = failure.code;
    }

    return out;
}

} // namespace

// 쿠킹 원형 해석의 거부(16.37.2절 C2·C3): 패키지 종류와 쿠킹 칸이 어긋나면 CorruptPackage,
// 쿠킹 asset에 구성 칸이 있으면 CorruptPackage, 쿠킹 입력을 Editor 구성으로 해석하면
// InvalidArgument, 경로 행 모양·별칭 충돌·대상 없는 별칭·대상 경로 행 없는 접두 별칭·별칭 정렬
// 위반은 CorruptData다.
TEST(PrefabCookedArchetype_RejectsWrongKindAndShape) {
    PrefabCookScene scene("prefab-cooked-reject");
    REQUIRE(scene.ready);
    ObjectHandle body{};
    REQUIRE(SaveAliasedOuter(scene.save, body));
    const Guid leafNode = CookLeafNode(scene.save);
    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, out));
    CookLoaded cooked;
    REQUIRE(scene.LoadCooked(out.sink.Bytes(), cooked));
    const PrefabAsset* cookedAsset = scene.CookedAsset(cooked);
    REQUIRE(cookedAsset != nullptr);
    REQUIRE(!cookedAsset->cookedAliases.IsEmpty() && !cookedAsset->cookedPathAliases.IsEmpty());
    REQUIRE(cookedAsset->cookedPaths.Size() > 1);
    const Package* editorPackage = nullptr;
    const PrefabAsset* editorAsset = nullptr;
    REQUIRE(scene.EditorPackage(OuterId, editorPackage, editorAsset));

    // 패키지 종류: 같은 종류끼리는 복사되고, 어긋나면 손상이다.
    CHECK(CopyCooked(scene, *cooked.package, *cookedAsset, OuterId).error == ErrorCode::None);
    for (const CookedJudged judged : {CopyCooked(scene, *cooked.package, *editorAsset, OuterId),
                                      CopyCooked(scene, *editorPackage, *cookedAsset, OuterId)}) {
        CHECK(judged.error == ErrorCode::CorruptData);
        CHECK(judged.code == AssetDiagnosticCode::CorruptPackage);
    }

    // 쿠킹 asset의 구성 칸(편집기 별칭)은 모양 검증이 손상으로 거부한다.
    {
        AssetDiagnostic plain;
        CHECK(ValidatePrefabComposition(scene.Alloc(), *cookedAsset, PrefabOverrideSource::Loaded,
                                        &plain));
        auto borrowed =
            scene.load->ResolveForWrite<PrefabAsset>(scene.load->OwnerAccess(), cooked.asset);
        REQUIRE(borrowed);
        auto pointer = borrowed.Value().Get();
        REQUIRE(pointer);
        PrefabAsset& writable = *pointer.Value();
        REQUIRE(writable.aliases.TryPushBack(PrefabNodeAlias(scene.Alloc())));
        AssetDiagnostic failure;
        auto valid = ValidatePrefabComposition(scene.Alloc(), writable,
                                               PrefabOverrideSource::Loaded, &failure);
        CHECK(!valid && valid.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
        writable.aliases.Clear();
    }

    auto keep = [](PrefabArchetypeInput&) noexcept { return true; };
    CHECK(JudgeCooked(scene, cooked, OuterId, ClassDefaultsConfiguration::Cooked, keep).error ==
          ErrorCode::None);
    CHECK(JudgeCooked(scene, cooked, OuterId, ClassDefaultsConfiguration::Editor, keep).error ==
          ErrorCode::InvalidArgument);

    auto corrupt = [&](auto&& edit) noexcept {
        const CookedJudged judged =
            JudgeCooked(scene, cooked, OuterId, ClassDefaultsConfiguration::Cooked, edit);
        CHECK(judged.error == ErrorCode::CorruptData);
        CHECK(judged.code != AssetDiagnosticCode::None);
    };
    // 경로 행 모양: 경로와 transform 수가 다르다.
    corrupt([](PrefabArchetypeInput& input) noexcept {
        return input.cookedPaths[1].transforms.TryPushBack(Transform{});
    });
    // 별칭 충돌: 같은 from이 다른 노드(중첩 잎 root)로도 간다.
    corrupt([&](PrefabArchetypeInput& input) noexcept {
        PrefabCookedAlias other(scene.Alloc());
        if (!GeneratedType<PrefabCookedAlias>::CopyValue(other, input.cookedAliases[0],
                                                         scene.Alloc())) {
            return false;
        }

        other.to.node = leafNode;
        other.to.instancePath.Clear();
        return other.to.instancePath.TryPushBack(FirstInstance).IsOk() &&
               input.cookedAliases.TryPushBack(Move(other)).IsOk();
    });
    // 대상 없는 별칭이다.
    corrupt([](PrefabArchetypeInput& input) noexcept {
        input.cookedAliases[0].to.node = CookMissingNode;
        return true;
    });
    // 대상 경로 행 없는 접두 별칭이다.
    corrupt([](PrefabArchetypeInput& input) noexcept {
        Array<Guid>& to = input.cookedPathAliases[0].to;
        to.Clear();
        return to.TryPushBack(CookMissingNode);
    });
    // 별칭 정렬 위반: from 노드가 가장 큰 별칭을 앞에 둔다.
    corrupt([&](PrefabArchetypeInput& input) noexcept {
        PrefabCookedAlias last(scene.Alloc());
        if (!GeneratedType<PrefabCookedAlias>::CopyValue(last, input.cookedAliases[0],
                                                         scene.Alloc())) {
            return false;
        }

        last.from.node = CookLastNode;
        return input.cookedAliases.TryInsert(Move(last), 0).IsOk();
    });
}

// 쿠킹 입력의 키는 저장한 cookedRevision이다(다시 세지 않는다 — 16.37.2절 C3). 쿠커가 센 값
// (ComputePrefabCookedRevision)과 같고, 편집기 패키지를 Cooked 구성으로 걸은 키와 다르다.
TEST(PrefabCookedArchetype_KeyIsStoredRevision) {
    PrefabCookScene scene("prefab-cooked-key");
    REQUIRE(scene.ready);
    ObjectHandle body{};
    REQUIRE(SaveCookOuter(scene.save, OuterId, FirstInstance, body));
    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, out));
    CookLoaded cooked;
    REQUIRE(scene.LoadCooked(out.sink.Bytes(), cooked));
    const PrefabAsset* asset = scene.CookedAsset(cooked);
    REQUIRE(asset != nullptr);
    const ContentHash stored = asset->cookedRevision;
    SharedPtr<const PrefabArchetype> game = scene.GameOf(cooked, OuterId, scene.gameCache);
    REQUIRE(game.Get() != nullptr);
    CHECK(game->ResolvedRevision() == stored);

    const PrefabResolveSources sources = MakeEditorPrefabResolveSources(scene.save.side.source);
    auto counted =
        ComputePrefabCookedRevision(sources, scene.Alloc(), scene.Types(), FixedId(OuterId));
    REQUIRE(counted);
    CHECK(counted.Value() == stored);
    PrefabArchetypeCache walkCache(scene.Alloc());
    PrefabResolveInput walked(scene.Alloc());
    REQUIRE(CollectPrefabResolveInput(sources, walkCache, scene.Alloc(), scene.Types(),
                                      ClassDefaultsConfiguration::Cooked, FixedId(OuterId),
                                      walked));
    CHECK(!(walked.rootKey == stored));

    // 저장 키를 바꾸면 새 캐시의 해석 키도 그 값이다(본문·칸에서 다시 세지 않는다).
    ContentHash changed = stored;
    changed.bytes[0] ^= 1;
    {
        auto borrowed =
            scene.load->ResolveForWrite<PrefabAsset>(scene.load->OwnerAccess(), cooked.asset);
        REQUIRE(borrowed);
        auto pointer = borrowed.Value().Get();
        REQUIRE(pointer);
        pointer.Value()->cookedRevision = changed;
    }

    PrefabArchetypeCache fresh(scene.Alloc());
    SharedPtr<const PrefabArchetype> rekeyed = scene.GameOf(cooked, OuterId, fresh);
    REQUIRE(rekeyed.Get() != nullptr);
    CHECK(rekeyed->ResolvedRevision() == changed);
}

namespace {

// variant 인스턴스에 더한 Component 하나의 NodeGuid를 주는 저장 입력이다.
struct CookAddedComponentGuid {
    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const CookAddedComponentGuid*>(user);
        return handle == self->component ? Result<Guid>::Success(self->node)
                                         : Result<Guid>::Failure(ErrorCode::NotFound);
    }

    static Result<void> Fill(PrefabInstanceId id, const PrefabInstanceRecord&,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<CookAddedComponentGuid*>(user);
        if (id == self->instance) {
            input.guids = PrefabNodeGuids{&CookAddedComponentGuid::Lookup, self};
        }

        return Result<void>::Success();
    }

    PrefabPlacementInputs Inputs() noexcept {
        return PrefabPlacementInputs{&CookAddedComponentGuid::Fill, this};
    }

    PrefabInstanceId instance;
    ObjectHandle component{};
    Guid node;
};

// variant가 더한 probe의 NodeGuid다.
constexpr Guid CookProbeNode{0x50524f42ull, 1};

} // namespace

// 경고성 진단만 있는 variant(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B8): variant 집합의 추가
// probe가 기준에서 지운 노드를 weak로 가리키면 PrefabReferenceToRemovedNode Warning이고 쿠킹은
// 성공한다(쿠킹 거부 진단은 고아·검토·타입 어긋남·부모 없음·별칭 충돌뿐).
TEST(PrefabCook_WarningIssuesDoNotFail) {
    PrefabCookScene scene("prefab-cook-warning-issues");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookVariantId, CookVariantPath));
    REQUIRE(prefab_level_cook_test::AuthorMarkedPrefab(scene.save.scene, true));
    {
        auto edit = PlaceVariantEdit(scene.save, PrefabId, CookVariantId);
        REQUIRE(edit);
        const PrefabInstanceRecord* record = scene.save.side.prefabs->FindInstance(edit.Value());
        REQUIRE(record != nullptr && !record->actors.IsEmpty());
        World& world = scene.Editor();
        const ObjectHandle actor = record->actors[0];
        const ObjectHandle extra =
            prefab_level_cook_test::FindComponent<SaveComponent>(world, actor);
        auto probe = world.AddComponent<ReferenceProbeComponent>(actor);
        REQUIRE(!extra.IsNull() && probe);
        REQUIRE(world.With<ReferenceProbeComponent>(probe.Value(),
                                                    [&](ReferenceProbeComponent& value) noexcept {
                                                        value.weak = WeakObjectRef<Object>(extra);
                                                    }));
        CookAddedComponentGuid guid;
        guid.instance = edit.Value();
        guid.component = probe.Value();
        guid.node = CookProbeNode;
        REQUIRE(
            scene.save.Save(VariantInput(scene.save, edit.Value(), guid.Inputs()), CookVariantId));
    }

    REQUIRE(prefab_level_cook_test::RemoveExtraPart(scene.save.scene));
    LogCount removed("PrefabReferenceToRemovedNode");
    REQUIRE(removed.started);
    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(CookVariantId, out));
    CHECK(out.failure.code == AssetDiagnosticCode::None);
    CHECK(!out.sink.Bytes().IsEmpty());
    CHECK(removed.Count() >= 1);
    SharedPtr<const PrefabArchetype> game = scene.Game(out.sink.Bytes(), CookVariantId);
    REQUIRE(game.Get() != nullptr);
    CHECK(game->Configuration() == ClassDefaultsConfiguration::Cooked);
}

// 4096 노드를 넘는 prefab(본문 SaveActor 1100개 + 3000 노드 prefab 중첩 둘)을 쿠킹 처리기로
// 쿠킹하면 쿠킹 패키지 cookedGraphs가 셋이고 그 byte 수 합이 본문 bulk 크기다. 패키지를 읽어 게임
// 해석한 원형은 그래프 셋·노드 7100이고 게임 World spawn이 Actor 7100개를
// 만든다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6 — 패키지 쓰기·읽기, 반사 한도,
// CopyPrefabArchetypeInput).
TEST(PrefabCook_Over4096PackageRoundTrip) {
    PrefabCookScene scene("prefab-cook-over-4096");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(CookBigInnerId, CookBigInnerPath));
    Array<ObjectHandle> innerRoots(scene.Alloc());
    for (uint32 index = 0; index < CookBigInnerNodes; ++index) {
        const ObjectHandle actor = scene.save.Spawn<SaveActor>();
        REQUIRE(!actor.IsNull());
        REQUIRE(innerRoots.TryPushBack(actor));
    }

    REQUIRE(scene.save.Save(scene.save.Input({}, innerRoots.View()), CookBigInnerId));
    auto first = scene.save.Place(FirstInstance, CookBigInnerId, At(FirstX, 0.0, 0.0));
    auto second = scene.save.Place(SecondInstance, CookBigInnerId, At(0.0, FirstX, 0.0));
    REQUIRE(first && second);
    Array<ObjectHandle> bodyRoots(scene.Alloc());
    for (uint32 index = 0; index < CookBigBodyNodes; ++index) {
        const ObjectHandle actor = scene.save.Spawn<SaveActor>();
        REQUIRE(!actor.IsNull());
        REQUIRE(bodyRoots.TryPushBack(actor));
    }

    const PrefabInstanceId nested[] = {first.Value(), second.Value()};
    REQUIRE(scene.save.Save(scene.save.Input(nested, bodyRoots.View()), OuterId));

    PrefabCookOutput out(scene.Alloc());
    REQUIRE(scene.Cook(OuterId, out));
    CHECK(out.failure.code == AssetDiagnosticCode::None);
    CookLoaded cooked;
    REQUIRE(scene.LoadCooked(out.sink.Bytes(), cooked));
    const PrefabAsset* asset = scene.CookedAsset(cooked);
    REQUIRE(asset != nullptr);
    const uint32 total = CookBigBodyNodes + 2 * CookBigInnerNodes;
    CHECK(asset->objectCount == total);
    CHECK(asset->nodeInfo.Size() == total);
    REQUIRE(asset->cookedGraphs.Size() == CookBigGraphs);
    usize bytes = 0;
    for (const PrefabCookedGraph& graph : asset->cookedGraphs) {
        bytes += graph.byteCount;
    }

    auto body = cooked.package->BulkBytes(asset->body, nullptr);
    REQUIRE(body);
    CHECK(body.Value().Size() == bytes);

    SharedPtr<const PrefabArchetype> game = scene.GameOf(cooked, OuterId, scene.gameCache);
    REQUIRE(game.Get() != nullptr);
    CHECK(game->NodeCount() == total);
    REQUIRE(game->Graphs().Size() == CookBigGraphs);
    CHECK(game->Graphs()[0].nodeCount == CookBigBodyNodes);
    auto spawned = scene.SpawnGame(game);
    REQUIRE(spawned);
    CHECK(spawned.Value().actors.Size() == total);
}

// 등록되지 않은 struct를 담은 InstancedStruct가 든 프리팹(Docs/Design/LevelPackage/
// 02-PackageFormat.ko.md 2.5절)이다. 게임 spawn과 SkipAndReport 편집 열기는 그 값만 비운다. 쿠킹,
// 편집기 spawn, Reject 열기는 값을 잃은 채 저장되거나 출시되지 않게 NotFound로 거부한다.
TEST(PrefabCook_UnknownStructIsClearedOnlyWhereNothingIsSaved) {
    using reflection_fixture::DefaultsPair;
    using world_fixture::PrefabOverrideActor;
    PrefabCookScene scene("prefab-cook-unknown-struct");
    REQUIRE(scene.ready);
    auto pair = GeneratedType<DefaultsPair>::Register(scene.Types());
    REQUIRE(pair);
    constexpr int32 KeptValue = 17;
    const ObjectHandle actor = scene.save.Spawn<PrefabOverrideActor>();
    REQUIRE(
        scene.Editor().With<PrefabOverrideActor>(actor, [&](PrefabOverrideActor& value) noexcept {
            value.value = KeptValue;
            REQUIRE(value.payload.Emplace<DefaultsPair>(
                scene.Types(), scene.Editor().Objects().ObjectAllocator()));
        }));
    REQUIRE(scene.NewPrefab(UnknownStructId, UnknownStructPath));
    const ObjectHandle roots[] = {actor};
    REQUIRE(scene.save.Save(scene.save.Input({}, roots), UnknownStructId));
    PrefabCookOutput known(scene.Alloc());
    REQUIRE(scene.Cook(UnknownStructId, known));
    SharedPtr<const PrefabArchetype> cooked = scene.Game(known.sink.Bytes(), UnknownStructId);
    SharedPtr<const PrefabArchetype> editor = scene.EditorArchetype(UnknownStructId);
    REQUIRE(cooked.Get() != nullptr && editor.Get() != nullptr);

    REQUIRE(scene.Editor().With<PrefabOverrideActor>(
        actor, [](PrefabOverrideActor& value) noexcept { value.payload.Reset(); }));
    REQUIRE(scene.Types().Unregister(pair.Value()));
    const auto cleared = [&](World& world, ObjectHandle spawned) noexcept {
        auto read =
            world.With<PrefabOverrideActor>(spawned, [&](PrefabOverrideActor& value) noexcept {
                return value.value == KeptValue && value.payload.IsEmpty();
            });
        return read && read.Value();
    };

    auto game = scene.SpawnGame(cooked);
    REQUIRE(game);
    REQUIRE(game.Value().actors.Size() == 1);
    CHECK(cleared(*scene.game, game.Value().actors[0]));
    CHECK(game.Value().retypedFields == 0);

    PrefabCookOutput refused(scene.Alloc());
    CHECK(scene.Cook(UnknownStructId, refused).Error() == ErrorCode::NotFound);
    CHECK(scene.SpawnEditor(editor).Error() == ErrorCode::NotFound);

    // 저장한 Actor와 entityGuid가 겹치지 않게 먼저 없앤다.
    REQUIRE(scene.Editor().DestroyActor(actor));
    REQUIRE(scene.Editor().Settle());
    PrefabEditSession rejected(scene.Alloc());
    CHECK(OpenPrefabForEditing(*scene.save.side.prefabs, editor, scene.save.side.level,
                               RetypedFieldPolicy::Reject, rejected)
              .Error() == ErrorCode::NotFound);
    CHECK(rejected.Actors().IsEmpty());

    PrefabEditSession session(scene.Alloc());
    REQUIRE(OpenPrefabForEditing(*scene.save.side.prefabs, editor, scene.save.side.level,
                                 RetypedFieldPolicy::SkipAndReport, session));
    CHECK(session.RetypedFields() == 1);
    REQUIRE(session.Actors().Size() == 1);
    CHECK(cleared(scene.Editor(), session.Actors()[0]));
}

} // namespace rocks::prefab_placement_test::cook_test_file
