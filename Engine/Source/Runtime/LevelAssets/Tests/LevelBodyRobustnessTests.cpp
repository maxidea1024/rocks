#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 본문 견고성 시험이다(Docs/Design/LevelPackage/05-DecisionsStages.ko.md 5.3절 LP2 완료 조건):
// worker 스레드 Validate(Begin·Commit은 소유 스레드), 본문 byte 변이(모든 위치 — 실패는 손상 계열
// 오류이고 Fatal·할당 실패 코드가 없으며 성공한 해석은 Level 하나), 할당 실패 주입(인코딩·세 단계
// 해석의 n번째 할당 실패가 그 할당 실패로 돌아오고 다음 시도가 성공한다 — 누수 없음).
using namespace rocks;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
namespace level_body_robustness_tests_file {

namespace {

constexpr Guid OtherLevelEntity{0x0e7e0000cc220000ull, 0x51};
constexpr AssetId MeshAsset{Guid{0x0a55e7000000cc01ull, 0x2}};
// 할당 실패 주입의 시도 상한이다(넘으면 끝나지 않는 단계로 본다).
constexpr uint64 MaxAllocationAttempts = 20000;

// 본문을 만드는 World다(Actor 셋 — 값·문자열·Soft 값·다른 Level Entity 값·Component 배열).
struct BodyWorld {
    BodyWorld() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelBodyRobustness";
        desc.context = {0x4c4252ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~BodyWorld() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // Level 하나를 채워 Editor 본문으로 인코딩한다.
    bool Encode(LevelBodyEncodeResult& out) noexcept {
        if (!registered || world.Get() == nullptr || !world->Initialize()) {
            return false;
        }

        auto level = world->CreateLevel("Robust");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        for (int32 index = 0; index < 3; ++index) {
            auto actor = world->SpawnActorDeferred<SaveActor>(params);
            if (!actor) {
                return false;
            }

            auto filled = world->With<SaveActor>(actor.Value(), [&](SaveActor& value) noexcept {
                value.score = 10 + index;
                value.target.entity = OtherLevelEntity;
                if (!value.caption.TryAssign("robust")) {
                    return false;
                }

                return value.asset.TryAssign(MeshAsset, "Body").IsOk();
            });
            if (!filled || !world->AddComponent<SaveComponent>(actor.Value())) {
                return false;
            }
        }

        level_ = level.Value();
        return EncodeLevelBody(allocator, world->Objects(), types, world->Access(), level_,
                               LevelSaveConfig::Editor, out)
            .IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
    ObjectHandle level_{};
};

WorldBodyTables Tables(const LevelBodyEncodeResult& body) noexcept {
    return WorldBodyTables{body.description.types.View(), body.description.subobjects.View()};
}

WorldBodyLoadOptions EditorOptions() noexcept {
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    return options;
}

// 다른 스레드에서 함수 하나를 실행하고 끝날 때까지 기다린다.
template <class Function>
bool RunOnWorker(Function& function) noexcept {
    platform::Thread thread;
    auto entry = [](void* context) noexcept { (*static_cast<Function*>(context))(); };
    if (thread.Start(entry, &function) != platform::ThreadStatus::Success) {
        return false;
    }

    if (thread.WaitForCompletion(10000) != platform::WaitResult::Signaled ||
        thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("Level body test worker failed to join");
    }

    return true;
}

// 손상 입력이 낼 수 있는 오류다(할당 실패·미정의 코드는 아니다).
bool IsCorruptionError(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::CorruptData:
    case ErrorCode::InvalidArgument:
    case ErrorCode::NotFound:
    case ErrorCode::CapacityExceeded:
    case ErrorCode::TypeMismatch:
    case ErrorCode::Unsupported:
        return true;
    default:
        return false;
    }
}

} // namespace

// worker Validate: Begin(소유 스레드) → Validate(worker) → Commit(소유 스레드)이 Actor 셋인 Level을
// 만든다.
TEST(LevelBody_ValidateOnWorkerThread) {
    BodyWorld fixture;
    LevelBodyEncodeResult body(fixture.allocator);
    REQUIRE(fixture.Encode(body));
    ObjectRegistry target(fixture.allocator, fixture.types, {0x4c4252ull, 2});
    {
        auto stage = BeginLevelBody(fixture.allocator, target, fixture.types, target.OwnerAccess(),
                                    body.bytes.View(), Tables(body), EditorOptions());
        REQUIRE(stage);
        ErrorCode validated = ErrorCode::DependencyFailed;
        auto validate = [&]() noexcept {
            auto result = ValidateWorldBody(*stage.Value());
            validated = result ? ErrorCode::None : result.Error();
        };
        REQUIRE(RunOnWorker(validate));
        REQUIRE(validated == ErrorCode::None);
        ConstructionContext transaction(target, target.OwnerAccess());
        auto root = CommitLevelBody(*stage.Value(), transaction, {});
        REQUIRE(root);
        auto level = target.Resolve<Level>(target.OwnerAccess(), root.Value().Handle());
        REQUIRE(level);
        CHECK(level.Value().Get().Value()->Actors().Size() == 3);
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
}

// 본문 byte 변이: 모든 위치의 byte를 뒤집은 본문을 세 단계로 해석한다. 실패는 손상 계열 오류(할당
// 실패가 아니다)이고 Fatal이 없다. 성공한 해석은 Level 하나다(값 byte만 바뀐 경우).
TEST(LevelBody_MutatedBytesFailCleanly) {
    BodyWorld fixture;
    LevelBodyEncodeResult body(fixture.allocator);
    REQUIRE(fixture.Encode(body));
    REQUIRE(!body.bytes.IsEmpty());
    ObjectRegistry target(fixture.allocator, fixture.types, {0x4c4252ull, 3});
    Array<uint8> mutated(fixture.allocator);
    REQUIRE(mutated.TryAppend(body.bytes.View()));
    usize failures = 0;
    usize successes = 0;
    bool unexpected = false;
    for (usize at = 0; at < mutated.Size(); ++at) {
        mutated[at] = static_cast<uint8>(mutated[at] ^ 0xff);
        ErrorCode error = ErrorCode::None;
        {
            auto stage =
                BeginLevelBody(fixture.allocator, target, fixture.types, target.OwnerAccess(),
                               mutated.View(), Tables(body), EditorOptions());
            if (!stage) {
                error = stage.Error();
            } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
                error = valid.Error();
            } else {
                ConstructionContext transaction(target, target.OwnerAccess());
                auto root = CommitLevelBody(*stage.Value(), transaction, {});
                if (!root) {
                    error = root.Error();
                } else if (!target.Resolve<Level>(target.OwnerAccess(), root.Value().Handle())) {
                    unexpected = true;
                }
            }
        }

        if (error == ErrorCode::None) {
            ++successes;
        } else {
            ++failures;
            unexpected = unexpected || !IsCorruptionError(error);
        }

        mutated[at] = body.bytes[at];
    }

    CHECK(!unexpected);
    CHECK(failures != 0);
    CHECK(failures + successes == body.bytes.Size());
    CHECK(target.Shutdown(target.OwnerAccess()));
}

// 할당 실패 주입: 인코딩과 세 단계 해석의 n번째 할당을 실패시키면 OutOfMemory로 돌아오고(부분
// 결과 없음), 실패를 끄면 성공한다. 시도 수는 유한하다.
TEST(LevelBody_AllocationFailures) {
    BodyWorld fixture;
    LevelBodyEncodeResult body(fixture.allocator);
    REQUIRE(fixture.Encode(body));
    test::NFailAllocator failing(fixture.allocator);

    // 인코딩.
    bool encodeDone = false;
    for (uint64 attempt = 1; attempt <= MaxAllocationAttempts && !encodeDone; ++attempt) {
        failing.FailOnAttempt(attempt);
        LevelBodyEncodeResult out(failing);
        auto encoded =
            EncodeLevelBody(failing, fixture.world->Objects(), fixture.types,
                            fixture.world->Access(), fixture.level_, LevelSaveConfig::Editor, out);
        if (encoded) {
            encodeDone = true;
            CHECK(out.bytes.Size() == body.bytes.Size());
        } else {
            CHECK(encoded.Error() == ErrorCode::OutOfMemory);
        }
    }

    CHECK(encodeDone);

    // 해석(Begin·Validate·Commit의 allocator).
    ObjectRegistry target(fixture.allocator, fixture.types, {0x4c4252ull, 4});
    bool loadDone = false;
    for (uint64 attempt = 1; attempt <= MaxAllocationAttempts && !loadDone; ++attempt) {
        failing.FailOnAttempt(attempt);
        ErrorCode error = ErrorCode::None;
        {
            auto stage = BeginLevelBody(failing, target, fixture.types, target.OwnerAccess(),
                                        body.bytes.View(), Tables(body), EditorOptions());
            if (!stage) {
                error = stage.Error();
            } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
                error = valid.Error();
            } else {
                ConstructionContext transaction(target, target.OwnerAccess());
                auto root = CommitLevelBody(*stage.Value(), transaction, {});
                if (!root) {
                    error = root.Error();
                } else {
                    auto level = target.Resolve<Level>(target.OwnerAccess(), root.Value().Handle());
                    CHECK(level && level.Value().Get().Value()->Actors().Size() == 3);
                }
            }
        }

        if (error == ErrorCode::None) {
            loadDone = true;
        } else {
            CHECK(error == ErrorCode::OutOfMemory);
        }
    }

    CHECK(loadDone);
    failing.DisableFailure();
    CHECK(target.Shutdown(target.OwnerAccess()));
}

// 본문 codec(02 2.6절): Zstd 왕복은 같은 byte, None은 저장 byte 그대로다. 손상(CorruptData):
// None인데 rawBytes가 있음, Zstd인데 rawBytes 0·상한 초과·푼 크기 다름, frame 손상·잘림, 모르는
// codec 값. 빈 본문 압축은 InvalidArgument다.
TEST(LevelBody_BodyCodecRoundTripAndCorruption) {
    BodyWorld fixture;
    LevelBodyEncodeResult body(fixture.allocator);
    REQUIRE(fixture.Encode(body));
    const Span<const uint8> raw = body.bytes.View();
    Array<uint8> packed(fixture.allocator);
    REQUIRE(CompressWorldBodyBytes(raw, MaxLevelBodyBytes, packed));
    Array<uint8> scratch(fixture.allocator);
    {
        auto decoded = DecodeWorldBodyBytes(WorldBodyCodec::Zstd, raw.Size(), MaxLevelBodyBytes,
                                            packed.View(), scratch);
        REQUIRE(decoded);
        CHECK(decoded.Value().Size() == raw.Size() &&
              platform::MemoryEquals(decoded.Value().Data(), raw.Data(), raw.Size()));
        auto plain = DecodeWorldBodyBytes(WorldBodyCodec::None, 0, MaxLevelBodyBytes, raw, scratch);
        REQUIRE(plain);
        CHECK(plain.Value().Data() == raw.Data() && plain.Value().Size() == raw.Size());
    }

    auto corrupt = [&](WorldBodyCodec codec, uint64 rawBytes, Span<const uint8> stored) noexcept {
        return DecodeWorldBodyBytes(codec, rawBytes, MaxLevelBodyBytes, stored, scratch).Error() ==
               ErrorCode::CorruptData;
    };
    CHECK(corrupt(WorldBodyCodec::None, raw.Size(), raw));
    CHECK(corrupt(WorldBodyCodec::Zstd, 0, packed.View()));
    CHECK(corrupt(WorldBodyCodec::Zstd, uint64{MaxLevelBodyBytes} + 1, packed.View()));
    CHECK(corrupt(WorldBodyCodec::Zstd, raw.Size() + 1, packed.View()));
    CHECK(corrupt(WorldBodyCodec::Zstd, raw.Size() - 1, packed.View()));
    CHECK(corrupt(WorldBodyCodec::Zstd, raw.Size(),
                  Span<const uint8>(packed.Data(), packed.Size() / 2)));
    CHECK(corrupt(WorldBodyCodec::Zstd, raw.Size(), raw));
    CHECK(corrupt(static_cast<WorldBodyCodec>(7), 0, raw));
    Array<uint8> empty(fixture.allocator);
    CHECK(CompressWorldBodyBytes(Span<const uint8>(), MaxLevelBodyBytes, empty).Error() ==
          ErrorCode::InvalidArgument);
}

// 모르는 노드 타입 건너뛰기(2.5절 LP9): WorldTestFixtures 타입(SaveActor·SaveComponent)이 든 본문을
// World 타입만 등록한 Registry로 읽는다. 끄면 NotFound다. 켜면 SaveActor와 그 Component를 건너뛰고
// (SkippedNodes), 보통 Actor 둘만 편입한다(Level actors의 null은 AdoptLevel이 정리 —
// droppedEntries).
TEST(LevelBody_SkipsUnknownTypes) {
    BodyWorld fixture;
    LevelBodyEncodeResult body(fixture.allocator);
    REQUIRE(fixture.Encode(body));
    // 보통 Actor 둘을 더해 다시 인코딩한다(Encode가 만든 Level에).
    SpawnParams params;
    params.level = fixture.level_;
    REQUIRE(fixture.world->SpawnActor<Actor>(params));
    REQUIRE(fixture.world->SpawnActor<Actor>(params));
    LevelBodyEncodeResult mixed(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, fixture.world->Objects(), fixture.types,
                            fixture.world->Access(), fixture.level_, LevelSaveConfig::Editor,
                            mixed));

    TypeRegistry worldOnly(fixture.allocator);
    ModuleRegistration modules(worldOnly, fixture.allocator);
    REQUIRE(RegisterWorldTypes(modules));
    {
        WorldDesc desc;
        desc.name = "LevelBodySkip";
        desc.context = {0x4c4253ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made =
            UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, worldOnly, desc);
        REQUIRE(made);
        World& target = *made.Value();
        REQUIRE(target.Initialize());
        WorldBodyLoadOptions options = EditorOptions();
        {
            auto stage =
                BeginLevelBody(fixture.allocator, target.Objects(), worldOnly, target.Access(),
                               mixed.bytes.View(), Tables(mixed), options);
            CHECK(stage.Error() == ErrorCode::NotFound);
        }

        target.SetKeepsPlacedNetActors(true);
        options.skipUnknownTypes = true;
        auto stage = BeginLevelBody(fixture.allocator, target.Objects(), worldOnly, target.Access(),
                                    mixed.bytes.View(), Tables(mixed), options);
        REQUIRE(stage);
        REQUIRE(ValidateWorldBody(*stage.Value()));
        // SaveActor 셋과 그 Component(선언 subobject·추가 Component 포함)를 건너뛴다.
        CHECK(stage.Value()->SkippedNodes() >= 6);
        LevelAdoptOptions adopt;
        adopt.levelAsset = AssetId{Guid{0x4c4253ull, 2}};
        auto adopted = AdoptLevelBody(fixture.allocator, target, *stage.Value(), Move(adopt));
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == 2 && adopted.Value().failedActors == 0 &&
              adopted.Value().droppedEntries >= 3 && adopted.Value().brokenLinks == 0);
        // 건너뛴 Actor의 Component는 목록에 빈 원소를 남기지 않지만 명단의 상태에는 든다.
        const LevelRosterState roster = target.GetLevelRosterState(adopted.Value().level);
        CHECK(roster.kept && roster.skippedObjects == stage.Value()->SkippedNodes());
        CHECK(roster.skippedObjects > adopted.Value().droppedEntries);
        // 클러스터 가입(06-World 6.9절)은 건너뛴 노드(null) 자리를 빼고 한다: 남은 Actor가
        // 소속이다. persistent Level의 WorldSettings는 그 Level 클러스터 소속이라 빼고 센다.
        usize members = 0;
        const ObjectHandle persistentSettings = target.LevelWorldSettings(target.PersistentLevel());
        target.ForEachActor([&](ObjectHandle actor) noexcept {
            if (actor == persistentSettings) {
                return;
            }

            auto member = target.Objects().InspectClusterMembership(target.Access(), actor);
            members += member && member.Value() ? 1 : 0;
        });
        CHECK(members == 2);
        stage.Value().Reset();
        REQUIRE(target.Shutdown());
    }

    CHECK(modules.Unregister());
}

// 저장한 클래스가 등록되지 않은 선언 subobject(Prefab 16.40.5절)도 저장한 클래스의 행으로 표를
// 맞춘다. 그 행이 없거나 버전이 다르거나, 지금 클래스의 행으로 바뀌어 있으면 손상이다.
TEST(LevelBody_ChecksRowsOfUnregisteredSubobjectClass) {
    using world_fixture::SubobjectActor;
    using world_fixture::SubobjectFancySceneComponent;
    using world_fixture::SubobjectLogicComponent;
    using world_fixture::SubobjectSceneComponent;
    using world_fixture::SubobjectSwapActor;
    BodyWorld fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    REQUIRE(fixture.world->Initialize());
    auto level = fixture.world->CreateLevel("Swapped");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    REQUIRE(fixture.world->SpawnActor<SubobjectSwapActor>(params));
    LevelBodyEncodeResult body(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, fixture.world->Objects(), fixture.types,
                            fixture.world->Access(), level.Value(), LevelSaveConfig::Editor, body));

    // SubobjectClass 교체를 뺀 SubobjectSwapActor와 교체 전 클래스만 아는 Registry다.
    TypeRegistry reduced(fixture.allocator);
    ModuleRegistration modules(reduced, fixture.allocator);
    REQUIRE(RegisterWorldTypes(modules));
    const TypeSchema& swap = GeneratedType<SubobjectSwapActor>::Schema();
    const TypeSchema& original = GeneratedType<SubobjectActor>::Schema();
    SubobjectSchema entries[3];
    REQUIRE(swap.subobjects.Size() == 3 && original.subobjects.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        entries[index] = swap.subobjects[index];
        entries[index].type = original.subobjects[index].type;
    }

    TypeSchema schema = swap;
    schema.subobjects = Span<const SubobjectSchema>(entries, 3);
    RuntimeTypeOps ops = GeneratedType<SubobjectSwapActor>::Ops();
    ops.initSubobjectDefaults = nullptr;
    auto scene = reduced.Register(GeneratedType<SubobjectSceneComponent>::Schema(),
                                  GeneratedType<SubobjectSceneComponent>::Ops());
    auto logic = reduced.Register(GeneratedType<SubobjectLogicComponent>::Schema(),
                                  GeneratedType<SubobjectLogicComponent>::Ops());
    auto base = reduced.Register(original, GeneratedType<SubobjectActor>::Ops());
    REQUIRE(scene && logic && base);
    auto owner = reduced.Register(schema, Move(ops));
    REQUIRE(owner);
    {
        WorldDesc desc;
        desc.name = "LevelBodyRows";
        desc.context = {0x4c4254ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, reduced, desc);
        REQUIRE(made);
        World& target = *made.Value();
        REQUIRE(target.Initialize());
        WorldBodyLoadOptions options = EditorOptions();
        options.skipUnknownTypes = true;
        const auto validate = [&](Span<const WorldBodyType> rows) noexcept {
            const WorldBodyTables tables{rows, body.description.subobjects.View()};
            auto stage = BeginLevelBody(fixture.allocator, target.Objects(), reduced,
                                        target.Access(), body.bytes.View(), tables, options);
            return stage ? ValidateWorldBody(*stage.Value()).Error() : stage.Error();
        };
        const Span<const WorldBodyType> saved = body.description.types.View();
        CHECK(validate(saved) == ErrorCode::None);

        // 저장한 클래스의 행을 빼거나, 버전을 바꾸거나, 지금 클래스의 행으로 바꾼다.
        const TypeId fancy = GeneratedType<SubobjectFancySceneComponent>::Id();
        Array<WorldBodyType> missing(fixture.allocator);
        Array<WorldBodyType> newer(fixture.allocator);
        Array<WorldBodyType> current(fixture.allocator);
        for (const WorldBodyType& row : saved) {
            WorldBodyType other = row;
            if (row.type == fancy) {
                ++other.schemaVersion;
            } else {
                REQUIRE(missing.TryPushBack(row));
            }

            REQUIRE(newer.TryPushBack(other));
        }

        REQUIRE(missing.Size() + 1 == saved.Size());
        WorldBodyType now;
        now.type = GeneratedType<SubobjectSceneComponent>::Id();
        now.schemaVersion = GeneratedType<SubobjectSceneComponent>::Schema().version;
        usize at = 0;
        while (at < missing.Size() && GuidLess(missing[at].type, now.type)) {
            ++at;
        }

        REQUIRE(current.TryAppend(missing.View()) && current.TryInsert(now, at));
        CHECK(validate(missing.View()) == ErrorCode::CorruptData);
        CHECK(validate(newer.View()) == ErrorCode::CorruptData);
        CHECK(validate(current.View()) == ErrorCode::CorruptData);
        REQUIRE(target.Shutdown());
    }

    CHECK(reduced.Unregister(owner.Value()));
    CHECK(reduced.Unregister(base.Value()));
    CHECK(reduced.Unregister(logic.Value()));
    CHECK(reduced.Unregister(scene.Value()));
    CHECK(modules.Unregister());
}

// 선언 subobject의 Required 대상(2.5절 LP9): NeedyActor의 선언 Component가 Required로 모르는 타입
// Actor(SaveActor)를 가리키면 그 Component만 뺄 수 없으므로 소유 NeedyActor를 건너뛴다(그
// Component는 Outer 규칙으로 따라간다). 보통 Actor는 그대로 편입한다.
TEST(LevelBody_SkipsOwnerOfDeclaredSubobjectWithRequiredTarget) {
    BodyWorld fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    REQUIRE(fixture.world->Initialize());
    auto level = fixture.world->CreateLevel("Needy");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto unknown = fixture.world->SpawnActorDeferred<world_fixture::SaveActor>(params);
    auto needy = fixture.world->SpawnActorDeferred<world_fixture::NeedyActor>(params);
    REQUIRE(unknown && needy);
    REQUIRE(fixture.world->SpawnActor<Actor>(params));
    ObjectHandle component{};
    REQUIRE(fixture.world->With<world_fixture::NeedyActor>(
        needy.Value(), [&](world_fixture::NeedyActor& actor) noexcept {
            component = actor.needy.Handle();
            return true;
        }));
    REQUIRE(!component.IsNull());
    {
        ObjectRegistry& registry = fixture.world->Objects();
        const ObjectAccessContext access = fixture.world->Access();
        auto borrowed = registry.ResolveForWrite<world_fixture::NeedyComponent>(access, component);
        REQUIRE(borrowed);
        auto pointer = borrowed.Value().Get();
        REQUIRE(pointer);
        REQUIRE(registry.SetReference(access, component, pointer.Value()->needed, unknown.Value()));
    }

    LevelBodyEncodeResult body(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, fixture.world->Objects(), fixture.types,
                            fixture.world->Access(), level.Value(), LevelSaveConfig::Editor, body));

    // 대상 Registry: World 타입과 Needy 타입만(SaveActor·SaveComponent 없음).
    TypeRegistry narrow(fixture.allocator);
    ModuleRegistration modules(narrow, fixture.allocator);
    REQUIRE(RegisterWorldTypes(modules));
    auto needyComponent = GeneratedType<world_fixture::NeedyComponent>::Register(narrow);
    auto needyActor = GeneratedType<world_fixture::NeedyActor>::Register(narrow);
    REQUIRE(needyComponent && needyActor);
    {
        WorldDesc desc;
        desc.name = "LevelBodyNeedy";
        desc.context = {0x4c424eull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, narrow, desc);
        REQUIRE(made);
        World& target = *made.Value();
        REQUIRE(target.Initialize());
        WorldBodyLoadOptions options = EditorOptions();
        options.skipUnknownTypes = true;
        auto stage = BeginLevelBody(fixture.allocator, target.Objects(), narrow, target.Access(),
                                    body.bytes.View(), Tables(body), options);
        REQUIRE(stage);
        REQUIRE(ValidateWorldBody(*stage.Value()));
        auto adopted = AdoptLevelBody(fixture.allocator, target, *stage.Value());
        REQUIRE(adopted);
        // 남은 Actor는 보통 Actor 하나다(SaveActor·NeedyActor 둘 다 빠졌다).
        CHECK(adopted.Value().actors == 1 && adopted.Value().failedActors == 0);
        usize needyActors = 0;
        target.ForEachActor([&](ObjectHandle actor) noexcept {
            needyActors += target.With<world_fixture::NeedyActor>(
                               actor, [](world_fixture::NeedyActor&) noexcept { return true; })
                               ? 1
                               : 0;
        });
        CHECK(needyActors == 0);
        stage.Value().Reset();
        REQUIRE(target.Shutdown());
    }

    // 파생 타입을 먼저 뗀다(World 타입 등록 해제가 파생이 있으면 실패한다).
    CHECK(narrow.Unregister(needyActor.Value()));
    CHECK(narrow.Unregister(needyComponent.Value()));
    CHECK(modules.Unregister());
}

// 결정성(05 5.3절 LP2 — 다른 등록 순서·다른 메모리 배치): 고정 Entity ID로 같은 Level(SaveActor 둘
// — 값·Soft 값·Component)을 두 World에 만들어 인코딩하면 같은 byte다. 둘째 World의 TypeRegistry는
// LevelAssets 타입을 먼저 등록해 등록 순서가 다르고, allocator·Registry·handle이 다르다(프로세스가
// 달라도 바뀌는 입력은 주소·handle·등록 순서뿐이라 그 대역이다).
namespace {

bool EncodeFixedLevel(bool levelAssetsFirst, Array<uint8>& out) noexcept {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    bool registered = true;
    if (levelAssetsFirst) {
        registered = RegisterLevelAssetsTypes(modules).IsOk();
    }

    registered = registered && RegisterWorldTypes(modules).IsOk() &&
                 generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk() &&
                 (levelAssetsFirst || RegisterLevelAssetsTypes(modules).IsOk());
    bool encoded = false;
    if (registered) {
        WorldDesc desc;
        desc.name = "LevelBodyDeterminism";
        desc.context = {0x4c4244ull, levelAssetsFirst ? 2u : 1u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            World& world = *made.Value();
            auto level = world.CreateLevel("Fixed");
            bool built = static_cast<bool>(level);
            for (uint64 index = 0; built && index < 2; ++index) {
                SpawnParams params;
                params.level = level.Value();
                params.entityGuid = Guid{0x0de7e5000000aa00ull, index + 1};
                auto actor = world.SpawnActorDeferred<SaveActor>(params);
                built = actor && world.AddComponent<SaveComponent>(actor.Value()) &&
                        world.With<SaveActor>(actor.Value(), [&](SaveActor& value) noexcept {
                            value.score = static_cast<int32>(index + 10);
                            return value.caption.TryAssign("fixed").IsOk() &&
                                   value.asset.TryAssign(MeshAsset, "Body").IsOk();
                        });
            }

            LevelBodyEncodeResult body(allocator);
            encoded = built &&
                      EncodeLevelBody(allocator, world.Objects(), types, world.Access(),
                                      level.Value(), LevelSaveConfig::Editor, body)
                          .IsOk() &&
                      out.TryAppend(body.bytes.View()).IsOk();
            encoded = world.Shutdown().IsOk() && encoded;
        }
    }

    return modules.Unregister().IsOk() && encoded;
}

} // namespace

TEST(LevelBody_EncodingIndependentOfRegistrationAndLayout) {
    SystemAllocator allocator;
    Array<uint8> first(allocator);
    Array<uint8> second(allocator);
    REQUIRE(EncodeFixedLevel(false, first));
    REQUIRE(EncodeFixedLevel(true, second));
    REQUIRE(!first.IsEmpty());
    CHECK(first.Size() == second.Size() &&
          platform::MemoryEquals(first.Data(), second.Data(), first.Size()));
}

} // namespace level_body_robustness_tests_file
