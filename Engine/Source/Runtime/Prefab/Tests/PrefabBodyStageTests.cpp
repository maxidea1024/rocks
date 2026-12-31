#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 프리팹 spawn이 쓰는 WorldBody·Core 보강 시험이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.3절
// PF3b): 건너뛰는 필드 플래그(skippedFlags), 앞선 표 판정 쓰기(judged), 여러 본문 한 Commit(Stage·
// Finish 나누기), 트랜잭션 생성 출처(SetCreationOrigin). 원형 본문은 편집 World의 Actor를
// EncodePrefabBody로 인코딩해 만든다.
using namespace rocks;
using world_fixture::PrefabCacheActor;
using world_fixture::SubobjectActor;

namespace prefab_body_stage_tests_file {

namespace {

constexpr uint64 StageContextKind = 0x505342ull;
// PrefabCacheActor에 시험이 넣는 값이다(생성자 값 0과 다르다).
constexpr int32 CachedValue = 5;
constexpr int32 KeptValue = 6;
// SubobjectActor의 선언 subobject 수다(root·part·logic).
constexpr usize ActorSubobjects = 3;

// World·Prefab·fixture 타입을 등록한 TypeRegistry와 원형을 만들 World 하나다.
struct StageScene {
    StageScene() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "PrefabStage";
        desc.context = {StageContextKind, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made) {
            world = Move(made.Value());
        }
    }

    ~StageScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        if (!registered || world.Get() == nullptr || !world->Initialize()) {
            return false;
        }

        auto created = world->CreateLevel("Stage");
        if (!created) {
            return false;
        }

        level = created.Value();
        return true;
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    bool Encode(ObjectHandle root, PrefabBodyEncodeResult& out) noexcept {
        const ObjectHandle roots[] = {root};
        return EncodePrefabBody(allocator, world->Objects(), types, world->Access(), roots, {}, out)
            .IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
    ObjectHandle level;
};

// 값이 있는 PrefabCacheActor 원형 본문을 만든다(cached는 DuplicateTransient).
bool EncodeCacheActor(StageScene& scene, PrefabBodyEncodeResult& out) noexcept {
    const ObjectHandle actor = scene.Spawn<PrefabCacheActor>();
    auto written = scene.world->With<PrefabCacheActor>(actor, [](PrefabCacheActor& value) noexcept {
        value.cached = CachedValue;
        value.kept = KeptValue;
    });
    return written && scene.Encode(actor, out);
}

WorldBodyTables TablesOf(const PrefabBodyEncodeResult& body) noexcept {
    return WorldBodyTables{body.description.types.View(), body.description.subobjects.View()};
}

WorldBodyLoadOptions EditorLoad() noexcept {
    WorldBodyLoadOptions options;
    options.limits = MakePrefabGraphLimits();
    options.configuration = ClassDefaultsConfiguration::Editor;
    options.label = "Prefab body";
    return options;
}

// 본문 하나를 target에 Begin·Validate한다.
Result<UniquePtr<WorldBodyStage>> Open(StageScene& scene, ObjectRegistry& target,
                                       const PrefabBodyEncodeResult& body,
                                       const WorldBodyLoadOptions& options) noexcept {
    auto stage = BeginWorldBody(scene.allocator, target, scene.types, target.OwnerAccess(),
                                body.bytes.View(), TablesOf(body), options);
    if (!stage) {
        return stage;
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return Result<UniquePtr<WorldBodyStage>>::Failure(valid.Error());
    }

    return stage;
}

} // namespace

// skippedFlags: DuplicateTransient 필드는 본문에 값이 있어도 생성자 값을 지키고 다른 필드는 원형
// 값이다(프리팹 spawn 3.3절 7항). 플래그 없이 열면 원형 값이다.
TEST(WorldBody_SkippedFlagsKeepConstructorValues) {
    StageScene scene;
    REQUIRE(scene.Ready());
    PrefabBodyEncodeResult body(scene.allocator);
    REQUIRE(EncodeCacheActor(scene, body));

    auto load = [&](uint32 skipped, int32& cached, int32& kept) noexcept {
        ObjectRegistry target(scene.allocator, scene.types, {StageContextKind, 2});
        {
            WorldBodyLoadOptions options = EditorLoad();
            options.skippedFlags = skipped;
            auto stage = Open(scene, target, body, options);
            REQUIRE(stage);
            const uint32 roots[] = {0};
            RootRef<Object> held[1];
            ConstructionContext transaction(target, target.OwnerAccess());
            REQUIRE(CommitWorldBody(*stage.Value(), transaction, roots, held, {}));
            auto value = target.Resolve<PrefabCacheActor>(target.OwnerAccess(), held[0].Handle());
            REQUIRE(value);
            cached = value.Value().Get().Value()->cached;
            kept = value.Value().Get().Value()->kept;
            held[0].Reset();
            stage.Value().Reset();
        }

        CHECK(target.Shutdown(target.OwnerAccess()));
    };
    int32 cached = 0;
    int32 kept = 0;
    load(0, cached, kept);
    CHECK(cached == CachedValue && kept == KeptValue);
    load(static_cast<uint32>(FieldFlags::DuplicateTransient) |
             static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient),
         cached, kept);
    CHECK(cached == 0 && kept == KeptValue);

    // EditorOnly 제외(Cooked)와 겹치는 건너뛰기는 호출자 오류다(본문 손상 진단이 아니다).
    ObjectRegistry target(scene.allocator, scene.types, {StageContextKind, 6});
    WorldBodyLoadOptions cooked = EditorLoad();
    cooked.configuration = ClassDefaultsConfiguration::Cooked;
    cooked.skippedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
    cooked.diagnostic = &code;
    auto overlap = BeginWorldBody(scene.allocator, target, scene.types, target.OwnerAccess(),
                                  body.bytes.View(), TablesOf(body), cooked);
    CHECK(overlap.Error() == ErrorCode::InvalidArgument);
    CHECK(code == AssetDiagnosticCode::None);
    CHECK(target.Shutdown(target.OwnerAccess()));
}

// judged: 앞선 판정을 주면 Begin이 표를 다시 판정하지 않는다 — Cooked에서 지문이 다른 표도 열리고
// (판정했다면 Unsupported), Editor의 변경 타입 목록은 준 판정 그대로다. readOnly 판정은
// InvalidArgument다.
TEST(WorldBody_JudgedSkipsTableCheck) {
    StageScene scene;
    REQUIRE(scene.Ready());
    PrefabBodyEncodeResult body(scene.allocator);
    REQUIRE(EncodeCacheActor(scene, body));
    REQUIRE(!body.description.types.IsEmpty());
    Array<WorldBodyType> changed(scene.allocator);
    REQUIRE(changed.TryAppend(body.description.types.View()));
    changed[0].classDefaults.bytes[0] ^= 1;
    const WorldBodyTables tables{changed.View(), body.description.subobjects.View()};

    ObjectRegistry target(scene.allocator, scene.types, {StageContextKind, 3});
    WorldBodyLoadOptions cooked = EditorLoad();
    cooked.configuration = ClassDefaultsConfiguration::Cooked;
    auto refused = BeginWorldBody(scene.allocator, target, scene.types, target.OwnerAccess(),
                                  body.bytes.View(), tables, cooked);
    CHECK(refused.Error() == ErrorCode::Unsupported);

    WorldBodyTableCheck judged(scene.allocator);
    judged.configuration = ClassDefaultsConfiguration::Cooked;
    cooked.judged = &judged;
    auto accepted = BeginWorldBody(scene.allocator, target, scene.types, target.OwnerAccess(),
                                   body.bytes.View(), tables, cooked);
    REQUIRE(accepted);
    CHECK(accepted.Value()->ChangedDefaultTypes().IsEmpty());
    accepted.Value().Reset();

    // 다른 구성의 판정은 받지 않는다(Cooked 판정을 Editor 해석에).
    WorldBodyLoadOptions editor = EditorLoad();
    editor.judged = &judged;
    auto mismatched = BeginWorldBody(scene.allocator, target, scene.types, target.OwnerAccess(),
                                     body.bytes.View(), TablesOf(body), editor);
    CHECK(mismatched.Error() == ErrorCode::InvalidArgument);

    // Editor: 표가 같아도 준 판정의 변경 목록을 쓴다.
    const TypeId marked = body.description.types[0].type;
    REQUIRE(judged.changedDefaults.TryPushBack(marked));
    judged.configuration = ClassDefaultsConfiguration::Editor;
    auto reused = BeginWorldBody(scene.allocator, target, scene.types, target.OwnerAccess(),
                                 body.bytes.View(), TablesOf(body), editor);
    REQUIRE(reused);
    REQUIRE(reused.Value()->ChangedDefaultTypes().Size() == 1);
    CHECK(reused.Value()->ChangedDefaultTypes()[0] == marked);
    reused.Value().Reset();

    // 판정은 건너뛰기 없이 계산한 것이다.
    editor.skipUnknownTypes = true;
    auto skipping = BeginWorldBody(scene.allocator, target, scene.types, target.OwnerAccess(),
                                   body.bytes.View(), TablesOf(body), editor);
    CHECK(skipping.Error() == ErrorCode::InvalidArgument);
    editor.skipUnknownTypes = false;

    judged.readOnly = true;
    auto newer = BeginWorldBody(scene.allocator, target, scene.types, target.OwnerAccess(),
                                body.bytes.View(), TablesOf(body), editor);
    CHECK(newer.Error() == ErrorCode::InvalidArgument);
    CHECK(target.Shutdown(target.OwnerAccess()));
}

// 여러 본문 한 Commit: 같은 원형의 Stage 둘을 한 transaction에 올려 한 번 공개하고 본문마다
// Finish한다. Stage·Finish를 두 번 부르거나 Stage 전에 Finish하면 InvalidArgument다.
TEST(WorldBody_StagesSeveralBodiesInOneCommit) {
    StageScene scene;
    REQUIRE(scene.Ready());
    PrefabBodyEncodeResult body(scene.allocator);
    REQUIRE(EncodeCacheActor(scene, body));
    ObjectRegistry target(scene.allocator, scene.types, {StageContextKind, 4});
    {
        auto first = Open(scene, target, body, EditorLoad());
        auto second = Open(scene, target, body, EditorLoad());
        REQUIRE(first);
        REQUIRE(second);
        CHECK(FinishWorldBodyCommit(*first.Value()).Error() == ErrorCode::InvalidArgument);

        ConstructionContext transaction(target, target.OwnerAccess());
        auto a = StageWorldBodyObjects(*first.Value(), transaction);
        REQUIRE(a);
        auto b = StageWorldBodyObjects(*second.Value(), transaction);
        REQUIRE(b);
        REQUIRE(a.Value().Size() == 1 && b.Value().Size() == 1);
        const ObjectHandle roots[] = {a.Value()[0], b.Value()[0]};
        CHECK(roots[0] != roots[1]);
        RootRef<Object> held[2];
        REQUIRE(transaction.Commit(roots, held));
        CHECK(FinishWorldBodyCommit(*first.Value()));
        CHECK(FinishWorldBodyCommit(*second.Value()));
        CHECK(FinishWorldBodyCommit(*first.Value()).Error() == ErrorCode::InvalidArgument);
        for (RootRef<Object>& root : held) {
            auto value = target.Resolve<PrefabCacheActor>(target.OwnerAccess(), root.Handle());
            REQUIRE(value);
            CHECK(value.Value().Get().Value()->kept == KeptValue);
            root.Reset();
        }

        // 본문 하나의 Stage가 실패하면(여기서는 다른 Registry의 Stage — graph 사전 확인 실패라
        // graph는 transaction을 고정하지 않는다) transaction이 고정되어 앞서 올린 본문도 공개되지
        // 않는다.
        ObjectRegistry other(scene.allocator, scene.types, {StageContextKind, 7});
        {
            auto stranger = Open(scene, other, body, EditorLoad());
            REQUIRE(stranger);
            auto kept = Open(scene, target, body, EditorLoad());
            REQUIRE(kept);
            ConstructionContext mixed(target, target.OwnerAccess());
            auto staged = StageWorldBodyObjects(*kept.Value(), mixed);
            REQUIRE(staged);
            CHECK(!StageWorldBodyObjects(*stranger.Value(), mixed));
            CHECK(!mixed.CheckOpen());
            const ObjectHandle only[] = {staged.Value()[0]};
            RootRef<Object> none[1];
            CHECK(!mixed.Commit(only, none));
            CHECK(none[0].Handle().IsNull());
            mixed.Rollback();
            stranger.Value().Reset();
            kept.Value().Reset();
        }

        CHECK(other.Shutdown(other.OwnerAccess()));

        // 이미 올린 Stage를 다시 올리면 transaction이 고정된다.
        ConstructionContext again(target, target.OwnerAccess());
        CHECK(StageWorldBodyObjects(*first.Value(), again).Error() == ErrorCode::InvalidArgument);
        CHECK(again.CheckOpen().Error() == ErrorCode::InvalidArgument);
        again.Rollback();
        first.Value().Reset();
        second.Value().Reset();
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
}

// 생성 출처: SetCreationOrigin(PrefabNode) 트랜잭션의 본문 객체 노드는 PrefabNode, 선언 subobject는
// ClassSubobject다. 정하지 않으면 Default다. ClassSubobject는 정할 수 없다.
TEST(ConstructionContext_CreationOriginMarksCreatedObjects) {
    StageScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Spawn<SubobjectActor>();
    PrefabBodyEncodeResult body(scene.allocator);
    REQUIRE(scene.Encode(actor, body));
    REQUIRE(body.description.objectCount == 1 + ActorSubobjects);

    auto load = [&](bool prefab, ObjectOrigin& rootOrigin, usize& classSubobjects) noexcept {
        ObjectRegistry target(scene.allocator, scene.types, {StageContextKind, 5});
        {
            auto stage = Open(scene, target, body, EditorLoad());
            REQUIRE(stage);
            ConstructionContext transaction(target, target.OwnerAccess());
            CHECK(transaction.SetCreationOrigin(ObjectOrigin::ClassSubobject).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(transaction.CheckOpen());
            if (prefab) {
                REQUIRE(transaction.SetCreationOrigin(ObjectOrigin::PrefabNode));
                CHECK(transaction.CreationOrigin() == ObjectOrigin::PrefabNode);
            }

            const uint32 roots[] = {0};
            RootRef<Object> held[1];
            REQUIRE(CommitWorldBody(*stage.Value(), transaction, roots, held, {}));
            classSubobjects = 0;
            for (const ObjectHandle node : stage.Value()->Nodes()) {
                auto origin = target.GetOrigin(target.OwnerAccess(), node);
                REQUIRE(origin);
                if (node == held[0].Handle()) {
                    rootOrigin = origin.Value();
                } else if (origin.Value() == ObjectOrigin::ClassSubobject) {
                    ++classSubobjects;
                }
            }

            held[0].Reset();
            stage.Value().Reset();
        }

        CHECK(target.Shutdown(target.OwnerAccess()));
    };
    ObjectOrigin rootOrigin = ObjectOrigin::ClassSubobject;
    usize classSubobjects = 0;
    load(true, rootOrigin, classSubobjects);
    CHECK(rootOrigin == ObjectOrigin::PrefabNode);
    CHECK(classSubobjects == ActorSubobjects);
    load(false, rootOrigin, classSubobjects);
    CHECK(rootOrigin == ObjectOrigin::Default);
    CHECK(classSubobjects == ActorSubobjects);
}

} // namespace prefab_body_stage_tests_file
