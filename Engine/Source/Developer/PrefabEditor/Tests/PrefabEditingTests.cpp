#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabDuplicateRecord.h>
#include <PrefabEditor/PrefabCook.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabEditing.h>
#include <Prefab/PrefabSpawn.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 편집기 프리팹 저장 시험이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4·11.8절 PF2c):
// 편집 World의 Actor로 프리팹 패키지를 저장하고 다시 열어 다중 root로 해석하며, 의존 분류·자기
// 참조·거부(읽기 전용·안전 지점·타입·Level 소속·원형 밖 참조 — 패키지 바뀜 없음)·대표 표지·본문
// 타입 태그·복제의 자기 참조 바꾸기와 contentRevision 확인·쿠킹 거부를 본다. 해석된 원형
// 캐시(11.5절 PF2d)의 편집기 형태와 편집 World로 열기(09-Pf3Spawn.ko.md 12.7절 PF3d)도 여기서
// 본다(편집기 패키지가 있어야 한다).
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabEventComponent;
using world_fixture::PrefabHookActor;
using world_fixture::PrefabSoftActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;

namespace prefab_editing_tests_file {

namespace {

constexpr uint64 PrefabId = 5601;
constexpr uint64 CopyId = 5602;
constexpr uint64 OtherPrefabId = 5603;
constexpr const char* PrefabPath = "/Game/Prefabs/Crate";
constexpr int32 ChangedScore = 9;
// SubobjectActor의 선언 subobject 수다(root·part·logic).
constexpr usize ActorSubobjects = 3;
constexpr Guid PartNode{0x5041525447554944ull, 1};
constexpr Guid ProbeNode{0x50524f4245000000ull, 1};
constexpr uint64 ReaderContextKind = 0x50524652ull;
// PrefabSoftActor::lazyBag 멤버 서술 id의 앞 절반이다.
constexpr uint64 LazyBagDescIdHigh = 0x4c415a5942414700ull;
// 등록되지 않은 TypeId다(어느 byte 순서로 정렬해도 마지막이라 표 정렬을 깨지 않는다).
constexpr Guid UnknownType{~0ull, ~0ull};
// 의존 표에 없는 대상의 종류 표지다(PackageDependencyKind 값은 1부터).
constexpr PackageDependencyKind NoDependency = static_cast<PackageDependencyKind>(0);

// SaveActor 하나에 더한 Component 하나의 NodeGuid를 주는 콜백이다.
struct OneGuid {
    ObjectHandle node{};
    Guid guid{};

    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const OneGuid*>(user);
        return handle == self->node ? Result<Guid>::Success(self->guid)
                                    : Result<Guid>::Failure(ErrorCode::NotFound);
    }

    PrefabNodeGuids Guids() noexcept {
        return PrefabNodeGuids{&OneGuid::Lookup, this};
    }
};

// 프리팹 저장 장면이다: 시험 원본 패키지(Base·Derived·Leaf), 메모리 프로젝트, Prefab hook을 건
// 편집기 패키지 집합, 쓰기 잠금, 편집 World와 그 Level.
struct PrefabScene {
    explicit PrefabScene(const char* name) noexcept
        : sources(env.allocator), root(name), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types) {
        ready = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterPrefabTypes(env.modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk() &&
                MakeSources(env, sources) && root.made && project.ready && project.files.Ready() &&
                project.files.AddFile("Base.rasset", sources.base.View()) &&
                project.files.AddFile("Derived.rasset", sources.derived.View()) &&
                project.files.AddFile("Leaf.rasset", sources.leaf.View()) && project.Rebuild();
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
        ready = set->Initialize().IsOk() && lock.Acquire(project.layout, 0).IsOk() && MakeWorld();
    }

    ~PrefabScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    bool MakeWorld() noexcept {
        WorldDesc desc;
        desc.name = "PrefabEditing";
        desc.kind = WorldKind::Editor;
        desc.context = {0x504544ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        auto created = world->CreateLevel("Prefab");
        if (!created) {
            return false;
        }

        level = created.Value();
        return true;
    }

    // path의 빈 프리팹 패키지를 만든다(첫 SavePrefab이 파일을 만든다).
    bool NewPrefab(uint64 id, const char* path) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        return logical &&
               set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id)).IsOk();
    }

    template <class T>
    ObjectHandle Spawn(ObjectHandle in = {}) noexcept {
        SpawnParams params;
        params.level = in.IsNull() ? level : in;
        auto actor = world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    Result<PrefabSaveResult> Save(Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
                                  uint64 id = PrefabId,
                                  AssetDiagnostic* failure = nullptr) noexcept {
        return SavePrefab(env.allocator, *set, lock, *world, MakePrefabBodySaveInput(roots, guids),
                          FixedId(id), failure);
    }

    // id 패키지의 대표 PrefabAsset이다(열려 있지 않으면 연다).
    const PrefabAsset* Asset(uint64 id = PrefabId) noexcept {
        auto package = set->Open(FixedId(id));
        if (!package) {
            return nullptr;
        }

        auto representative =
            set->Registry().FindChild(set->Access(), package.Value(), StringView());
        return representative ? Pointer<PrefabAsset>(set->Registry(), representative.Value())
                              : nullptr;
    }

    // id 패키지의 대표 PrefabAsset이다(쓰기 — 시험이 저장된 값을 흉내 내 바꾼다).
    PrefabAsset* MutableAsset(uint64 id) noexcept {
        auto package = set->Open(FixedId(id));
        if (!package) {
            return nullptr;
        }

        auto representative =
            set->Registry().FindChild(set->Access(), package.Value(), StringView());
        return representative ? Pointer<PrefabAsset>(set->Registry(), representative.Value())
                              : nullptr;
    }

    // id 패키지 본문 byte다(패키지 저장소에서 읽는다).
    Result<Span<const uint8>> Body(uint64 id = PrefabId) noexcept {
        const PrefabAsset* asset = Asset(id);
        const EditorPackageInfo* info = set->Find(FixedId(id));
        if (asset == nullptr || info == nullptr || info->store == nullptr) {
            return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
        }

        return info->store->ReadBulk(asset->body);
    }

    // id 패키지의 해석된 원형을 cache로 얻는다(편집기 구성 — GetPrefabArchetype).
    Result<SharedPtr<const PrefabArchetype>>
    Archetype(PrefabArchetypeCache& cache, uint64 id = PrefabId,
              AssetDiagnostic* failure = nullptr) noexcept {
        using Out = SharedPtr<const PrefabArchetype>;
        auto package = set->Open(FixedId(id));
        if (!package) {
            return Result<Out>::Failure(package.Error());
        }

        const Package* owner = Pointer<Package>(set->Registry(), package.Value());
        const PrefabAsset* asset = Asset(id);
        if (owner == nullptr || asset == nullptr) {
            return Result<Out>::Failure(ErrorCode::NotFound);
        }

        return GetPrefabArchetype(cache, env.allocator, env.types,
                                  ClassDefaultsConfiguration::Editor, *owner, *asset, FixedId(id),
                                  failure);
    }

    // id 패키지의 지금 resolvedRevision이다(편집기 구성).
    ContentHash Key(uint64 id = PrefabId) noexcept {
        const PrefabAsset* asset = Asset(id);
        CHECK(asset != nullptr);
        if (asset == nullptr) {
            return ContentHash{};
        }

        auto key = ComputePrefabResolvedRevision(env.allocator, env.types,
                                                 ClassDefaultsConfiguration::Editor,
                                                 MakePrefabResolveKeyInput(*asset));
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    // SaveActor 하나(score)를 root로 id 프리팹을 저장한다.
    bool SaveScore(ObjectHandle actor, int32 score, uint64 id = PrefabId) noexcept {
        if (!world->With<SaveActor>(actor, [&](SaveActor& value) noexcept {
                value.score = score;
                return true;
            })) {
            return false;
        }

        const ObjectHandle roots[] = {actor};
        return Save(roots, {}, id).IsOk();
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
    bool ready = false;
};

// 본문을 정책 없는 registry에 다중 root로 해석한 결과다.
struct Committed {
    explicit Committed(Allocator& allocator, TypeRegistry& types) noexcept
        : registry(allocator, types, {ReaderContextKind, 1}), roots(allocator) {
    }

    ~Committed() {
        for (RootRef<Object>& held : roots) {
            held.Reset();
        }

        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    ObjectRegistry registry;
    Array<RootRef<Object>> roots;
};

// asset 본문을 out.registry에 해석해 Outer 없는 노드를 모두 root로 Commit한다.
bool CommitBody(Allocator& allocator, TypeRegistry& types, const PrefabAsset& asset,
                Span<const uint8> body, Committed& out) noexcept {
    Array<GraphNodeTableEntry> table(allocator);
    if (!ReadGraphNodeTable(allocator, body, MakePrefabGraphLimits(), table)) {
        return false;
    }

    Array<uint32> rootNodes(allocator);
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].outer == 0 && !rootNodes.TryPushBack(static_cast<uint32>(index))) {
            return false;
        }
    }

    if (!out.roots.TryResize(rootNodes.Size())) {
        return false;
    }

    const ObjectAccessContext access = out.registry.OwnerAccess();
    WorldBodyLoadOptions load;
    load.limits = MakePrefabGraphLimits();
    load.configuration = ClassDefaultsConfiguration::Editor;
    load.label = "Prefab body";
    auto stage =
        BeginWorldBody(allocator, out.registry, types, access, body,
                       WorldBodyTables{asset.bodyTypes.View(), asset.bodySubobjects.View()}, load);
    if (!stage || !ValidateWorldBody(*stage.Value())) {
        return false;
    }

    ConstructionContext transaction(out.registry, access);
    if (!CommitWorldBody(*stage.Value(), transaction, rootNodes.View(), out.roots.View(), {})) {
        transaction.Rollback();
        return false;
    }

    return true;
}

bool HasTag(const AssetIndexEntry& entry, StringView key, StringView value) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == key && tag.value.View() == value) {
            return true;
        }
    }

    return false;
}

// 묶음 원본 찾기다(세션과 같은 꼴 — 열린 패키지의 대표 객체).
Result<ObjectHandle> FindGroupBodySource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(세션과 같은 꼴 — 열린 패키지 저장소).
Result<Span<const uint8>> ReadGroupBodyBulk(void* user, AssetId original,
                                            const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// 묶음 원본 bulk 읽기 오류다(기록 hook이 그 오류를 그대로 준다).
Result<Span<const uint8>> ReadGroupBodyCorrupt(void*, AssetId, const BulkDataRef&) noexcept {
    return Result<Span<const uint8>>::Failure(ErrorCode::CorruptData);
}

PackageDependencyKind DependencyOf(const AssetIndexEntry& entry, uint64 id) noexcept {
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        if (dependency.asset == FixedId(id)) {
            return dependency.kind;
        }
    }

    return NoDependency;
}

ErrorCode ErrorOf(const Result<PrefabSaveResult>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

// 저장 → 패키지 다시 열기 → 본문을 새 registry에 다중 root로 Commit: root 둘(SubobjectActor·
// SaveActor), 값(score)·선언 subobject 셋·더한 Component의 부착(Outer = SaveActor)이 돌아온다.
// 노드 정보·objectCount·contentRevision이 본문과 맞는다.
TEST(PrefabAsset_RoundTripNodesAndBody) {
    PrefabScene scene("prefab-roundtrip");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle owner = scene.Spawn<SubobjectActor>();
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    auto part = scene.world->AddComponent<SaveComponent>(actor);
    REQUIRE(part);
    REQUIRE(scene.world->With<SaveActor>(
        actor, [&](SaveActor& value) noexcept { value.score = ChangedScore; }));
    OneGuid guids{part.Value(), PartNode};
    const ObjectHandle roots[] = {actor, owner};
    auto saved = scene.Save(roots, guids.Guids());
    REQUIRE(saved);
    CHECK(saved.Value().roots == 2 && saved.Value().objects == 2 + ActorSubobjects + 1);
    CHECK(!saved.Value().selfReference && saved.Value().missingReferences == 0);

    // 다른 집합으로 다시 연다(디스크의 패키지 — 메모리 객체가 아니다).
    EditorPackageSetConfig config = Config(scene.env, scene.project);
    config.hooks = &scene.hooks;
    config.registryContext = ContextId{0x4550534554ull, 2};
    EditorPackageSet reopened(scene.env.allocator, config);
    REQUIRE(reopened.Initialize());
    auto package = reopened.Open(FixedId(PrefabId));
    REQUIRE(package);
    auto representative =
        reopened.Registry().FindChild(reopened.Access(), package.Value(), StringView());
    REQUIRE(representative);
    const PrefabAsset* asset = Pointer<PrefabAsset>(reopened.Registry(), representative.Value());
    REQUIRE(asset != nullptr);
    const EditorPackageInfo* info = reopened.Find(FixedId(PrefabId));
    REQUIRE(info != nullptr && info->store != nullptr);
    auto body = info->store->ReadBulk(asset->body);
    REQUIRE(body);
    CHECK(asset->objectCount == asset->nodeInfo.Size());
    CHECK(asset->nodeInfo.Size() == 2 + ActorSubobjects + 1);
    CHECK(ValidatePrefabNodeInfo(scene.env.allocator, body.Value(), asset->nodeInfo.View()));
    CHECK(asset->contentRevision ==
          ComputePrefabContentRevision(body.Value(), asset->nodeInfo.View()));
    bool partNode = false;
    for (const PrefabNodeInfo& node : asset->nodeInfo) {
        partNode = partNode || node.node == PartNode;
    }

    CHECK(partNode);

    Committed committed(scene.env.allocator, scene.env.types);
    REQUIRE(CommitBody(scene.env.allocator, scene.env.types, *asset, body.Value(), committed));
    REQUIRE(committed.roots.Size() == 2);
    const ObjectAccessContext access = committed.registry.OwnerAccess();
    bool saveActor = false;
    bool subobjectActor = false;
    for (const RootRef<Object>& held : committed.roots) {
        auto type = committed.registry.AcquireType(access, held.Handle());
        REQUIRE(type);
        if (type.Value().Schema().id == GeneratedType<SaveActor>::Id()) {
            saveActor = true;
            auto value = committed.registry.Resolve<SaveActor>(access, held.Handle());
            REQUIRE(value);
            CHECK(value.Value().Get().Value()->score == ChangedScore);
            Array<ObjectHandle> inners(scene.env.allocator);
            REQUIRE(committed.registry.CollectInners(access, held.Handle(), InnerOrder::DepthFirst,
                                                     inners));
            CHECK(inners.Size() == 1);
        } else if (type.Value().Schema().id == GeneratedType<SubobjectActor>::Id()) {
            subobjectActor = true;
            auto value = committed.registry.Resolve<SubobjectActor>(access, held.Handle());
            REQUIRE(value);
            CHECK(!value.Value().Get().Value()->Part().IsNull());
        }
    }

    CHECK(saveActor && subobjectActor);
}

// 의존 분류(11.4절): plain Soft 값은 Hard(assetReferences), LazyLoad는 Soft(softReferences),
// EditorOnly는 EditorOnly(editorAssetReferences), 색인에 없는 대상은 경고(missingReferences)와
// Soft(softReferences — 색인이 참조를 잃지 않는다), 자기 자신은 import하지 않는다(어느 목록에도
// 없다 — selfReference). Required Soft 대상이 없으면 MissingDependency이고 패키지가 바뀌지 않는다.
TEST(PrefabAsset_SaveDependencies) {
    PrefabScene scene("prefab-dependencies");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle soft = scene.Spawn<PrefabSoftActor>();
    const ObjectHandle missing = scene.Spawn<SaveActor>();
    const ObjectHandle self = scene.Spawn<SaveActor>();
    const auto assignSoft = [&](PrefabSoftActor& value) noexcept {
        return value.plain.TryAssign(FixedId(BaseId), "").IsOk() &&
               value.lazy.TryAssign(FixedId(DerivedId), "").IsOk() &&
#if ROCKS_WITH_EDITOR_DATA
               value.editorOnly.TryAssign(FixedId(LeafId), "").IsOk() &&
#endif
               value.required.TryAssign(FixedId(BaseId), "").IsOk();
    };
    REQUIRE(scene.world->With<PrefabSoftActor>(soft, assignSoft));
    REQUIRE(scene.world->With<SaveActor>(missing, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(NowhereId), "").IsOk();
    }));
    REQUIRE(scene.world->With<SaveActor>(self, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(PrefabId), "").IsOk();
    }));
    const ObjectHandle roots[] = {soft, missing, self};
    auto saved = scene.Save(roots, {});
    REQUIRE(saved);
    CHECK(saved.Value().missingReferences == 1 && saved.Value().selfReference);

    const PrefabAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    auto base = scene.set->Open(FixedId(BaseId));
    REQUIRE(base);
    auto baseAsset = scene.set->Registry().FindChild(scene.set->Access(), base.Value(), "");
    REQUIRE(baseAsset);
    CHECK(asset->assetReferences.Size() == 1 && asset->assetReferences[0] == baseAsset.Value());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(asset->editorAssetReferences.Size() == 1);
#endif
    REQUIRE(asset->softReferences.Size() == 2);
    const auto hasSoft = [&](uint64 id) noexcept {
        return asset->softReferences[0].asset == FixedId(id) ||
               asset->softReferences[1].asset == FixedId(id);
    };
    CHECK(hasSoft(DerivedId) && hasSoft(NowhereId));
    auto entry = scene.project.index.FindById(FixedId(PrefabId));
    REQUIRE(entry);
    CHECK(DependencyOf(*entry.Value(), BaseId) == PackageDependencyKind::Hard);
    CHECK(DependencyOf(*entry.Value(), DerivedId) == PackageDependencyKind::Soft);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(DependencyOf(*entry.Value(), LeafId) == PackageDependencyKind::EditorOnly);
#endif
    CHECK(DependencyOf(*entry.Value(), PrefabId) == NoDependency);
    CHECK(DependencyOf(*entry.Value(), NowhereId) == PackageDependencyKind::Soft);

    // Required Soft 대상 없음: MissingDependency, 패키지 객체·파일 그대로.
    const ContentHash revision = asset->contentRevision;
    const Array<uint8> before =
        Copy(scene.env.allocator, scene.project.files.Bytes("Content/Prefabs/Crate.rasset"));
    REQUIRE(scene.world->With<PrefabSoftActor>(soft, [&](PrefabSoftActor& value) noexcept {
        return value.required.TryAssign(FixedId(NowhereId), "").IsOk();
    }));
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.Save(roots, {}, PrefabId, &failure)) == ErrorCode::NotFound);
    CHECK(failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(scene.Asset()->contentRevision == revision);
    CHECK(SameBytes(scene.project.files.Bytes("Content/Prefabs/Crate.rasset"), before.View()));
}

// 대상 에셋은 있는데 안쪽 객체가 없으면 없는 대상과 같다: 저장되고, 수를 세고, Soft 의존이 남는다
// (Docs/Design/AssetSystem 7.1절 33). Required 쓰임이면 거부한다.
TEST(PrefabAsset_SaveWithoutInnerObject) {
    PrefabScene scene("prefab-inner-object");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle plain = scene.Spawn<SaveActor>();
    REQUIRE(scene.world->With<SaveActor>(plain, [](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(BaseId), "Gone").IsOk();
    }));
    const ObjectHandle roots[] = {plain};
    auto saved = scene.Save(roots, {});
    REQUIRE(saved);
    CHECK(saved.Value().missingReferences == 1);
    const PrefabAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(asset->assetReferences.IsEmpty());
    REQUIRE(asset->softReferences.Size() == 1);
    CHECK(asset->softReferences[0].asset == FixedId(BaseId));
    auto entry = scene.project.index.FindById(FixedId(PrefabId));
    REQUIRE(entry);
    CHECK(DependencyOf(*entry.Value(), BaseId) == PackageDependencyKind::Soft);

    const ObjectHandle required = scene.Spawn<PrefabSoftActor>();
    REQUIRE(scene.world->With<PrefabSoftActor>(required, [](PrefabSoftActor& value) noexcept {
        return value.required.TryAssign(FixedId(BaseId), "Gone").IsOk();
    }));
    const ObjectHandle both[] = {plain, required};
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.Save(both, {}, PrefabId, &failure)) == ErrorCode::NotFound);
    CHECK(failure.code == AssetDiagnosticCode::MissingDependency &&
          failure.related == FixedId(BaseId));
}

// LazyLoad PropertyBag 필드의 SoftObject 멤버는 필드 플래그를 물려받아 Soft 의존이다(리플렉션
// B9n4a — 물려받지 않으면 Hard로 모인다).
TEST(PrefabAsset_LazyBagMembersAreSoft) {
    PrefabScene scene("prefab-lazy-bag");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle soft = scene.Spawn<PrefabSoftActor>();
    Allocator& allocator = scene.env.allocator;
    REQUIRE(scene.world->With<PrefabSoftActor>(soft, [&](PrefabSoftActor& value) noexcept {
        Array<PropertyBagPropertyDesc> descs(allocator);
        PropertyBagPropertyDesc desc(allocator);
        desc.id = Guid{LazyBagDescIdHigh, 1};
        desc.valueType = PropertyBagPropertyType::SoftObject;
        desc.valueTypeId = GeneratedType<Asset>::Id();
        if (!desc.name.TryAssign("Art") || !descs.TryPushBack(Move(desc))) {
            return false;
        }

        FieldValue art(allocator);
        art.kind = ValueKind::SoftObjectReference;
        art.guid = FixedId(DerivedId).value;
        return value.lazyBag.AddProperties(scene.env.types, allocator, descs.View()).IsOk() &&
               value.lazyBag.SetValue("Art", art).IsOk() &&
               value.required.TryAssign(FixedId(BaseId), "").IsOk();
    }));
    const ObjectHandle roots[] = {soft};
    REQUIRE(scene.Save(roots, {}));

    const PrefabAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    REQUIRE(asset->softReferences.Size() == 1);
    CHECK(asset->softReferences[0].asset == FixedId(DerivedId));
    CHECK(asset->assetReferences.Size() == 1);
    auto entry = scene.project.index.FindById(FixedId(PrefabId));
    REQUIRE(entry);
    CHECK(DependencyOf(*entry.Value(), DerivedId) == PackageDependencyKind::Soft);
    CHECK(DependencyOf(*entry.Value(), BaseId) == PackageDependencyKind::Hard);
}

// 거부(패키지 객체를 바꾸기 전): asset 0 InvalidArgument, 대표 타입이 PrefabAsset이 아님(Base)
// TypeMismatch, 파괴 대기가 있으면 Busy(Settle 뒤 저장), 읽기 전용 패키지 Unsupported·NewerVersion.
TEST(PrefabAsset_SaveRejectsReadOnlyBusyAndWrongType) {
    PrefabScene scene("prefab-reject");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    const ObjectHandle roots[] = {actor};
    AssetDiagnostic failure;
    CHECK(ErrorOf(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.world,
                             MakePrefabBodySaveInput(roots), AssetId{}, &failure)) ==
          ErrorCode::InvalidArgument);
    CHECK(failure.error == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(scene.Save(roots, {}, BaseId, &failure)) == ErrorCode::TypeMismatch);
    CHECK(failure.code == AssetDiagnosticCode::TypeMismatch && failure.asset == FixedId(BaseId));

    const ObjectHandle doomed = scene.Spawn<SaveActor>();
    REQUIRE(scene.world->DestroyActor(doomed));
    CHECK(ErrorOf(scene.Save(roots, {}, PrefabId, &failure)) == ErrorCode::Busy);
    CHECK(failure.error == ErrorCode::Busy && failure.code == AssetDiagnosticCode::None);
    REQUIRE(scene.world->Settle());
    REQUIRE(scene.Save(roots, {}));

    REQUIRE(scene.set->MarkReadOnly(FixedId(PrefabId)));
    CHECK(ErrorOf(scene.Save(roots, {}, PrefabId, &failure)) == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::NewerVersion);
}

// SavePrefab의 Level 소속 검사(RejectsBadRoots의 World 몫): 서로 다른 Level의 Actor는
// InvalidArgument·PrefabUnsaveableNode이고 패키지 객체가 바뀌지 않는다. Component root는 인코딩
// 입력 검사가 TypeMismatch로 거부한다.
TEST(PrefabAsset_SaveRejectsRootsInDifferentLevels) {
    PrefabScene scene("prefab-levels");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    auto second = scene.world->CreateLevel("Second");
    REQUIRE(second);
    const ObjectHandle first = scene.Spawn<SaveActor>();
    const ObjectHandle elsewhere = scene.Spawn<SaveActor>(second.Value());
    const ObjectHandle split[] = {first, elsewhere};
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.Save(split, {}, PrefabId, &failure)) == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);
    CHECK(scene.Asset()->nodeInfo.IsEmpty());

    auto part = scene.world->AddComponent<SaveComponent>(first);
    REQUIRE(part);
    const ObjectHandle component[] = {part.Value()};
    CHECK(ErrorOf(scene.Save(component, {}, PrefabId, &failure)) == ErrorCode::TypeMismatch);
    CHECK(failure.code == AssetDiagnosticCode::PrefabUnsaveableNode);
}

// 원형 밖 이벤트 바인딩 대상(살아 있는 다른 Actor의 Component)은 InvalidArgument·
// PrefabExternalReference이고 패키지 객체·파일이 바뀌지 않는다. 원형 안 대상의 바인딩은 저장된다.
TEST(PrefabAsset_SaveRejectsExternalEventBinding) {
    PrefabScene scene("prefab-event");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle inside = scene.Spawn<SaveActor>();
    auto publisher = scene.world->AddComponent<PrefabEventComponent>(inside);
    REQUIRE(publisher);
    const ObjectHandle outside = scene.Spawn<SaveActor>();
    auto listener = scene.world->AddComponent<PrefabEventComponent>(outside);
    REQUIRE(listener);
    auto add = scene.env.types.FindFunctionByName(GeneratedType<PrefabEventComponent>::Id(), "Add");
    REQUIRE(add);
    const Guid function = add.Value().Schema().id;
    OneGuid guids{publisher.Value(), ProbeNode};
    const ObjectHandle roots[] = {inside};
    // 원형 안 대상(자기 자신)에 묶은 바인딩은 저장된다.
    REQUIRE(scene.world->With<PrefabEventComponent>(
        publisher.Value(), [&](PrefabEventComponent& value) noexcept {
            return value.fired
                .TryBind(scene.world->Objects(), scene.world->Access(), publisher.Value(), function)
                .IsOk();
        }));
    REQUIRE(scene.Save(roots, guids.Guids()));
    const ContentHash revision = scene.Asset()->contentRevision;
    const Array<uint8> before =
        Copy(scene.env.allocator, scene.project.files.Bytes("Content/Prefabs/Crate.rasset"));

    REQUIRE(scene.world->With<PrefabEventComponent>(
        publisher.Value(), [&](PrefabEventComponent& value) noexcept {
            return value.fired
                .TryBind(scene.world->Objects(), scene.world->Access(), listener.Value(), function)
                .IsOk();
        }));
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.Save(roots, guids.Guids(), PrefabId, &failure)) ==
          ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabExternalReference);
    CHECK(scene.Asset()->contentRevision == revision);
    CHECK(SameBytes(scene.project.files.Bytes("Content/Prefabs/Crate.rasset"), before.View()));
}

// 값 graph 대표 표지(LP3a와 같다): 다른 에셋의 Soft 값이 프리팹 패키지 안 객체 경로를 가리키면
// 저장이 WorldObjectSoftReference(related = 프리팹)다. 경로 없는 값(프리팹 자체)은 저장된다.
TEST(PrefabAsset_RepresentativeRejectsSoftIntoPrefab) {
    PrefabScene scene("prefab-representative");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle roots[] = {scene.Spawn<SaveActor>()};
    REQUIRE(scene.Save(roots, {}));
    auto leaf = scene.set->Open(FixedId(LeafId));
    REQUIRE(leaf);
    auto representative = scene.set->Registry().FindChild(scene.set->Access(), leaf.Value(), "");
    REQUIRE(representative);
    TestAsset* value = Pointer<TestAsset>(scene.set->Registry(), representative.Value());
    REQUIRE(value != nullptr);
    REQUIRE(value->soft.TryAssign(FixedId(PrefabId), "Inside.Actor_3"));
    REQUIRE(scene.set->MarkDirty(FixedId(LeafId)));
    AssetDiagnostic failure;
    CHECK(!scene.set->Save(FixedId(LeafId), scene.lock, EditorSaveOptions{}, nullptr, &failure));
    CHECK(failure.code == AssetDiagnosticCode::WorldObjectSoftReference &&
          failure.related == FixedId(PrefabId));
    REQUIRE(value->soft.TryAssign(FixedId(PrefabId), ""));
    CHECK(scene.set->Save(FixedId(LeafId), scene.lock, EditorSaveOptions{}, nullptr, &failure));
}

// 본문 타입 태그: 저장한 프리팹의 색인 항목에 본문 노드 타입마다 Prefab.BodyType = 타입 Guid
// 표준 문자열 태그가 있다.
TEST(PrefabAsset_TagsListBodyTypes) {
    PrefabScene scene("prefab-tags");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle roots[] = {scene.Spawn<SubobjectActor>(), scene.Spawn<SaveActor>()};
    REQUIRE(scene.Save(roots, {}));
    const PrefabAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    auto entry = scene.project.index.FindById(FixedId(PrefabId));
    REQUIRE(entry);
    usize tagged = 0;
    for (const PackageTag& tag : entry.Value()->tags) {
        tagged += tag.key.View() == PrefabBodyTypeTagKey ? 1 : 0;
    }

    CHECK(tagged == asset->bodyTypes.Size());
    for (const WorldBodyType& row : asset->bodyTypes) {
        char storage[64];
        FixedStringBuilder text{Span<char>(storage)};
        REQUIRE(text.TryAppendFormat("{}", row.type));
        CHECK(HasTag(*entry.Value(), PrefabBodyTypeTagKey, text.View()));
    }
}

// 복제(11.4절·16.34절): 본문 Soft 값이 원본 자신을 가리키면 사본에서는 사본 id다(다른 값은
// 그대로). 원형에 선언 subobject(SubobjectActor)·더한 Component(콜백 NodeGuid)·원형 안 이벤트
// 바인딩이 있어도 사본 본문에 그대로 남는다. 사본 NodeGuid는 D1 파생 값이다: Object 노드는
// PrefabDuplicatedNodeGuid(사본 id, 옛 값)이고 kind가 같으며, 선언 subobject는 새 소유자에서
// 파생한다(ValidatePrefabNodeInfo). 사본 Actor entityGuid는 새 NodeGuid다. 사본 contentRevision은
// 사본 본문을 자기 참조 표지로 바꿔 다시 인코딩한 해시다(원본과 다르다). 원본 메모리 칸은 그대로다.
// 사본 색인 항목의 태그·의존 표는 원본과 같다.
TEST(PrefabAsset_DuplicateRewritesSelfReference) {
    PrefabScene scene("prefab-duplicate");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    REQUIRE(scene.NewPrefab(OtherPrefabId, "/Game/Prefabs/Other"));
    const ObjectHandle self = scene.Spawn<SaveActor>();
    const ObjectHandle other = scene.Spawn<SaveActor>();
    const ObjectHandle owner = scene.Spawn<SubobjectActor>();
    auto publisher = scene.world->AddComponent<PrefabEventComponent>(self);
    REQUIRE(publisher);
    auto add = scene.env.types.FindFunctionByName(GeneratedType<PrefabEventComponent>::Id(), "Add");
    REQUIRE(add);
    REQUIRE(scene.world->With<PrefabEventComponent>(
        publisher.Value(), [&](PrefabEventComponent& value) noexcept {
            return value.fired
                .TryBind(scene.world->Objects(), scene.world->Access(), publisher.Value(),
                         add.Value().Schema().id)
                .IsOk();
        }));
    REQUIRE(scene.world->With<SaveActor>(self, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(PrefabId), "").IsOk();
    }));
    REQUIRE(scene.world->With<SaveActor>(other, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(BaseId), "").IsOk();
    }));
    OneGuid guids{publisher.Value(), ProbeNode};
    const ObjectHandle roots[] = {self, other, owner};
    auto saved = scene.Save(roots, guids.Guids());
    REQUIRE(saved);
    REQUIRE(saved.Value().selfReference);
    const PrefabAsset* original = scene.Asset();
    REQUIRE(original != nullptr);
    const ContentHash revision = original->contentRevision;
    Array<PrefabNodeInfo> nodes(scene.env.allocator);
    REQUIRE(nodes.TryAppend(original->nodeInfo.View()));
    CHECK(nodes.Size() == 3 + ActorSubobjects + 1);

    auto copyPath = ParseLogicalPath(scene.env.allocator, "/Game/Prefabs/CrateCopy");
    REQUIRE(copyPath);
    REQUIRE(scene.set->Duplicate(FixedId(PrefabId), copyPath.Value(), FixedId(CopyId), scene.lock));
    original = scene.Asset();
    REQUIRE(original != nullptr);
    CHECK(original->contentRevision == revision);
    REQUIRE(original->nodeInfo.Size() == nodes.Size());
    for (usize index = 0; index < nodes.Size(); ++index) {
        CHECK(original->nodeInfo[index].node == nodes[index].node);
    }

    const PrefabAsset* copy = scene.Asset(CopyId);
    REQUIRE(copy != nullptr);
    CHECK(!(copy->contentRevision == revision));
    REQUIRE(copy->nodeInfo.Size() == nodes.Size());
    // Object 노드는 D1 값으로 하나씩 있고, 선언 subobject 수는 같다.
    usize copySubobjects = 0;
    usize originalSubobjects = 0;
    for (const PrefabNodeInfo& row : copy->nodeInfo) {
        copySubobjects += row.kind == PrefabNodeKind::ClassSubobject ? 1 : 0;
    }

    for (const PrefabNodeInfo& row : nodes) {
        if (row.kind == PrefabNodeKind::ClassSubobject) {
            ++originalSubobjects;
            continue;
        }

        const Guid expected = PrefabDuplicatedNodeGuid(FixedId(CopyId), row.node);
        usize found = 0;
        for (const PrefabNodeInfo& made : copy->nodeInfo) {
            found += made.node == expected && made.kind == row.kind ? 1 : 0;
        }

        CHECK(found == 1);
    }

    CHECK(copySubobjects == originalSubobjects);

    // 사본 색인 항목의 태그·의존 표는 원본과 같다.
    auto originalEntry = scene.project.index.FindById(FixedId(PrefabId));
    auto copyEntry = scene.project.index.FindById(FixedId(CopyId));
    REQUIRE(originalEntry && copyEntry);
    CHECK(copyEntry.Value()->tags.Size() == originalEntry.Value()->tags.Size());
    for (const PackageTag& tag : originalEntry.Value()->tags) {
        CHECK(HasTag(*copyEntry.Value(), tag.key.View(), tag.value.View()));
    }

    CHECK(copyEntry.Value()->dependencies.Size() == originalEntry.Value()->dependencies.Size());
    for (const PackageDependencyEntry& dependency : originalEntry.Value()->dependencies) {
        bool same = false;
        for (const PackageDependencyEntry& copied : copyEntry.Value()->dependencies) {
            same = same || (copied.asset == dependency.asset && copied.kind == dependency.kind);
        }

        CHECK(same);
    }

    auto body = scene.Body(CopyId);
    REQUIRE(body);
    CHECK(ValidatePrefabNodeInfo(scene.env.allocator, body.Value(), copy->nodeInfo.View()));
    Committed committed(scene.env.allocator, scene.env.types);
    REQUIRE(CommitBody(scene.env.allocator, scene.env.types, *copy, body.Value(), committed));
    const ObjectAccessContext access = committed.registry.OwnerAccess();
    bool rewritten = false;
    bool kept = false;
    bool bound = false;
    bool subobjects = false;
    OneGuid probe{{}, PrefabDuplicatedNodeGuid(FixedId(CopyId), ProbeNode)};
    Array<ObjectHandle> handles(scene.env.allocator);
    for (const RootRef<Object>& held : committed.roots) {
        REQUIRE(handles.TryPushBack(held.Handle()));
        // 사본 Actor entityGuid는 사본 nodeInfo의 Object NodeGuid다.
        auto actor = committed.registry.Resolve<Actor>(access, held.Handle());
        REQUIRE(actor);
        const Guid entity = actor.Value().Get().Value()->GetEntityGuid();
        bool listed = false;
        for (const PrefabNodeInfo& row : copy->nodeInfo) {
            listed = listed || (row.node == entity && row.kind == PrefabNodeKind::Object);
        }

        CHECK(listed);
        auto type = committed.registry.AcquireType(access, held.Handle());
        REQUIRE(type);
        if (type.Value().Schema().id == GeneratedType<SubobjectActor>::Id()) {
            auto value = committed.registry.Resolve<SubobjectActor>(access, held.Handle());
            REQUIRE(value);
            subobjects = !value.Value().Get().Value()->Part().IsNull();
            continue;
        }

        auto value = committed.registry.Resolve<SaveActor>(access, held.Handle());
        REQUIRE(value);
        const AssetId target = value.Value().Get().Value()->asset.asset;
        rewritten = rewritten || target == FixedId(CopyId);
        kept = kept || target == FixedId(BaseId);
        CHECK(!(target == FixedId(PrefabId)));
        Array<ObjectHandle> inners(scene.env.allocator);
        REQUIRE(committed.registry.CollectInners(access, held.Handle(), InnerOrder::DepthFirst,
                                                 inners));
        for (const ObjectHandle inner : inners) {
            auto component = committed.registry.Resolve<PrefabEventComponent>(access, inner);
            if (component) {
                probe.node = inner;
                bound = bound || component.Value().Get().Value()->fired.BindingCount() == 1;
            }
        }
    }

    CHECK(rewritten && kept && bound && subobjects);
    PrefabBodyEncodeResult normalized(scene.env.allocator);
    const PackageAssetRemap selfRewrite[] = {{FixedId(CopyId), PrefabSelfReference}};
    REQUIRE(EncodePrefabBody(scene.env.allocator, committed.registry, scene.env.types, access,
                             handles.View(), probe.Guids(), normalized, nullptr,
                             WorldBodyRewrite{selfRewrite}));
    CHECK(ComputePrefabContentRevision(normalized.bytes.View(), copy->nodeInfo.View()) ==
          copy->contentRevision);
}

// 묶음 복제 기록(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G6 — PA1f3b1): 본문 Actor
// 둘(SaveActor에 더한 Component 하나, 선언 subobject가 있는 SubobjectActor)인 prefab의 기록은
// 사본을 쓰기 전에 센다. nodes는 원본 노드마다 하나이고 사본 nodeInfo의 같은 kind 행을
// 가리킨다(선언 subobject 포함). entities는 본문 Actor 둘이다(Actor Entity는 NodeGuid라 nodes
// 대응과 같다). 같은 묶음에서 두 번 물으면 같은 기록이다. 모르는 kind는 NotFound, 원본 bulk 읽기
// 길이 없으면 NotFound, 읽기 오류는 그대로(CorruptData)다. entities의 to는 실제 사본 본문 Actor
// entityGuid와 하나씩 맞고, nodes 행은 선언 subobject Guid까지 맞는다.
TEST(PrefabDuplicateRecord_BodyNodesAndEntities) {
    PrefabScene scene("prefab-duplicate-record");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle self = scene.Spawn<SaveActor>();
    const ObjectHandle owner = scene.Spawn<SubobjectActor>();
    auto publisher = scene.world->AddComponent<PrefabEventComponent>(self);
    REQUIRE(publisher);
    OneGuid guids{publisher.Value(), ProbeNode};
    const ObjectHandle roots[] = {self, owner};
    REQUIRE(scene.Save(roots, guids.Guids()));
    Allocator& allocator = scene.env.allocator;
    Array<PrefabNodeInfo> before(allocator);
    REQUIRE(before.TryAppend(scene.Asset()->nodeInfo.View()));
    REQUIRE(before.Size() == 2 + ActorSubobjects + 1);

    EditorPackageSet& set = *scene.set;
    const PackageAssetRemap table[] = {{FixedId(PrefabId), FixedId(CopyId)}};
    REQUIRE(set.Open(FixedId(PrefabId)));
    const ObjectAccessContext setAccess = set.Access();
    {
        AssetDuplicateGroup blind(allocator, set.Registry(), setAccess, scene.hooks, table,
                                  &FindGroupBodySource, &set, nullptr);
        auto unread = blind.Record(FixedId(PrefabId), PrefabDuplicateRecordKind);
        REQUIRE(!unread);
        CHECK(unread.Error() == ErrorCode::NotFound);
    }

    {
        AssetDuplicateGroup corrupt(allocator, set.Registry(), setAccess, scene.hooks, table,
                                    &FindGroupBodySource, &set, &ReadGroupBodyCorrupt);
        auto broken = corrupt.Record(FixedId(PrefabId), PrefabDuplicateRecordKind);
        REQUIRE(!broken);
        CHECK(broken.Error() == ErrorCode::CorruptData);
    }

    AssetDuplicateGroup group(allocator, set.Registry(), setAccess, scene.hooks, table,
                              &FindGroupBodySource, &set, &ReadGroupBodyBulk);
    constexpr Guid UnknownRecordKind{0x554e4b4e4f574e00ull, 1};
    auto unknown = group.Record(FixedId(PrefabId), UnknownRecordKind);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    auto found = group.Record(FixedId(PrefabId), PrefabDuplicateRecordKind);
    REQUIRE(found);
    auto again = group.Record(FixedId(PrefabId), PrefabDuplicateRecordKind);
    REQUIRE(again);
    CHECK(again.Value() == found.Value());
    const auto& record = static_cast<const PrefabDuplicateRecord&>(*found.Value());

    auto copyPath = ParseLogicalPath(allocator, "/Game/Prefabs/CrateCopy");
    REQUIRE(copyPath);
    REQUIRE(set.Duplicate(FixedId(PrefabId), copyPath.Value(), FixedId(CopyId), table, scene.lock,
                          nullptr, nullptr, &group));
    const PrefabAsset* copy = scene.Asset(CopyId);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->nodeInfo.Size() == before.Size());
    REQUIRE(record.nodes.Size() == before.Size());
    for (usize index = 1; index < record.nodes.Size(); ++index) {
        CHECK(GuidLess(record.nodes[index - 1].from, record.nodes[index].from));
    }

    for (const PrefabNodeInfo& row : before) {
        usize mapped = 0;
        for (const EntityRemap& node : record.nodes) {
            if (!(node.from == row.node)) {
                continue;
            }

            ++mapped;
            usize rows = 0;
            for (const PrefabNodeInfo& made : copy->nodeInfo) {
                rows +=
                    made.node == node.to && made.kind == row.kind && made.subobject == row.subobject
                        ? 1
                        : 0;
            }

            CHECK(rows == 1);
        }

        CHECK(mapped == 1);
    }

    REQUIRE(record.entities.Size() == 2);
    for (const EntityRemap& entity : record.entities) {
        bool same = false;
        for (const EntityRemap& node : record.nodes) {
            same = same || (node.from == entity.from && node.to == entity.to);
        }

        CHECK(same);
    }

    // 실제 사본 본문 Actor의 entityGuid가 기록 entities의 to와 하나씩 맞는다.
    auto body = scene.Body(CopyId);
    REQUIRE(body);
    Committed committed(allocator, scene.env.types);
    REQUIRE(CommitBody(allocator, scene.env.types, *copy, body.Value(), committed));
    const ObjectAccessContext access = committed.registry.OwnerAccess();
    REQUIRE(committed.roots.Size() == record.entities.Size());
    for (const RootRef<Object>& held : committed.roots) {
        auto actor = committed.registry.Resolve<Actor>(access, held.Handle());
        REQUIRE(actor);
        const Guid entity = actor.Value().Get().Value()->GetEntityGuid();
        usize matched = 0;
        for (const EntityRemap& pair : record.entities) {
            matched += pair.to == entity ? 1 : 0;
        }

        CHECK(matched == 1);
    }
}

// 묶음 복제의 본문 Soft 값(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G3·G8): 본문 Actor
// 둘이 자기 자신과 Base를 Soft로 가리키는 프리팹과 Base를 한 묶음으로 복제한다. 사본 본문은 사본
// 자신과 Base 사본을 가리키고 의존 표도 Base 사본이다. 사본 contentRevision은 사본 본문을 사본 id로
// 다시 정규화한 값과 같다(정규화가 묶음 표를 받는다 — 본문 인코딩과 같은 표). 그래서 사본을
// 평범하게 다시 복제할 수 있다(낡은 revision Unsupported가 아니다).
TEST(PrefabAsset_GroupDuplicateBodySoft) {
    constexpr uint64 BaseCopyId = 5604;
    constexpr uint64 AgainId = 5605;
    PrefabScene scene("prefab-group-body-soft");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle self = scene.Spawn<SaveActor>();
    const ObjectHandle other = scene.Spawn<SaveActor>();
    REQUIRE(scene.world->With<SaveActor>(self, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(PrefabId), "").IsOk();
    }));
    REQUIRE(scene.world->With<SaveActor>(other, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(BaseId), "").IsOk();
    }));
    const ObjectHandle roots[] = {self, other};
    REQUIRE(scene.Save(roots, {}));
    const ContentHash revision = scene.Asset()->contentRevision;

    Allocator& allocator = scene.env.allocator;
    EditorPackageSet& set = *scene.set;
    PackageAssetRemap table[] = {{FixedId(BaseId), FixedId(BaseCopyId)},
                                 {FixedId(PrefabId), FixedId(CopyId)}};
    if (GuidLess(table[1].from.value, table[0].from.value)) {
        const PackageAssetRemap first = table[0];
        table[0] = table[1];
        table[1] = first;
    }

    REQUIRE(set.Open(FixedId(BaseId)));
    REQUIRE(set.Open(FixedId(PrefabId)));
    const ObjectAccessContext setAccess = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), setAccess, scene.hooks, table,
                              &FindGroupBodySource, &set, nullptr);
    auto basePath = ParseLogicalPath(allocator, "/Game/BaseCopy");
    auto copyPath = ParseLogicalPath(allocator, "/Game/Prefabs/CrateCopy");
    auto againPath = ParseLogicalPath(allocator, "/Game/Prefabs/CrateAgain");
    REQUIRE(basePath && copyPath && againPath);
    REQUIRE(set.Duplicate(FixedId(BaseId), basePath.Value(), FixedId(BaseCopyId), table, scene.lock,
                          nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(PrefabId), copyPath.Value(), FixedId(CopyId), table, scene.lock,
                          nullptr, nullptr, &group));
    CHECK(scene.Asset()->contentRevision == revision);

    const PrefabAsset* copy = scene.Asset(CopyId);
    REQUIRE(copy != nullptr);
    auto copyEntry = scene.project.index.FindById(FixedId(CopyId));
    REQUIRE(copyEntry);
    CHECK(DependencyOf(*copyEntry.Value(), BaseCopyId) == PackageDependencyKind::Hard);
    CHECK(DependencyOf(*copyEntry.Value(), BaseId) == NoDependency);
    auto body = scene.Body(CopyId);
    REQUIRE(body);
    Committed committed(allocator, scene.env.types);
    REQUIRE(CommitBody(allocator, scene.env.types, *copy, body.Value(), committed));
    const ObjectAccessContext access = committed.registry.OwnerAccess();
    usize toSelf = 0;
    usize toBaseCopy = 0;
    Array<ObjectHandle> handles(allocator);
    for (const RootRef<Object>& held : committed.roots) {
        REQUIRE(handles.TryPushBack(held.Handle()));
        auto value = committed.registry.Resolve<SaveActor>(access, held.Handle());
        REQUIRE(value);
        const AssetId target = value.Value().Get().Value()->asset.asset;
        toSelf += target == FixedId(CopyId) ? 1 : 0;
        toBaseCopy += target == FixedId(BaseCopyId) ? 1 : 0;
    }

    CHECK(toSelf == 1);
    CHECK(toBaseCopy == 1);
    auto counted = ComputePrefabNormalizedRevision(
        allocator, committed.registry, scene.env.types, access, handles.View(), {}, FixedId(CopyId),
        copy->nodeInfo.View(), MakePrefabCompositionView(*copy));
    REQUIRE(counted);
    CHECK(counted.Value().selfReference);
    CHECK(counted.Value().contentRevision == copy->contentRevision);

    REQUIRE(set.Duplicate(FixedId(CopyId), againPath.Value(), FixedId(AgainId), scene.lock));
    const PrefabAsset* again = scene.Asset(AgainId);
    REQUIRE(again != nullptr);
    auto againEntry = scene.project.index.FindById(FixedId(AgainId));
    REQUIRE(againEntry);
    CHECK(DependencyOf(*againEntry.Value(), BaseCopyId) == PackageDependencyKind::Hard);
}

// 복제는 contentRevision 불변식을 확인한다(11.4절·16.34.2절 D6): 원형의 본문이 저장된
// contentRevision으로 다시 인코딩되지 않으면(저장 뒤 클래스 배치·기본값·본문 형식이 바뀐 경우 —
// 여기서는 메모리의 contentRevision을 바꿔 흉내 낸다) Unsupported이고 사본이 생기지 않는다. 복제는
// 늘 본문을 다시 인코딩하므로 자기 참조가 없어도 같다.
TEST(PrefabAsset_DuplicateChecksSavedRevision) {
    PrefabScene scene("prefab-duplicate-stale");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    REQUIRE(scene.NewPrefab(OtherPrefabId, "/Game/Prefabs/Other"));
    const ObjectHandle self = scene.Spawn<SaveActor>();
    REQUIRE(scene.world->With<SaveActor>(self, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(PrefabId), "").IsOk();
    }));
    const ObjectHandle selfRoots[] = {self};
    REQUIRE(scene.Save(selfRoots, {}));
    const ObjectHandle plain = scene.Spawn<SaveActor>();
    const ObjectHandle plainRoots[] = {plain};
    REQUIRE(scene.Save(plainRoots, {}, OtherPrefabId));

    PrefabAsset* stale = scene.MutableAsset(PrefabId);
    REQUIRE(stale != nullptr);
    stale->contentRevision.bytes[0] ^= 1;
    auto copyPath = ParseLogicalPath(scene.env.allocator, "/Game/Prefabs/CrateCopy");
    REQUIRE(copyPath);
    auto refused =
        scene.set->Duplicate(FixedId(PrefabId), copyPath.Value(), FixedId(CopyId), scene.lock);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    CHECK(scene.set->Find(FixedId(CopyId)) == nullptr);
    CHECK(!scene.project.index.FindById(FixedId(CopyId)));

    PrefabAsset* plainStale = scene.MutableAsset(OtherPrefabId);
    REQUIRE(plainStale != nullptr);
    plainStale->contentRevision.bytes[0] ^= 1;
    auto plainRefused =
        scene.set->Duplicate(FixedId(OtherPrefabId), copyPath.Value(), FixedId(CopyId), scene.lock);
    REQUIRE(!plainRefused);
    CHECK(plainRefused.Error() == ErrorCode::Unsupported);
    CHECK(scene.set->Find(FixedId(CopyId)) == nullptr);
    CHECK(!scene.project.index.FindById(FixedId(CopyId)));

    // 저장한 값으로 돌리면 복제된다.
    plainStale->contentRevision.bytes[0] ^= 1;
    REQUIRE(scene.set->Duplicate(FixedId(OtherPrefabId), copyPath.Value(), FixedId(CopyId),
                                 scene.lock));
    CHECK(scene.Asset(CopyId) != nullptr);
}

// 쿠킹 처리기 등록(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C4): PrefabAsset 타입에 등록되고
// (표 조회가 이 처리기), 두 번 등록은 AlreadyExists다. 문맥 칸(Registry·색인·hook 표·의존 열기·
// bulk 원본)이 없으면 Cook은 InvalidArgument와 진단(error InvalidArgument·asset = 대상)이다.
TEST(PrefabCook_RegistersAndRejectsMissingContext) {
    PrefabScene scene("prefab-cook");
    REQUIRE(scene.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    PrefabCookProcessor processor(scene.env.allocator);
    CHECK(RegisterPrefabCookProcessor(nullptr, table).Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterPrefabCookProcessor(&processor, table));
    CHECK(RegisterPrefabCookProcessor(&processor, table).Error() == ErrorCode::AlreadyExists);
    auto found = table.Find(GeneratedType<PrefabAsset>::Id());
    REQUIRE(found);
    CHECK(found.Value() == &processor);
    CHECK(processor.Identity().processor == PrefabCookProcessorId.processor);
    // prefab은 언어별 에셋 판을 가질 수 없다(Docs/Design/Localization 6.5절 LZ5d2c).
    CHECK(!processor.AcceptsLocalizedVariants());

    AssetIndexEntry entry(scene.env.allocator);
    entry.id = FixedId(PrefabId);
    AssetDiagnostic failure;
    failure.code = AssetDiagnosticCode::PrefabNodeLimit;
    CookContext context;
    context.allocator = &scene.env.allocator;
    context.entry = &entry;
    context.failure = &failure;
    auto cooked = processor.Cook(context);
    CHECK(!cooked && cooked.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.error == ErrorCode::InvalidArgument && failure.asset == FixedId(PrefabId) &&
          failure.code == AssetDiagnosticCode::None);
}

// 캐시는 AssetId마다 항목 하나다(11.5절): 저장으로 키가 바뀐 뒤 조회하면 옛 항목을
// 바꾼다(편집기에서 저장마다 옛 revision이 쌓이지 않는다). 다른 AssetId는 따로 둔다. 캐시 밖에서 쥔
// 옛 원형은 그대로 쓴다. Forget은 그 AssetId 항목만 버린다.
TEST(PrefabArchetypeCache_KeepsOneRevisionPerAsset) {
    PrefabScene scene("prefab-archetype-revisions");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    REQUIRE(scene.NewPrefab(OtherPrefabId, "/Game/Prefabs/Other"));
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    const ObjectHandle other = scene.Spawn<SaveActor>();
    REQUIRE(scene.SaveScore(actor, 1));
    REQUIRE(scene.SaveScore(other, 2, OtherPrefabId));

    PrefabArchetypeCache cache(scene.env.allocator);
    const ContentHash firstKey = scene.Key();
    auto first = scene.Archetype(cache);
    REQUIRE(first);
    CHECK(first.Value()->ResolvedRevision() == firstKey);
    CHECK(cache.Size() == 1);
    CHECK(cache.Find(FixedId(PrefabId), firstKey).Get() == first.Value().Get());
    auto kept = scene.Archetype(cache, OtherPrefabId);
    REQUIRE(kept);
    CHECK(cache.Size() == 2);

    REQUIRE(scene.SaveScore(actor, ChangedScore));
    const ContentHash secondKey = scene.Key();
    CHECK(!(secondKey == firstKey));
    auto second = scene.Archetype(cache);
    REQUIRE(second);
    CHECK(second.Value().Get() != first.Value().Get());
    CHECK(second.Value()->ResolvedRevision() == secondKey);
    CHECK(cache.Size() == 2);
    CHECK(cache.Find(FixedId(PrefabId), firstKey).Get() == nullptr);
    CHECK(cache.Find(FixedId(PrefabId), secondKey).Get() == second.Value().Get());
    CHECK(first.Value()->ResolvedRevision() == firstKey);
    CHECK(!first.Value()->Graphs().IsEmpty());

    cache.Forget(FixedId(PrefabId));
    CHECK(cache.Size() == 1);
    CHECK(cache.Find(FixedId(PrefabId), secondKey).Get() == nullptr);
    CHECK(cache.Find(FixedId(OtherPrefabId), scene.Key(OtherPrefabId)).Get() == kept.Value().Get());
}

// 실패 기억(11.5절 — 3.11절): 키를 구한 뒤의 해석 실패(여기서는 저장 표의 스키마가 지금보다 높음 —
// Unsupported·NewerVersion)는 (AssetId, resolvedRevision)으로 기억해 다음 조회가 해석 없이 그
// 실패를 돌려준다. 기억한 진단 코드는 첫 호출이 진단을 넘겼는지와 무관하다(첫 호출은 null). 저장
// 표는 키에 들어가므로 표를 되돌리면 다른 키라 다시 해석해 성공하고 실패 항목을 바꾼다. 키 전
// 실패(미등록 타입 NotFound)는 기억하지 않는다. 할당 실패는 기억하지 않고, 빈 오류와 null 원형은
// InvalidArgument다. Clear는 모든 항목을 버린다.
TEST(PrefabArchetypeCache_RemembersOnlyKeyedFailures) {
    PrefabScene scene("prefab-archetype-failures");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    REQUIRE(scene.NewPrefab(OtherPrefabId, "/Game/Prefabs/Other"));
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    const ObjectHandle other = scene.Spawn<SaveActor>();
    REQUIRE(scene.SaveScore(actor, 1));
    REQUIRE(scene.SaveScore(other, 2, OtherPrefabId));
    const ContentHash key = scene.Key();
    PrefabAsset* asset = scene.MutableAsset(PrefabId);
    REQUIRE(asset != nullptr && !asset->bodyTypes.IsEmpty());

    PrefabArchetypeCache cache(scene.env.allocator);
    ++asset->bodyTypes[0].schemaVersion;
    const ContentHash newer = scene.Key();
    CHECK(!(newer == key));
    auto refused = scene.Archetype(cache);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    CHECK(cache.Size() == 1);
    CHECK(cache.Find(FixedId(PrefabId), newer).Get() == nullptr);
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    CHECK(cache.FindFailure(FixedId(PrefabId), newer, &code) == ErrorCode::Unsupported);
    CHECK(code == AssetDiagnosticCode::NewerVersion);

    AssetDiagnostic failure;
    auto remembered = scene.Archetype(cache, PrefabId, &failure);
    REQUIRE(!remembered);
    CHECK(remembered.Error() == ErrorCode::Unsupported);
    CHECK(failure.error == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::NewerVersion);
    CHECK(failure.asset == FixedId(PrefabId));

    --asset->bodyTypes[0].schemaVersion;
    CHECK(scene.Key() == key);
    auto resolved = scene.Archetype(cache);
    REQUIRE(resolved);
    CHECK(cache.Size() == 1);
    CHECK(cache.FindFailure(FixedId(PrefabId), newer) == ErrorCode::None);

    // 키 전 실패는 기억하지 않는다.
    cache.Forget(FixedId(PrefabId));
    const Guid type = asset->bodyTypes[asset->bodyTypes.Size() - 1].type;
    asset->bodyTypes[asset->bodyTypes.Size() - 1].type = UnknownType;
    failure = AssetDiagnostic{};
    auto unknown = scene.Archetype(cache, PrefabId, &failure);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    CHECK(failure.error == ErrorCode::NotFound && failure.asset == FixedId(PrefabId));
    CHECK(cache.Size() == 0);
    asset->bodyTypes[asset->bodyTypes.Size() - 1].type = type;

    CHECK(cache.RememberFailure(FixedId(PrefabId), key, ErrorCode::OutOfMemory,
                                AssetDiagnosticCode::None));
    CHECK(cache.Size() == 0);
    CHECK(cache.RememberFailure(FixedId(PrefabId), key, ErrorCode::None, AssetDiagnosticCode::None)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(cache.Insert(SharedPtr<const PrefabArchetype>()).Error() == ErrorCode::InvalidArgument);
    CHECK(cache.Size() == 0);

    REQUIRE(scene.Archetype(cache));
    REQUIRE(scene.Archetype(cache, OtherPrefabId));
    CHECK(cache.Size() == 2);
    cache.Clear();
    CHECK(cache.Size() == 0);
}

// 적중하면 본문을 복사하지 않는다(11.5절 — 키는 본문 byte 없이 구한다): 본문 bulk 참조를 지운
// 뒤에도 같은 원형이 돌아온다. Forget 뒤에는 입력 복사가 본문을 읽다 실패하고(InvalidArgument — 빈
// ref) 그 실패는 기억하지 않는다. 참조를 되돌리면 다시 해석한다(새 원형, 같은 키).
TEST(PrefabArchetypeCache_HitDoesNotCopyBody) {
    PrefabScene scene("prefab-archetype-hit");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    REQUIRE(scene.SaveScore(actor, 1));
    PrefabAsset* asset = scene.MutableAsset(PrefabId);
    REQUIRE(asset != nullptr);

    PrefabArchetypeCache cache(scene.env.allocator);
    auto first = scene.Archetype(cache);
    REQUIRE(first);
    const BulkDataRef body = asset->body;
    asset->body = BulkDataRef{};
    auto hit = scene.Archetype(cache);
    REQUIRE(hit);
    CHECK(hit.Value().Get() == first.Value().Get());

    cache.Forget(FixedId(PrefabId));
    AssetDiagnostic failure;
    auto copied = scene.Archetype(cache, PrefabId, &failure);
    REQUIRE(!copied);
    CHECK(copied.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.asset == FixedId(PrefabId));
    CHECK(cache.Size() == 0);

    asset->body = body;
    auto again = scene.Archetype(cache);
    REQUIRE(again);
    CHECK(again.Value().Get() != first.Value().Get());
    CHECK(again.Value()->ResolvedRevision() == first.Value()->ResolvedRevision());
}

// 편집기 형태(11.5절 — AssetManager·Discard 관찰자 없음): 원형은 에셋 lease를 쥐지 않으므로 쥔 채로
// 패키지를 닫을 수 있고 원형 본문은 그대로다. 캐시는 닫힘을 모르므로 항목이 남고 Forget으로
// 정리한다. 다시 열면 같은 키로 새로 해석한다.
TEST(PrefabArchetypeCache_EditorFormWithoutObserver) {
    PrefabScene scene("prefab-archetype-editor");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle actor = scene.Spawn<SaveActor>();
    REQUIRE(scene.SaveScore(actor, ChangedScore));
    auto stored = scene.Body();
    REQUIRE(stored);
    const Array<uint8> body = Copy(scene.env.allocator, stored.Value());

    PrefabArchetypeCache cache(scene.env.allocator);
    auto held = scene.Archetype(cache);
    REQUIRE(held);
    REQUIRE(scene.set->Close(FixedId(PrefabId)));
    CHECK(scene.set->Find(FixedId(PrefabId)) == nullptr);
    CHECK(SameBytes(held.Value()->Graphs()[0].body.View(), body.View()));
    CHECK(cache.Size() == 1);
    cache.Forget(FixedId(PrefabId));
    CHECK(cache.Size() == 0);
    CHECK(SameBytes(held.Value()->Graphs()[0].body.View(), body.View()));

    auto reopened = scene.Archetype(cache);
    REQUIRE(reopened);
    CHECK(reopened.Value().Get() != held.Value().Get());
    CHECK(reopened.Value()->ResolvedRevision() == held.Value()->ResolvedRevision());
}

namespace {

constexpr uint64 EditWorldContextKind = 0x50455357ull;
// 열기 시험이 원형에 넣는 복제 제외·유지 값이다(생성자 값과 다르다).
constexpr int32 CachedValue = 5;
constexpr int32 KeptValue = 6;

// 프리팹을 여는 편집 World와 그 편집기 형태 PrefabWorld다(scene World와 따로 — 원본 Actor와 같은
// entityGuid가 겹치지 않게).
struct EditWorld {
    EditWorld(
        PrefabScene& scene, PrefabArchetypeCache& cache, uint64 context,
        WorldKind kind = WorldKind::Editor,
        ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor) noexcept
        : allocator(scene.env.allocator) {
        WorldDesc desc;
        desc.name = "PrefabEditOpen";
        desc.kind = kind;
        desc.context = {EditWorldContextKind, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, scene.env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        world = Move(made.Value());
        auto created = world->CreateLevel("PrefabOpen");
        if (!created) {
            return;
        }

        level = created.Value();
        PrefabWorldDesc prefabDesc;
        prefabDesc.world = world.Get();
        prefabDesc.cache = &cache;
        prefabDesc.configuration = configuration;
        auto bound = PrefabWorld::Create(allocator, prefabDesc);
        if (bound) {
            prefabs = Move(bound.Value());
        }
    }

    ~EditWorld() {
        prefabs.Reset();
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    bool Ready() const noexcept {
        return world.Get() != nullptr && prefabs.Get() != nullptr && !level.IsNull();
    }

    // actor의 Component handle이다(Actor 목록 순서).
    Array<ObjectHandle> Components(ObjectHandle actor) noexcept {
        Array<ObjectHandle> out(allocator);
        (void)world->With<Actor>(
            actor, [&](Actor& value) noexcept { return out.TryAppend(value.Components()); });
        return out;
    }

    Allocator& allocator;
    UniquePtr<World> world;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle level{};
};

bool HasNode(const PrefabAsset& asset, const Guid& node) noexcept {
    for (const PrefabNodeInfo& info : asset.nodeInfo) {
        if (info.node == node) {
            return true;
        }
    }

    return false;
}

// 깨우기 hook 호출 수다.
void CountAwake(PrefabHookActor&, void* user) noexcept {
    ++*static_cast<usize*>(user);
}

} // namespace

// 열고 저장하기 왕복(12.7절): 연 Actor는 Level의 영속 actors이고 Entity ID는 저장 값 entityGuid다.
// 대응표는 Actor가 더한 Component만 담는다(선언 subobject·Actor 없음). 열어서 Component 하나를 더해
// 저장하면 Actor·기존 Component의 NodeGuid는 그대로고 새 Component만 새 NodeGuid를 받으며, 다시
// 열면 같은 대응이다.
TEST(PrefabEditSession_OpenSaveRoundTripKeepsNodeGuids) {
    PrefabScene scene("prefab-edit-roundtrip");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle actor = scene.Spawn<SubobjectActor>();
    auto part = scene.world->AddComponent<SaveComponent>(actor);
    REQUIRE(part);
    const Guid actorNode = scene.world->GetEntityId(actor);
    OneGuid guids{part.Value(), PartNode};
    const ObjectHandle roots[] = {actor};
    REQUIRE(scene.Save(roots, guids.Guids()));

    PrefabArchetypeCache cache(scene.env.allocator);
    auto archetype = scene.Archetype(cache);
    REQUIRE(archetype);
    EditWorld edit(scene, cache, 1);
    REQUIRE(edit.Ready());
    PrefabEditSession session(scene.env.allocator);
    REQUIRE(OpenPrefabForEditing(*edit.prefabs, archetype.Value(), edit.level,
                                 RetypedFieldPolicy::Reject, session));
    CHECK(session.Asset() == FixedId(PrefabId));
    REQUIRE(session.Actors().Size() == 1);
    const ObjectHandle opened = session.Actors()[0];
    CHECK(edit.world->GetEntityId(opened) == actorNode);
    // 0번은 편집 Level의 WorldSettings다.
    const ObjectHandle settings = edit.world->LevelWorldSettings(edit.level);
    auto placed = edit.world->With<Level>(edit.level, [&](Level& value) noexcept {
        return value.Actors().Size() == 2 && value.Actors()[0] == settings &&
               value.Actors()[1] == opened && value.SpawnedActors().IsEmpty();
    });
    REQUIRE(placed);
    CHECK(placed.Value());
    CHECK(session.NodeCount() == 1);

    // 연 Actor의 Component 가운데 대응표에 있는 것은 PartNode다(선언 subobject는 대응표 밖).
    Array<ObjectHandle> components = edit.Components(opened);
    REQUIRE(components.Size() == ActorSubobjects + 1);
    ObjectHandle openedPart;
    for (const ObjectHandle component : components) {
        auto origin = edit.world->Objects().GetOrigin(edit.world->Access(), component);
        REQUIRE(origin);
        if (origin.Value() != ObjectOrigin::ClassSubobject) {
            openedPart = component;
        }
    }

    REQUIRE(!openedPart.IsNull());
    auto partGuid = session.NodeGuid(openedPart);
    REQUIRE(partGuid);
    CHECK(partGuid.Value() == PartNode);

    // Component 하나를 더해 저장한다.
    auto extra = edit.world->AddComponent<SaveComponent>(opened);
    REQUIRE(extra);
    auto saved =
        SavePrefab(scene.env.allocator, *scene.set, scene.lock, *edit.world,
                   MakePrefabBodySaveInput(session.Actors(), session.Guids()), session.Asset());
    REQUIRE(saved);
    auto extraGuid = session.NodeGuid(extra.Value());
    REQUIRE(extraGuid);
    CHECK(extraGuid.Value() != Guid{} && extraGuid.Value() != PartNode);
    CHECK(session.NodeCount() == 2);
    const PrefabAsset* asset = scene.Asset();
    REQUIRE(asset != nullptr);
    CHECK(asset->nodeInfo.Size() == 1 + ActorSubobjects + 2);
    CHECK(HasNode(*asset, actorNode) && HasNode(*asset, PartNode) &&
          HasNode(*asset, extraGuid.Value()));

    // 닫고 다시 연다(새 revision의 원형): 같은 NodeGuid 대응이다.
    REQUIRE(edit.world->DestroyActor(opened));
    REQUIRE(edit.world->Tick(1.0 / 60.0));
    auto reread = scene.Archetype(cache);
    REQUIRE(reread);
    CHECK(reread.Value()->ResolvedRevision() != archetype.Value()->ResolvedRevision());
    PrefabEditSession again(scene.env.allocator);
    REQUIRE(OpenPrefabForEditing(*edit.prefabs, reread.Value(), edit.level,
                                 RetypedFieldPolicy::Reject, again));
    REQUIRE(again.Actors().Size() == 1);
    CHECK(again.NodeCount() == 2);
    usize matched = 0;
    for (const ObjectHandle component : edit.Components(again.Actors()[0])) {
        auto origin = edit.world->Objects().GetOrigin(edit.world->Access(), component);
        REQUIRE(origin);
        if (origin.Value() == ObjectOrigin::ClassSubobject) {
            continue;
        }

        auto guid = again.NodeGuid(component);
        REQUIRE(guid);
        matched += guid.Value() == PartNode || guid.Value() == extraGuid.Value() ? 1 : 0;
    }

    CHECK(matched == 2);
    CHECK(again.NodeCount() == 2);
}

// 편집 World는 게임 hook을 부르지 않는다(12.7절). 같은 원형을 두 번 열면 AlreadyExists, 게임
// World나 Cooked 구성에 열면 Unsupported이고 모두 아무것도 남기지 않는다(세션은 빈 채).
TEST(PrefabEditSession_NoGameHooks) {
    PrefabScene scene("prefab-edit-hooks");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle roots[] = {scene.Spawn<PrefabHookActor>()};
    REQUIRE(scene.Save(roots, {}));
    PrefabArchetypeCache cache(scene.env.allocator);
    auto archetype = scene.Archetype(cache);
    REQUIRE(archetype);

    EditWorld edit(scene, cache, 2);
    REQUIRE(edit.Ready());
    usize awakened = 0;
    PrefabHookActor::SetAwakeHook(&CountAwake, &awakened);
    PrefabEditSession session(scene.env.allocator);
    auto opened = OpenPrefabForEditing(*edit.prefabs, archetype.Value(), edit.level,
                                       RetypedFieldPolicy::Reject, session);
    PrefabEditSession twice(scene.env.allocator);
    auto again = OpenPrefabForEditing(*edit.prefabs, archetype.Value(), edit.level,
                                      RetypedFieldPolicy::Reject, twice);
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    REQUIRE(opened);
    CHECK(awakened == 0);
    CHECK(again.Error() == ErrorCode::AlreadyExists);
    CHECK(twice.Actors().IsEmpty() && twice.Asset() == AssetId{});
    CHECK(edit.prefabs->LiveActors(FixedId(PrefabId)) == 1);

    EditWorld game(scene, cache, 3, WorldKind::Game);
    REQUIRE(game.Ready());
    PrefabEditSession rejected(scene.env.allocator);
    CHECK(OpenPrefabForEditing(*game.prefabs, archetype.Value(), game.level,
                               RetypedFieldPolicy::Reject, rejected)
              .Error() == ErrorCode::Unsupported);
    CHECK(rejected.Actors().IsEmpty());
    CHECK(game.prefabs->UsageCount() == 0);

    // Cooked 구성 PrefabWorld도 거부한다(EditorOnly 필드를 빼고 해석하므로 다시 저장하면 잃는다).
    EditWorld cooked(scene, cache, 5, WorldKind::Editor, ClassDefaultsConfiguration::Cooked);
    REQUIRE(cooked.Ready());
    PrefabEditSession stripped(scene.env.allocator);
    CHECK(OpenPrefabForEditing(*cooked.prefabs, archetype.Value(), cooked.level,
                               RetypedFieldPolicy::Reject, stripped)
              .Error() == ErrorCode::Unsupported);
    CHECK(stripped.Actors().IsEmpty());
}

// 열기는 로드다(12.7절): 복제 제외(DuplicateTransient) 필드도 저장 값으로 되살린다(spawn은 생성자
// 값 — SpawnPrefab_DuplicateTransientFieldsKeepConstructorValues).
TEST(PrefabEditSession_KeepsDuplicateTransientValues) {
    PrefabScene scene("prefab-edit-transient");
    REQUIRE(scene.ready);
    REQUIRE(scene.NewPrefab(PrefabId, PrefabPath));
    const ObjectHandle actor = scene.Spawn<PrefabCacheActor>();
    REQUIRE(scene.world->With<PrefabCacheActor>(actor, [](PrefabCacheActor& value) noexcept {
        value.cached = CachedValue;
        value.kept = KeptValue;
    }));
    const ObjectHandle roots[] = {actor};
    REQUIRE(scene.Save(roots, {}));
    PrefabArchetypeCache cache(scene.env.allocator);
    auto archetype = scene.Archetype(cache);
    REQUIRE(archetype);
    EditWorld edit(scene, cache, 4);
    REQUIRE(edit.Ready());
    PrefabEditSession session(scene.env.allocator);
    REQUIRE(OpenPrefabForEditing(*edit.prefabs, archetype.Value(), edit.level,
                                 RetypedFieldPolicy::Reject, session));
    REQUIRE(session.Actors().Size() == 1);
    auto values = edit.world->With<PrefabCacheActor>(
        session.Actors()[0], [](PrefabCacheActor& value) noexcept {
            return value.cached == CachedValue && value.kept == KeptValue;
        });
    REQUIRE(values);
    CHECK(values.Value());
}

} // namespace prefab_editing_tests_file
