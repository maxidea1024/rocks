#include <AssetRuntime/DuplicatedTextId.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <Localization/Text.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldTypes.generated.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <math.h>

// 레벨 본문 인코딩 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.1절 LP2c): World Level에서
// graph Include로 본문을 만들고(노드 1 = Level), 표·Actor 수·Soft 쓰임 합치기(같은 (asset, 경로)는
// 하나)·다른 Level SoftEntityId 값(같은 Level 원래 값은 빼고 중복 없음)을 낸다. 같은 World 두 번
// 인코딩은 같은 byte, Editor·Cooked 본문 모두 세 단계 해석으로 다른 Registry에 다시 읽힌다. Level이
// 아닌 handle은 TypeMismatch다.
using namespace rocks;
using world_fixture::DuplicateTextActor;
using world_fixture::SaveActor;
namespace level_body_encode_tests_file {

namespace {

constexpr Guid OtherLevelEntity{0x0e7e0000aa110000ull, 0x77};
constexpr AssetId MeshAsset{Guid{0x0a55e7000000aa01ull, 0x1}};

struct EncodeWorld {
    explicit EncodeWorld(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelBodyEncode";
        desc.context = {0x4c4245ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~EncodeWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

// LevelBodyLoaded 호출을 기록한다(편입 전 콜백 — RocksStrata 40.8절 5).
struct LoadedProbe {
    World* world = nullptr;
    uint32 calls = 0;
    ObjectHandle level{};
    bool adoptedAtCall = true;
    bool inWorldAtCall = true;
};

Result<void> RecordLoaded(void* user, ObjectHandle level) noexcept {
    LoadedProbe& probe = *static_cast<LoadedProbe*>(user);
    ++probe.calls;
    probe.level = level;
    probe.inWorldAtCall = probe.world->HasLevel(level);
    auto borrowed = probe.world->Objects().Resolve<Level>(probe.world->Access(), level);
    if (!borrowed) {
        return Result<void>::Success();
    }

    auto value = borrowed.Value().Get();
    probe.adoptedAtCall = !value || value.Value()->IsAdopted();

    return Result<void>::Success();
}

} // namespace

// 본문 값이 고른 클래스(Docs/Design/SparksRelease.ko.md 4.1.1절): WorldSettings의 ClassRef 값이
// 본문 노드에 없는 클래스를 가리키면 classUses에 하나로 든다. 비우면 없다.
TEST(LevelBody_ClassUses) {
    EncodeWorld fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    // 게임 World에서는 persistent Level만 WorldSettings를 받는다.
    const ObjectHandle level = world.PersistentLevel();
    const ObjectHandle settings = world.LevelWorldSettings(level);
    REQUIRE(!settings.IsNull());
    LevelBodyEncodeResult encoded(fixture.allocator);
    const auto encode = [&](TypeId type, LevelSaveConfig config) noexcept {
        return world.With<WorldSettings>(settings,
                                         [type](WorldSettings& value) noexcept {
                                             value.directorOverride = ClassRef<Actor>(type);
                                         }) &&
               EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                               level, config, encoded);
    };
    const TypeId picked = GeneratedType<SaveActor>::Id();
    REQUIRE(encode(TypeId{}, LevelSaveConfig::Editor));
    CHECK(encoded.classUses.IsEmpty());
    for (const LevelSaveConfig config : {LevelSaveConfig::Editor, LevelSaveConfig::Cooked}) {
        REQUIRE(encode(picked, config));
        REQUIRE(encoded.classUses.Size() == 1);
        CHECK(encoded.classUses[0] == picked);
        for (const WorldBodyType& type : encoded.description.types) {
            CHECK(!(type.type == picked));
        }
    }

    REQUIRE(encode(TypeId{}, LevelSaveConfig::Editor));
    CHECK(encoded.classUses.IsEmpty());
}

TEST(LevelBody_EncodeWorldLevel) {
    EncodeWorld fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Encoded");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto first = world.SpawnActorDeferred<SaveActor>(params);
    auto second = world.SpawnActorDeferred<SaveActor>(params);
    REQUIRE(first && second);
    auto secondGuid = world.With<Actor>(
        second.Value(), [](Actor& actor) noexcept { return actor.GetEntityGuid(); });
    REQUIRE(secondGuid);
    // first → second(같은 Level 원래 값 — 다른 Level 목록에 들지 않는다), second → 다른 Level
    // Entity ID, 둘 다 같은 Soft 값(합쳐진다).
    auto filled = world.With<SaveActor>(first.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = secondGuid.Value();
        return actor.asset.TryAssign(MeshAsset, "Body");
    });
    REQUIRE(filled);
    filled = world.With<SaveActor>(second.Value(), [&](SaveActor& actor) noexcept {
        actor.target.entity = OtherLevelEntity;
        return actor.asset.TryAssign(MeshAsset, "Body");
    });
    REQUIRE(filled);

    LevelBodyEncodeResult editor(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, editor));
    // 본문 노드 handle(40.8절 4): graph 노드 수와 같고 첫 노드가 Level이다.
    REQUIRE(!editor.nodes.IsEmpty());
    CHECK(editor.nodes[0] == level.Value());
    CHECK(editor.nodes.Size() == editor.description.objectCount);
    CHECK(editor.actorCount == 2);
    CHECK(editor.description.objectCount >= 3);
    REQUIRE(editor.softUses.Size() == 1);
    CHECK(editor.softUses[0].value.asset == MeshAsset &&
          editor.softUses[0].value.objectPath.View() == "Body" && editor.softUses[0].plain &&
          !editor.softUses[0].lazy && !editor.softUses[0].editorOnly);
    REQUIRE(editor.crossLevelEntities.Size() == 1);
    CHECK(editor.crossLevelEntities[0] == OtherLevelEntity);

    // 결정성: 같은 World를 다시 인코딩하면 같은 byte다.
    LevelBodyEncodeResult again(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, again));
    CHECK(again.bytes.Size() == editor.bytes.Size() &&
          platform::MemoryEquals(again.bytes.Data(), editor.bytes.Data(), editor.bytes.Size()));

    LevelBodyEncodeResult cooked(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Cooked, cooked));

    // Level이 아닌 handle.
    LevelBodyEncodeResult wrong(fixture.allocator);
    CHECK(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                          first.Value(), LevelSaveConfig::Editor, wrong)
              .Error() == ErrorCode::TypeMismatch);

    // 두 본문 모두 다른 Registry로 다시 읽힌다(Level 하나와 Actor 둘).
    struct Case {
        const LevelBodyEncodeResult* body;
        ClassDefaultsConfiguration configuration;
    };
    const Case cases[] = {{&editor, ClassDefaultsConfiguration::Editor},
                          {&cooked, ClassDefaultsConfiguration::Cooked}};
    for (const Case& item : cases) {
        ObjectRegistry target(fixture.allocator, fixture.types, {0x4c4245ull, 2});
        {
            WorldBodyLoadOptions options;
            options.configuration = item.configuration;
            auto stage = BeginLevelBody(fixture.allocator, target, fixture.types,
                                        target.OwnerAccess(), item.body->bytes.View(),
                                        WorldBodyTables{item.body->description.types.View(),
                                                        item.body->description.subobjects.View()},
                                        options);
            REQUIRE(stage);
            REQUIRE(ValidateWorldBody(*stage.Value()));
            ConstructionContext transaction(target, target.OwnerAccess());
            auto root = CommitLevelBody(*stage.Value(), transaction, {});
            REQUIRE(root);
            auto loaded = target.Resolve<Level>(target.OwnerAccess(), root.Value().Handle());
            REQUIRE(loaded);
            CHECK(loaded.Value().Get().Value()->Actors().Size() == 2);
        }

        CHECK(target.Shutdown(target.OwnerAccess()));
    }

    REQUIRE(world.Shutdown());
}

// Soft 다시 쓰기 표(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G3): 표가 항목 둘이면 두
// 값이 각자의 to로 바뀌고 표 밖 값은 그대로다. 객체 경로는 그대로다. 같은 표로 두 번 인코딩하면
// 같은 byte다. 빈 표는 바꾸지 않는다(본문이 표 없는 인코딩과 같다).
TEST(WorldBody_SoftRewriteTable) {
    constexpr AssetId ArmAsset{Guid{0x0a55e7000000aa02ull, 0x2}};
    constexpr AssetId LegAsset{Guid{0x0a55e7000000aa03ull, 0x3}};
    constexpr AssetId MeshCopy{Guid{0x0c0b1e000000bb01ull, 0x11}};
    constexpr AssetId ArmCopy{Guid{0x0c0b1e000000bb02ull, 0x12}};
    constexpr usize SoftActors = 3;
    EncodeWorld fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Rewritten");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    const AssetId targets[SoftActors] = {MeshAsset, ArmAsset, LegAsset};
    const char* paths[SoftActors] = {"Body", "Arm", "Leg"};
    for (usize index = 0; index < SoftActors; ++index) {
        auto actor = world.SpawnActorDeferred<SaveActor>(params);
        REQUIRE(actor);
        REQUIRE(world.With<SaveActor>(actor.Value(), [&](SaveActor& value) noexcept {
            return value.asset.TryAssign(targets[index], paths[index]);
        }));
    }

    PackageAssetRemap table[] = {{MeshAsset, MeshCopy}, {ArmAsset, ArmCopy}};
    if (GuidLess(table[1].from.value, table[0].from.value)) {
        const PackageAssetRemap first = table[0];
        table[0] = table[1];
        table[1] = first;
    }

    LevelBodyEncodeResult rewritten(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, rewritten,
                            WorldBodyRewrite{table}));
    LevelBodyEncodeResult again(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, again,
                            WorldBodyRewrite{table}));
    CHECK(
        again.bytes.Size() == rewritten.bytes.Size() &&
        platform::MemoryEquals(again.bytes.Data(), rewritten.bytes.Data(), rewritten.bytes.Size()));
    LevelBodyEncodeResult plain(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, plain));
    LevelBodyEncodeResult empty(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, empty, WorldBodyRewrite{}));
    CHECK(empty.bytes.Size() == plain.bytes.Size() &&
          platform::MemoryEquals(empty.bytes.Data(), plain.bytes.Data(), plain.bytes.Size()));

    // 다시 읽은 값: Mesh·Arm은 사본 id, Leg는 그대로, 경로는 모두 그대로다.
    ObjectRegistry target(fixture.allocator, fixture.types, {0x4c4245ull, 3});
    {
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        auto stage = BeginLevelBody(fixture.allocator, target, fixture.types, target.OwnerAccess(),
                                    rewritten.bytes.View(),
                                    WorldBodyTables{rewritten.description.types.View(),
                                                    rewritten.description.subobjects.View()},
                                    options);
        REQUIRE(stage);
        REQUIRE(ValidateWorldBody(*stage.Value()));
        ConstructionContext transaction(target, target.OwnerAccess());
        auto root = CommitLevelBody(*stage.Value(), transaction, {});
        REQUIRE(root);
        auto loaded = target.Resolve<Level>(target.OwnerAccess(), root.Value().Handle());
        REQUIRE(loaded);
        const Span<const ObjectHandle> actors = loaded.Value().Get().Value()->Actors();
        REQUIRE(actors.Size() == SoftActors);
        usize mesh = 0;
        usize arm = 0;
        usize leg = 0;
        for (const ObjectHandle actor : actors) {
            auto value = target.Resolve<SaveActor>(target.OwnerAccess(), actor);
            REQUIRE(value);
            const SoftObjectRef<>& soft = value.Value().Get().Value()->asset;
            mesh += soft.asset == MeshCopy && soft.objectPath.View() == "Body" ? 1 : 0;
            arm += soft.asset == ArmCopy && soft.objectPath.View() == "Arm" ? 1 : 0;
            leg += soft.asset == LegAsset && soft.objectPath.View() == "Leg" ? 1 : 0;
        }

        CHECK(mesh == 1);
        CHECK(arm == 1);
        CHECK(leg == 1);
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 끌어 놓기의 미리보기 Actor는 본문을 바꾸지 않는다(RocksStrata 42.10절 6). 미리보기를 가리키는
// SoftEntityId는 이 레벨의 것이 아니다.
TEST(LevelBody_EncodeIgnoresEditorPreviewActor) {
    EncodeWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Previewed");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto kept = world.SpawnActorDeferred<SaveActor>(params);
    REQUIRE(kept);
    const auto encode = [&](LevelBodyEncodeResult& out) noexcept {
        return EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                               level.Value(), LevelSaveConfig::Editor, out);
    };
    LevelBodyEncodeResult before(fixture.allocator);
    REQUIRE(encode(before));

    params.editorPreview = true;
    auto shown = world.SpawnActorDeferred<SaveActor>(params);
    REQUIRE(shown);
    LevelBodyEncodeResult during(fixture.allocator);
    REQUIRE(encode(during));
    // 편집 레벨의 WorldSettings와 kept다.
    CHECK(before.actorCount == 2 && during.actorCount == 2);
    CHECK(during.bytes.Size() == before.bytes.Size() &&
          platform::MemoryEquals(during.bytes.Data(), before.bytes.Data(), before.bytes.Size()));

    const Guid shownId = world.GetEntityId(shown.Value());
    REQUIRE(world.With<SaveActor>(
        kept.Value(), [&](SaveActor& actor) noexcept { actor.target.entity = shownId; }));
    LevelBodyEncodeResult linked(fixture.allocator);
    REQUIRE(encode(linked));
    REQUIRE(linked.crossLevelEntities.Size() == 1);
    CHECK(linked.crossLevelEntities[0] == shownId);
    REQUIRE(world.Shutdown());
}
#endif

// 편입(3.3절 5단계 — AdoptLevelBody): 원본 World에서 인코딩한 본문을 다른 World registry로 해석해
// 생성 허가 문맥으로 Commit하고 편입한다(Actor 둘). 같은 본문을 인스턴스 Guid 없이 다시 편입하면
// 같은 Entity ID라 AlreadyExists, 인스턴스 Guid를 주면 된다. 초기화 전 World는 허가 발급이
// InvalidArgument다. 편입 전 콜백(RocksStrata 40.8절 5)은 허가·Commit이 실패하면 불리지 않고,
// 편입(AdoptLevel) 실패 전에는 불린다.
TEST(LevelBody_AdoptIntoWorld) {
    EncodeWorld source;
    REQUIRE(source.registered && source.world.Get() != nullptr);
    REQUIRE(source.world->Initialize());
    auto level = source.world->CreateLevel("Source");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    REQUIRE(source.world->SpawnActorDeferred<SaveActor>(params));
    REQUIRE(source.world->SpawnActorDeferred<SaveActor>(params));
    LevelBodyEncodeResult body(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, source.world->Objects(), source.types,
                            source.world->Access(), level.Value(), LevelSaveConfig::Editor, body));
    const WorldBodyTables tables{body.description.types.View(), body.description.subobjects.View()};
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;

    WorldDesc desc;
    desc.name = "LevelBodyAdopt";
    desc.context = {0x4c4241ull, 1};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(source.allocator, source.allocator, source.types, desc);
    REQUIRE(made);
    World& target = *made.Value();
    auto begin = [&]() noexcept {
        auto stage = BeginLevelBody(source.allocator, target.Objects(), source.types,
                                    target.Access(), body.bytes.View(), tables, options);
        CHECK(stage && ValidateWorldBody(*stage.Value()));
        return stage;
    };
    // 편입 전 콜백(40.8절 5): 허가·Commit이 실패하면 부르지 않고, 성공하면 편입 전에 한 번
    // 부른다(쿠킹 본문 검사 CookedLoad는 지금 늘 성공이다 — LD5는 LevelScript 단계).
    LoadedProbe probe;
    probe.world = &target;
    const LevelBodyLoaded loaded{&RecordLoaded, &probe};
    {
        auto stage = begin();
        REQUIRE(stage);
        CHECK(AdoptLevelBody(source.allocator, target, *stage.Value(), {}, {}, loaded).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(probe.calls == 0);
    }

    REQUIRE(target.Initialize());
    // Commit 실패(Validate 전 stage — InvalidArgument).
    {
        auto stage = BeginLevelBody(source.allocator, target.Objects(), source.types,
                                    target.Access(), body.bytes.View(), tables, options);
        REQUIRE(stage);
        CHECK(AdoptLevelBody(source.allocator, target, *stage.Value(), {}, {}, loaded).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(probe.calls == 0);
    }

    {
        auto stage = begin();
        REQUIRE(stage);
        auto adopted = AdoptLevelBody(source.allocator, target, *stage.Value(), {}, {}, loaded);
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == 2 && adopted.Value().failedActors == 0 &&
              target.HasLevel(adopted.Value().level));
        CHECK(probe.calls == 1 && probe.level == adopted.Value().level);
        CHECK(!probe.adoptedAtCall && !probe.inWorldAtCall);
    }

    // 편입이 AlreadyExists로 실패해도 콜백은 그 전에 불렸다(Commit·검사 뒤 — 편입 전).
    {
        auto stage = begin();
        REQUIRE(stage);
        CHECK(AdoptLevelBody(source.allocator, target, *stage.Value(), {}, {}, loaded).Error() ==
              ErrorCode::AlreadyExists);
        CHECK(probe.calls == 2 && !probe.inWorldAtCall);
    }

    {
        auto stage = begin();
        REQUIRE(stage);
        auto instanced = AdoptLevelBody(source.allocator, target, *stage.Value(),
                                        LevelAdoptOptions{Guid{0x1a57a2ce, 0x2}, AssetId{}, {}});
        REQUIRE(instanced);
        CHECK(instanced.Value().actors == 2);
    }

    REQUIRE(target.Shutdown());
    made.Value().Reset();
    REQUIRE(source.world->Shutdown());
}

// Level의 Actor 배열 상한은 본문 객체 한도 이상이다(02-PackageFormat 2.6절 — 리플렉션 기본 배열
// 상한 65,536이면 그보다 많은 Actor의 Level을 저장할 수 없다).
TEST(LevelBody_LevelActorArrayCoversObjectLimit) {
    EncodeWorld fixture;
    REQUIRE(fixture.registered);
    auto lease = fixture.types.Acquire(GeneratedType<Level>::Id());
    REQUIRE(lease);
    bool found = false;
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        const StringView name(field.name.Data(), field.name.Size());
        if (name == "actors_") {
            found = true;
            CHECK(field.maxElements >= MaxLevelObjects);
        }
    }

    CHECK(found);
}

namespace {

// 본문 인코딩 Text id 바꾸기를 기록하는 호출자 hook이다: 부른 수를 세고 copy에서 파생한 id를
// 돌려준다(rewrite.textCopy와 같은 값 — 결과 byte를 견준다). chosen이 있으면 그 id만 바꾼다
// (rewrite.textIds와 같은 값).
class RecordTextIds final : public FieldCodecHooks {
public:
    RecordTextIds(AssetId copy, Span<const Guid> chosen) noexcept : copy_(copy), chosen_(chosen) {
    }

    Result<Guid> SubstituteTextId(Guid id) noexcept override {
        ++calls;
        return Result<Guid>::Success(DeriveChosenTextId(copy_, chosen_, id));
    }

    usize calls = 0;

private:
    AssetId copy_;
    Span<const Guid> chosen_;
};

// level 하나를 root로 Editor 구성 본문을 인코딩한다.
bool EncodeLevelRoot(EncodeWorld& fixture, ObjectHandle level, WorldBodyRewrite rewrite,
                     FieldCodecHooks* hooks, WorldBodyEncodeResult& out) noexcept {
    WorldBodyEncodeOptions options;
    options.limits = MakeLevelGraphLimits();
    options.rewrite = rewrite;
    options.hooks = hooks;
    const ObjectHandle roots[] = {level};
    return EncodeWorldBody(fixture.allocator, fixture.world->Objects(), fixture.types,
                           fixture.world->Access(), roots, options, out)
        .IsOk();
}

bool SameBytes(const WorldBodyEncodeResult& left, const WorldBodyEncodeResult& right) noexcept {
    return left.bytes.Size() == right.bytes.Size() &&
           platform::MemoryEquals(left.bytes.Data(), right.bytes.Data(), left.bytes.Size());
}

} // namespace

// 본문 인코딩의 에셋 문구 바꾸기(LevelPackage 4.2절 LZ5c2a2 — WorldBodyRewrite::textCopy):
// textCopy가 없으면 호출자 hook이 Localized 값마다(저장한 title·lines 원소 — Invariant와 클래스
// 기본값 그대로인 classTitle은 아니다) 불리고, 있으면 호출자 hook을 부르지 않고 같은
// DeriveDuplicatedTextId 값으로 쓴다(두 byte가 같다). hook도 textCopy도 없으면 바꾸지 않는다(다른
// byte). 객체 값은 그대로다.
TEST(WorldBody_TextCopyRewrite) {
    constexpr AssetId Copy{Guid{0x0c0b1e000000cc01ull, 0x21}};
    constexpr TextId Title{0x7e59, 1};
    constexpr TextId Line{0x7e59, 2};
    constexpr uint64 Revision = 3;
    EncodeWorld fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Texts");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto actor = world.SpawnActorDeferred<DuplicateTextActor>(params);
    REQUIRE(actor);
    REQUIRE(world.With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
        auto title = Text::Localized(Title, Revision, "Title");
        auto line = Text::Localized(Line, Revision, "Line");
        if (!title || !line) {
            return false;
        }

        value.title = Move(title.Value());
        return value.lines.TryPushBack(Move(line.Value())).IsOk() &&
               value.lines.TryPushBack(Text::FromValue("fixed")).IsOk();
    }));

    RecordTextIds recorded(Copy, {});
    WorldBodyEncodeResult viaHook(fixture.allocator);
    REQUIRE(EncodeLevelRoot(fixture, level.Value(), WorldBodyRewrite{}, &recorded, viaHook));
    CHECK(recorded.calls == 2);

    RecordTextIds unused(Copy, {});
    WorldBodyEncodeResult viaCopy(fixture.allocator);
    REQUIRE(EncodeLevelRoot(fixture, level.Value(), WorldBodyRewrite{{}, Copy}, &unused, viaCopy));
    CHECK(unused.calls == 0);
    CHECK(SameBytes(viaHook, viaCopy));

    WorldBodyEncodeResult plain(fixture.allocator);
    REQUIRE(EncodeLevelRoot(fixture, level.Value(), WorldBodyRewrite{}, nullptr, plain));
    CHECK(plain.bytes.Size() == viaCopy.bytes.Size() && !SameBytes(plain, viaCopy));

    // EncodeLevelBody도 같은 rewrite를 넘긴다.
    LevelBodyEncodeResult levelCopy(fixture.allocator);
    REQUIRE(EncodeLevelBody(fixture.allocator, world.Objects(), fixture.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, levelCopy,
                            WorldBodyRewrite{{}, Copy}));
    CHECK(
        levelCopy.bytes.Size() == viaCopy.bytes.Size() &&
        platform::MemoryEquals(levelCopy.bytes.Data(), viaCopy.bytes.Data(), viaCopy.bytes.Size()));

    // 객체 값은 그대로다(인코딩만 바뀐다).
    CHECK(world.With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
        TextPersistentView view;
        return value.title.TryGetPersistentForm(view) && view.id == Title;
    }));
}

// 고른 id 목록(WorldBodyRewrite::textIds — Localization 7.3절 LZ5c3e2b1, 제자리 재발급): textCopy와
// 함께 주면 목록의 id만 바꾼다(같은 일을 하는 호출자 hook과 byte가 같고, 모든 id를 바꾼 복제와
// 다르다). textCopy 없이 주거나 목록 꼴이 아니면 InvalidArgument다.
TEST(WorldBody_ChosenTextIdsRewrite) {
    constexpr AssetId Self{Guid{0x0c0b1e000000cc02ull, 0x22}};
    constexpr TextId Title{0x7e5a, 1};
    constexpr TextId Line{0x7e5a, 2};
    constexpr uint64 Revision = 3;
    EncodeWorld fixture;
    REQUIRE(fixture.registered && fixture.world.Get() != nullptr);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Chosen");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto actor = world.SpawnActorDeferred<DuplicateTextActor>(params);
    REQUIRE(actor);
    REQUIRE(world.With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
        auto title = Text::Localized(Title, Revision, "Title");
        auto line = Text::Localized(Line, Revision, "Line");
        if (!title || !line) {
            return false;
        }

        value.title = Move(title.Value());
        return value.lines.TryPushBack(Move(line.Value())).IsOk();
    }));

    const Guid chosen[] = {Title};
    RecordTextIds recorded(Self, Span<const Guid>(chosen));
    WorldBodyEncodeResult viaHook(fixture.allocator);
    REQUIRE(EncodeLevelRoot(fixture, level.Value(), WorldBodyRewrite{}, &recorded, viaHook));
    CHECK(recorded.calls == 2);

    RecordTextIds unused(Self, {});
    WorldBodyEncodeResult viaList(fixture.allocator);
    REQUIRE(EncodeLevelRoot(fixture, level.Value(),
                            WorldBodyRewrite{{}, Self, Span<const Guid>(chosen)}, &unused,
                            viaList));
    CHECK(unused.calls == 0);
    CHECK(SameBytes(viaHook, viaList));

    WorldBodyEncodeResult all(fixture.allocator);
    REQUIRE(EncodeLevelRoot(fixture, level.Value(), WorldBodyRewrite{{}, Self}, nullptr, all));
    CHECK(!SameBytes(all, viaList));

    WorldBodyEncodeOptions options;
    options.limits = MakeLevelGraphLimits();
    const ObjectHandle roots[] = {level.Value()};
    WorldBodyEncodeResult rejected(fixture.allocator);
    options.rewrite = WorldBodyRewrite{{}, AssetId{}, Span<const Guid>(chosen)};
    CHECK(EncodeWorldBody(fixture.allocator, world.Objects(), fixture.types, world.Access(), roots,
                          options, rejected)
              .Error() == ErrorCode::InvalidArgument);
    const Guid unsorted[] = {Line, Title};
    options.rewrite = WorldBodyRewrite{{}, Self, Span<const Guid>(unsorted)};
    CHECK(EncodeWorldBody(fixture.allocator, world.Objects(), fixture.types, world.Access(), roots,
                          options, rejected)
              .Error() == ErrorCode::InvalidArgument);
}

namespace {

// 옮긴 Level 저장 시험의 편입 대상이다: 원본 본문을 새 World에 같은 인스턴스
// Guid·levelTransform으로 편입한다(본문의 Actor root는 (100, 0, 0), 자식은 부모 기준 (0, 50, 0)).
struct MovedTarget {
    UniquePtr<World> world;
    ObjectHandle level;
};

constexpr Guid MovedInstance{0x1a57a2ce00000000ull, 0x42};

bool AdoptMoved(EncodeWorld& source, const LevelBodyEncodeResult& body,
                const Transform& levelTransform, MovedTarget& out) noexcept {
    WorldDesc desc;
    desc.name = "LevelBodyMoved";
    desc.context = {0x4c424dull, 1};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(source.allocator, source.allocator, source.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return false;
    }

    out.world = Move(made.Value());
    World& target = *out.world;
    const WorldBodyTables tables{body.description.types.View(), body.description.subobjects.View()};
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    auto stage = BeginLevelBody(source.allocator, target.Objects(), source.types, target.Access(),
                                body.bytes.View(), tables, options);
    if (!stage || !ValidateWorldBody(*stage.Value())) {
        return false;
    }

    LevelAdoptOptions adopt;
    adopt.levelInstanceGuid = MovedInstance;
    adopt.levelTransform = levelTransform;
    auto adopted = AdoptLevelBody(source.allocator, target, *stage.Value(), Move(adopt));
    if (!adopted) {
        return false;
    }

    out.level = adopted.Value().level;
    return true;
}

// level 첫 Actor의 root와 그 자식이다.
bool MovedComponents(World& world, ObjectHandle level, ObjectHandle& root,
                     ObjectHandle& child) noexcept {
    ObjectHandle actor;
    (void)world.With<Level>(level, [&](Level& value) noexcept {
        if (!value.Actors().IsEmpty()) {
            actor = value.Actors()[0];
        }
    });
    auto found = world.With<Actor>(actor, [&](Actor& value) noexcept {
        root = value.RootComponent();
        for (const ObjectHandle component : value.Components()) {
            if (component != root) {
                child = component;
            }
        }
    });
    return found && !root.IsNull() && !child.IsNull();
}

Transform MovedRelative(World& world, ObjectHandle component) noexcept {
    Transform out;
    (void)world.With<SceneComponent>(
        component, [&](SceneComponent& value) noexcept { out = value.RelativeTransform(); });
    return out;
}

// 회전 왕복 허용 오차다(cm·비율 — 정확한 역이라 double 반올림만 남는다).
constexpr double RoundTripTolerance = 1.0e-9;

bool NearLevelVector(const Vec3d& value, double x, double y, double z) noexcept {
    return fabs(value.x - x) <= RoundTripTolerance && fabs(value.y - y) <= RoundTripTolerance &&
           fabs(value.z - z) <= RoundTripTolerance;
}

bool SameMovedTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation.x == right.translation.x && left.translation.y == right.translation.y &&
           left.translation.z == right.translation.z && left.rotation.x == right.rotation.x &&
           left.rotation.y == right.rotation.y && left.rotation.z == right.rotation.z &&
           left.rotation.w == right.rotation.w && left.scale.x == right.scale.x &&
           left.scale.y == right.scale.y && left.scale.z == right.scale.z;
}

} // namespace

// Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 T5: 옮긴 Level을 EncodeLevelBody로 쓰면
// Scene Component 상대 Transform이 레벨 좌표로 쓰인다 — 정수 이동만 있는 Transform으로 편입한
// Level의 본문이 항등으로 편입한 같은 본문과 byte까지 같다. 인코딩 뒤 상대 값은 World 좌표로
// 되돌아와 있다. 회전이 있는 Transform도 인코딩 뒤 값이 정확히 되돌아온다.
TEST(LevelTransform_SaveWritesLevelCoordinates) {
    EncodeWorld source;
    REQUIRE(source.registered && source.world.Get() != nullptr);
    World& world = *source.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Moved");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto holder = world.SpawnActor<Actor>(params);
    REQUIRE(holder);
    auto parent = world.AddComponent<SceneComponent>(holder.Value());
    auto child = world.AddComponent<SceneComponent>(holder.Value());
    REQUIRE(parent && child);
    REQUIRE(world.With<Actor>(holder.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(parent.Value());
    }));
    REQUIRE(world.With<SceneComponent>(parent.Value(), [](SceneComponent& c) noexcept {
        return c.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
    }));
    REQUIRE(world.With<SceneComponent>(child.Value(), [&](SceneComponent& c) noexcept {
        if (auto attached = c.AttachTo(parent.Value()); !attached) {
            return attached;
        }

        return c.SetRelativeLocation(Vec3d(0.0, 50.0, 0.0));
    }));
    LevelBodyEncodeResult body(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, world.Objects(), source.types, world.Access(),
                            level.Value(), LevelSaveConfig::Editor, body));

    // 항등 편입 본문(같은 인스턴스 Guid — 파생 Entity ID가 같다).
    MovedTarget plain;
    REQUIRE(AdoptMoved(source, body, Transform{}, plain));
    LevelBodyEncodeResult plainBody(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, plain.world->Objects(), source.types,
                            plain.world->Access(), plain.level, LevelSaveConfig::Editor,
                            plainBody));

    // 정수 이동만 있는 Transform으로 편입하면 root가 옮겨지고, 쓴 본문은 항등 본문과 같다.
    Transform shift;
    shift.translation = Vec3d(1000.0, -200.0, 30.0);
    MovedTarget moved;
    REQUIRE(AdoptMoved(source, body, shift, moved));
    ObjectHandle movedRoot;
    ObjectHandle movedChild;
    REQUIRE(MovedComponents(*moved.world, moved.level, movedRoot, movedChild));
    const Transform rootBefore = MovedRelative(*moved.world, movedRoot);
    CHECK(rootBefore.translation.x == 1100.0 && rootBefore.translation.y == -200.0 &&
          rootBefore.translation.z == 30.0);
    LevelBodyEncodeResult movedBody(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, moved.world->Objects(), source.types,
                            moved.world->Access(), moved.level, LevelSaveConfig::Editor,
                            movedBody));
    CHECK(movedBody.bytes.Size() == plainBody.bytes.Size() &&
          platform::MemoryEquals(movedBody.bytes.Data(), plainBody.bytes.Data(),
                                 plainBody.bytes.Size()));
    CHECK(SameMovedTransform(MovedRelative(*moved.world, movedRoot), rootBefore));
    CHECK(MovedRelative(*moved.world, movedChild).translation.y == 50.0);

    // 회전이 있는 Transform: 인코딩은 성공하고 값은 정확히 되돌아온다.
    Transform turn;
    turn.translation = Vec3d(10.0, 20.0, 0.0);
    turn.rotation = Quatd(0.0, 0.0, 0.70710678118654752440, 0.70710678118654752440);
    turn.scale = Vec3d(1.0, 2.0, 3.0);
    MovedTarget turned;
    REQUIRE(AdoptMoved(source, body, turn, turned));
    ObjectHandle turnedRoot;
    ObjectHandle turnedChild;
    REQUIRE(MovedComponents(*turned.world, turned.level, turnedRoot, turnedChild));
    const Transform turnedBefore = MovedRelative(*turned.world, turnedRoot);
    LevelBodyEncodeResult turnedBody(source.allocator);
    REQUIRE(EncodeLevelBody(source.allocator, turned.world->Objects(), source.types,
                            turned.world->Access(), turned.level, LevelSaveConfig::Editor,
                            turnedBody));
    // 회전 왕복은 부동소수점 오차를 지녀 byte가 다를 수 있다(16.42.2절 T5). 쓴 본문을 항등으로
    // 다시 읽으면 레벨 좌표(root (100, 0, 0)·자식 (0, 50, 0))가 오차 안에서 돌아오고, 편입 World의
    // 값은 그대로다.
    CHECK(SameMovedTransform(MovedRelative(*turned.world, turnedRoot), turnedBefore));
    MovedTarget reread;
    REQUIRE(AdoptMoved(source, turnedBody, Transform{}, reread));
    ObjectHandle rereadRoot;
    ObjectHandle rereadChild;
    REQUIRE(MovedComponents(*reread.world, reread.level, rereadRoot, rereadChild));
    const Transform rereadRootValue = MovedRelative(*reread.world, rereadRoot);
    CHECK(NearLevelVector(rereadRootValue.translation, 100.0, 0.0, 0.0));
    CHECK(rereadRootValue.rotation.Equals(Quatd::Identity(), RoundTripTolerance));
    CHECK(NearLevelVector(rereadRootValue.scale, 1.0, 1.0, 1.0));
    CHECK(NearLevelVector(MovedRelative(*reread.world, rereadChild).translation, 0.0, 50.0, 0.0));

    for (MovedTarget* target : {&plain, &moved, &turned, &reread}) {
        REQUIRE(target->world->Shutdown());
        target->world.Reset();
    }

    REQUIRE(world.Shutdown());
}

} // namespace level_body_encode_tests_file
