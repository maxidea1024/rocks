#include "SaveGameTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/NativeClass.h>
#include <SaveGame/SaveData.generated.h>
#include <SaveGame/SaveDataContent.h>
#include <SaveGameTestFixtures/HeroSave.generated.h>
#include <SaveGameTestFixtures/OtherSave.generated.h>
#include <SaveGameTestFixtures/PlainObject.generated.h>
#include <SaveGameTestFixtures/SaveGameTestFixtures.module.generated.h>
#include <SaveGameTestFixtures/SaveStats.generated.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace save_data_content_tests_file {

using namespace rocks::savegametest;
using save_game_fixture::HeroSave;
using save_game_fixture::OtherSave;
using save_game_fixture::PlainObject;
using save_game_fixture::SaveMode;
using save_game_fixture::SaveStats;

// 저장 객체와 내용 byte 사이의 변환 시험이다(Docs/Design/SaveGame.ko.md 5절).

constexpr Guid SaveRegistrySeed{0x53415645, 1};

// 타입 등록과 Registry 하나다.
struct SaveScene {
    explicit SaveScene(Allocator& allocator) noexcept
        : types(allocator), modules(types, allocator),
          ready(static_cast<bool>(generated::SaveGameTestFixtures::RegisterModuleTypes(modules))),
          objects(allocator, types, SaveRegistrySeed) {
    }

    template <class T>
    RootRef<T> Make(ObjectHandle outer = {}, StringView name = {}) noexcept {
        auto made = objects.NewObject<T>(objects.OwnerAccess(), ObjectTypeIdOf<T>(), outer, name);
        return made ? Move(made.Value()) : RootRef<T>();
    }

    // 게임 스레드에서 바로 읽고 쓰는 주소다. root가 살아 있는 동안만 쓴다.
    template <class T>
    T* Get(const RootRef<T>& root) noexcept {
        auto borrowed = objects.Resolve<T>(objects.OwnerAccess(), root.Handle());
        if (!borrowed) {
            return nullptr;
        }

        auto object = borrowed.Value().Get();
        return object ? object.Value() : nullptr;
    }

    HeroSave* GetHero(const RootRef<SaveData>& root) noexcept {
        auto borrowed = objects.Resolve<HeroSave>(objects.OwnerAccess(), root.Handle());
        if (!borrowed) {
            return nullptr;
        }

        auto object = borrowed.Value().Get();
        return object ? object.Value() : nullptr;
    }

    TypeRegistry types;
    ModuleRegistration modules;
    bool ready;
    ObjectRegistry objects;
};

// T의 필드 ID다.
template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

Guid HeroField(StringView name) noexcept {
    return FieldOf<HeroSave>(name);
}

// Record 하나를 담은 내용을 만든다(노드 하나, 노드 표 없음).
bool WrapRecord(Array<uint8>& out, RecordBuilder& record) noexcept {
    auto bytes = record.Build();
    ArchiveWriter writer(out.GetAllocator());
    const uint8 magic[] = {'R', 'O', 'C', 'K', 'S', 'G', 'R', 'F'};
    if (!bytes || !writer.WriteRaw(magic) || !writer.WriteU32(3) || !writer.WriteU32(0) ||
        !writer.WriteU32(1) || !writer.WriteU32(0) || !writer.WriteBytes(bytes.Value().View())) {
        return false;
    }

    out = writer.TakeBytes();
    return true;
}

// 필드 하나를 담은 HeroSave 내용을 만든다.
bool MakeContent(Array<uint8>& out, Guid field, WireType wire, Span<const uint8> payload,
                 uint32 extraUnknown = 0) noexcept {
    Allocator& allocator = out.GetAllocator();
    RecordBuilder record(allocator, ObjectTypeIdOf<HeroSave>(),
                         GeneratedType<HeroSave>::Schema().version);
    if (!record.AddField(field, wire, payload)) {
        return false;
    }

    for (uint32 index = 0; index < extraUnknown; ++index) {
        if (!record.AddField(Guid{0x5ea1, index + 1}, wire, payload)) {
            return false;
        }
    }

    return WrapRecord(out, record);
}

SaveDescription HeroDescription() noexcept {
    SaveDescription description = MakeDescription(2);
    description.classId = ObjectTypeIdOf<HeroSave>();
    return description;
}

TEST(SaveGame_ContentRoundTrip) {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    REQUIRE(content.TryPushBack(uint8{1}));
    SaveDescription description = MakeDescription(99);
    {
        SaveScene scene(allocator);
        REQUIRE(scene.ready);
        // Outer와 이름은 저장되지 않는다. 다른 World에서 읽을 수 있다.
        RootRef<PlainObject> owner = scene.Make<PlainObject>();
        RootRef<HeroSave> save = scene.Make<HeroSave>(owner.Handle(), "Hero");
        HeroSave* hero = scene.Get(save);
        REQUIRE(hero != nullptr);
        hero->coins = 120;
        REQUIRE(hero->title.TryAssign("Knight"));
        REQUIRE(hero->chests.TryPushBack(4u));
        REQUIRE(hero->chests.TryPushBack(9u));
        hero->mode = SaveMode::Hard;
        hero->scratch = 1000;
        REQUIRE(EncodeSaveData(scene.objects, scene.objects.OwnerAccess(), save.Handle(), content,
                               description));
        CHECK(description.kind == SaveContentKind::Object);
        CHECK(description.classId == ObjectTypeIdOf<HeroSave>());
        CHECK(description.dataVersion == 3);
        CHECK(description.savedAt.Ticks() == MakeDescription().savedAt.Ticks());

        // 저장한 뒤에 고친 값은 내용에 들어가지 않는다.
        hero->coins = 1;
        CHECK(hero->loads == 0);
    }

    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    SaveDataIssues issues(allocator);
    description.dataVersion = 2;
    auto loaded = DecodeSaveData(scene.objects, scene.objects.OwnerAccess(), description,
                                 content.View(), {}, allocator, &issues);
    REQUIRE(loaded);
    HeroSave* hero = scene.GetHero(loaded.Value());
    REQUIRE(hero != nullptr);
    CHECK(hero->coins == 120);
    CHECK(hero->title.View() == "Knight");
    REQUIRE(hero->chests.Size() == 2);
    CHECK(hero->chests[0] == 4 && hero->chests[1] == 9);
    CHECK(hero->mode == SaveMode::Hard);
    // Transient 필드는 저장하지 않는다.
    CHECK(hero->scratch == 7);
    CHECK(hero->loads == 1);
    CHECK(hero->loadedVersion == 2);
    CHECK(hero->coinsWhenLoaded == 120);
    CHECK(issues.total == 0);
    CHECK(issues.items.IsEmpty());
    CHECK(scene.objects.GetOuter(scene.objects.OwnerAccess(), loaded.Value().Handle()).Value() ==
          ObjectHandle{});
}

// World 상태는 맵마다 하나다. 배열 길이 상한보다 큰 상태도 내용을 거쳐 그대로 돌아온다.
TEST(SaveGame_WorldStatesRoundTrip) {
    constexpr Guid firstMap{0x4d4150ull, 1};
    constexpr Guid secondMap{0x4d4150ull, 2};
    constexpr usize largeBytes = usize{5} * MaxArrayElements + 3;
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    RootRef<HeroSave> save = scene.Make<HeroSave>();
    HeroSave* hero = scene.Get(save);
    REQUIRE(hero != nullptr);
    Array<uint8> large(allocator);
    REQUIRE(large.TryResize(largeBytes));
    for (usize index = 0; index < largeBytes; ++index) {
        large[index] = static_cast<uint8>(index * 31 >> 3);
    }

    const uint8 small[] = {1, 2, 3};
    CHECK(hero->SetWorldState(firstMap, {}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(hero->SetWorldState(firstMap, small));
    REQUIRE(hero->SetWorldState(secondMap, small));
    // 바꾸면 옛 상태는 남지 않는다.
    REQUIRE(hero->SetWorldState(firstMap, large.View()));

    Array<uint8> content(allocator);
    SaveDescription description;
    REQUIRE(EncodeSaveData(scene.objects, scene.objects.OwnerAccess(), save.Handle(), content,
                           description));
    auto loaded = DecodeSaveData(scene.objects, scene.objects.OwnerAccess(), description,
                                 content.View(), {}, allocator, nullptr);
    REQUIRE(loaded);
    HeroSave* copy = scene.GetHero(loaded.Value());
    REQUIRE(copy != nullptr);
    Array<Guid> maps(allocator);
    REQUIRE(copy->ListWorldStates(maps));
    REQUIRE(maps.Size() == 2);
    CHECK(maps.Contains(firstMap) && maps.Contains(secondMap));
    Array<uint8> state(allocator);
    REQUIRE(copy->ReadWorldState(firstMap, state));
    CHECK(SameBytes(state.View(), large.View()));
    REQUIRE(copy->ReadWorldState(secondMap, state));
    CHECK(SameBytes(state.View(), small));

    CHECK(copy->RemoveWorldState(firstMap));
    CHECK(!copy->RemoveWorldState(firstMap));
    CHECK(copy->ReadWorldState(firstMap, state).Error() == ErrorCode::NotFound);
    CHECK(state.IsEmpty());
}

TEST(SaveGame_ContentLoadsUnderOuter) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    RootRef<HeroSave> save = scene.Make<HeroSave>();
    Array<uint8> content(allocator);
    SaveDescription description;
    REQUIRE(EncodeSaveData(scene.objects, scene.objects.OwnerAccess(), save.Handle(), content,
                           description));
    RootRef<PlainObject> owner = scene.Make<PlainObject>();
    SaveDataLoadOptions options;
    options.outer = owner.Handle();
    auto loaded = DecodeSaveData(scene.objects, scene.objects.OwnerAccess(), description,
                                 content.View(), options, allocator, nullptr);
    REQUIRE(loaded);
    CHECK(scene.objects.GetOuter(scene.objects.OwnerAccess(), loaded.Value().Handle()).Value() ==
          owner.Handle());

    // 사라진 Outer.
    const ObjectHandle gone = owner.Handle();
    loaded.Value().Reset();
    owner.Reset();
    REQUIRE(scene.objects.Collect(scene.objects.OwnerAccess()));
    options.outer = gone;
    auto stale = DecodeSaveData(scene.objects, scene.objects.OwnerAccess(), description,
                                content.View(), options, allocator, nullptr);
    REQUIRE(!stale);
    CHECK(stale.Error() == ErrorCode::StaleHandle);
}

TEST(SaveGame_ContentRejectsObjectReferences) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    const ObjectAccessContext& access = scene.objects.OwnerAccess();
    RootRef<PlainObject> other = scene.Make<PlainObject>();
    RootRef<HeroSave> save = scene.Make<HeroSave>();
    HeroSave* hero = scene.Get(save);
    REQUIRE(hero != nullptr);

    // 약한 참조는 null로 저장된다.
    hero->target = WeakObjectRef<Object>(other.Handle());
    Array<uint8> content(allocator);
    SaveDescription description;
    REQUIRE(EncodeSaveData(scene.objects, access, save.Handle(), content, description));
    auto loaded =
        DecodeSaveData(scene.objects, access, description, content.View(), {}, allocator, nullptr);
    REQUIRE(loaded);
    CHECK(scene.GetHero(loaded.Value())->target.Handle() == ObjectHandle{});

    // 강한 참조는 저장할 수 없다.
    REQUIRE(scene.objects.SetReference(access, save.Handle(), hero->friendObject, other.Handle()));
    const auto rejected =
        EncodeSaveData(scene.objects, access, save.Handle(), content, description);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(content.IsEmpty());

    // 저장 객체가 아닌 것과 사라진 것.
    const auto plain = EncodeSaveData(scene.objects, access, other.Handle(), content, description);
    REQUIRE(!plain);
    CHECK(plain.Error() == ErrorCode::TypeMismatch);
    CHECK(!EncodeSaveData(scene.objects, access, ObjectHandle{}, content, description));
}

TEST(SaveGame_ContentChecksClass) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    const ObjectAccessContext& access = scene.objects.OwnerAccess();
    RootRef<HeroSave> save = scene.Make<HeroSave>();
    Array<uint8> content(allocator);
    SaveDescription description;
    REQUIRE(EncodeSaveData(scene.objects, access, save.Handle(), content, description));

    auto error = [&](const SaveDescription& header, TypeId expected) noexcept {
        SaveDataLoadOptions options;
        options.expectedType = expected;
        const auto loaded = DecodeSaveData(scene.objects, access, header, content.View(), options,
                                           allocator, nullptr);
        return loaded ? ErrorCode::None : loaded.Error();
    };
    CHECK(error(description, ObjectTypeIdOf<HeroSave>()) == ErrorCode::None);
    CHECK(error(description, ObjectTypeIdOf<SaveData>()) == ErrorCode::None);
    CHECK(error(description, ObjectTypeIdOf<OtherSave>()) == ErrorCode::TypeMismatch);

    SaveDescription world = description;
    world.kind = SaveContentKind::WorldState;
    CHECK(error(world, {}) == ErrorCode::TypeMismatch);
    SaveDescription unknown = description;
    unknown.classId = Guid{0xdead, 0xbeef};
    // "저장이 없음"(NotFound)과 달라야 한다. 그래야 게임이 새 저장으로 덮지 않는다.
    CHECK(error(unknown, {}) == ErrorCode::DependencyFailed);
    // 추상 클래스는 만들 수 없다.
    SaveDescription abstractClass = description;
    abstractClass.classId = ObjectTypeIdOf<SaveData>();
    CHECK(error(abstractClass, {}) != ErrorCode::None);
    SaveDescription plain = description;
    plain.classId = ObjectTypeIdOf<PlainObject>();
    CHECK(error(plain, {}) == ErrorCode::TypeMismatch);
    // 헤더와 내용의 클래스가 다르다.
    SaveDescription other = description;
    other.classId = ObjectTypeIdOf<OtherSave>();
    CHECK(error(other, {}) == ErrorCode::CorruptData);
    CHECK(scene.objects.Stats().reservedObjects == 0);
}

// 5절 표: 더한 필드, 지운 필드, 바꾼 형, 없어진 enum 값.
TEST(SaveGame_ContentSurvivesClassChanges) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    const ObjectAccessContext& access = scene.objects.OwnerAccess();
    ArchiveWriter number(allocator);
    REQUIRE(number.WriteU32(77));
    ArchiveWriter mode(allocator);
    REQUIRE(mode.WriteI64(9));

    struct Change {
        Guid field;
        WireType wire;
        Span<const uint8> payload;
        FieldDiagnosticKind kind;
        bool reported;
        uint32 coins;
    };

    const Change changes[] = {
        // coins만 있는 옛 저장이다. 뒤에 더한 필드는 기본값이다.
        {HeroField("coins"), WireType::U32, number.View(), FieldDiagnosticKind::UnknownField, false,
         77},
        // 지운 필드.
        {Guid{0x1234, 0x5678}, WireType::U32, number.View(), FieldDiagnosticKind::UnknownField,
         true, 5},
        // 형이 바뀐 필드(String이 되었다).
        {HeroField("title"), WireType::U32, number.View(), FieldDiagnosticKind::RetypedField, true,
         5},
        // 없어진 enum 값.
        {HeroField("mode"), WireType::I64, mode.View(), FieldDiagnosticKind::UndeclaredEnumValue,
         true, 5},
    };
    for (const Change& change : changes) {
        Array<uint8> content(allocator);
        REQUIRE(MakeContent(content, change.field, change.wire, change.payload));
        SaveDataIssues issues(allocator);
        auto loaded = DecodeSaveData(scene.objects, access, HeroDescription(), content.View(), {},
                                     allocator, &issues);
        REQUIRE(loaded);
        const HeroSave* hero = scene.GetHero(loaded.Value());
        REQUIRE(hero != nullptr);
        CHECK(hero->coins == change.coins);
        CHECK(hero->title.View().IsEmpty());
        CHECK(hero->mode == SaveMode::Easy);
        CHECK(hero->loadedVersion == 2);
        REQUIRE(issues.total == (change.reported ? 1u : 0u));
        if (change.reported) {
            CHECK(issues.items[0].kind == change.kind);
            CHECK(issues.items[0].field == change.field);
        }

        // 결과를 받지 않아도 읽힌다.
        CHECK(DecodeSaveData(scene.objects, access, HeroDescription(), content.View(), {},
                             allocator, nullptr));
    }
}

// 저장한 뒤 저장 표시를 뺀 필드(지금은 Transient)는 지운 필드와 같다. 그 필드만 기본값이고 나머지는
// 읽힌다. struct 멤버도 같다.
TEST(SaveGame_ContentSkipsFieldsThatAreNoLongerSaved) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    ArchiveWriter number(allocator);
    REQUIRE(number.WriteU32(77));
    RecordBuilder stats(allocator, TypeIdOf<SaveStats>(), 2);
    REQUIRE(stats.AddField(FieldOf<SaveStats>("streak"), WireType::U32, number.View()));
    REQUIRE(stats.AddField(FieldOf<SaveStats>("kills"), WireType::U32, number.View()));
    auto statsBytes = stats.Build();
    REQUIRE(statsBytes);
    RecordBuilder record(allocator, ObjectTypeIdOf<HeroSave>(),
                         GeneratedType<HeroSave>::Schema().version);
    REQUIRE(record.AddField(HeroField("scratch"), WireType::U32, number.View()));
    REQUIRE(record.AddField(HeroField("coins"), WireType::U32, number.View()));
    REQUIRE(record.AddField(HeroField("stats"), WireType::Record, statsBytes.Value().View()));
    Array<uint8> content(allocator);
    REQUIRE(WrapRecord(content, record));

    SaveDataIssues issues(allocator);
    auto loaded = DecodeSaveData(scene.objects, scene.objects.OwnerAccess(), HeroDescription(),
                                 content.View(), {}, allocator, &issues);
    REQUIRE(loaded);
    const HeroSave* hero = scene.GetHero(loaded.Value());
    REQUIRE(hero != nullptr);
    CHECK(hero->coins == 77);
    CHECK(hero->scratch == 7);
    CHECK(hero->stats.kills == 77);
    CHECK(hero->stats.streak == 3);
    REQUIRE(issues.total == 2);
    bool scratch = false;
    bool streak = false;
    for (const SaveDataIssue& issue : issues.items) {
        CHECK(issue.kind == FieldDiagnosticKind::UnknownField);
        scratch = scratch || issue.field == HeroField("scratch");
        streak = streak || issue.field == FieldOf<SaveStats>("streak");
    }

    CHECK(scratch);
    CHECK(streak);
}

// 더 새로운 클래스의 저장은 Unsupported, 마이그레이션 없이 버전만 올린 것은 게임의 잘못이라
// DependencyFailed다. struct도 같다.
TEST(SaveGame_ContentSeparatesNewerSavesFromMissingMigrations) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    ArchiveWriter number(allocator);
    REQUIRE(number.WriteU32(77));
    auto error = [&](TypeId type, Span<const uint8> content) noexcept {
        SaveDescription description = MakeDescription();
        description.classId = type;
        const auto loaded = DecodeSaveData(scene.objects, scene.objects.OwnerAccess(), description,
                                           content, {}, allocator, nullptr);
        return loaded ? ErrorCode::None : loaded.Error();
    };
    struct Version {
        uint32 stored;
        ErrorCode expected;
    };

    for (const Version& version :
         {Version{1, ErrorCode::DependencyFailed}, Version{2, ErrorCode::None},
          Version{3, ErrorCode::Unsupported}}) {
        Array<uint8> content(allocator);
        RecordBuilder other(allocator, ObjectTypeIdOf<OtherSave>(), version.stored);
        REQUIRE(other.AddField(FieldOf<OtherSave>("score"), WireType::U32, number.View()));
        REQUIRE(WrapRecord(content, other));
        CHECK(error(ObjectTypeIdOf<OtherSave>(), content.View()) == version.expected);

        RecordBuilder stats(allocator, TypeIdOf<SaveStats>(), version.stored);
        REQUIRE(stats.AddField(FieldOf<SaveStats>("kills"), WireType::U32, number.View()));
        auto statsBytes = stats.Build();
        REQUIRE(statsBytes);
        REQUIRE(
            MakeContent(content, HeroField("stats"), WireType::Record, statsBytes.Value().View()));
        CHECK(error(ObjectTypeIdOf<HeroSave>(), content.View()) == version.expected);
    }

    CHECK(scene.objects.Stats().reservedObjects == 0);
}

// 키 자리의 클래스가 사라진 저장은 읽을 수 없다. 그래도 "저장이 없음"(NotFound)으로 알리지 않는다.
TEST(SaveGame_ContentWithUnknownKeyClassIsNotMissing) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    const ObjectAccessContext& access = scene.objects.OwnerAccess();
    RootRef<HeroSave> save = scene.Make<HeroSave>();
    REQUIRE(scene.Get(save)->unlocked.Add(ClassRef<SaveData>::Of<OtherSave>()));
    Array<uint8> content(allocator);
    SaveDescription description;
    REQUIRE(EncodeSaveData(scene.objects, access, save.Handle(), content, description));
    {
        auto loaded = DecodeSaveData(scene.objects, access, description, content.View(), {},
                                     allocator, nullptr);
        REQUIRE(loaded);
        CHECK(
            scene.GetHero(loaded.Value())->unlocked.Contains(ClassRef<SaveData>::Of<OtherSave>()));
    }

    // 저장한 뒤 그 클래스를 지운 것처럼 내용 속 클래스 ID를 바꾼다.
    ArchiveWriter key(allocator);
    REQUIRE(key.WriteGuid(ObjectTypeIdOf<OtherSave>()));
    usize replaced = 0;
    for (usize at = 0; at + key.View().Size() <= content.Size(); ++at) {
        if (SameBytes(Span<const uint8>(content.Data() + at, key.View().Size()), key.View())) {
            content[at] = static_cast<uint8>(content[at] ^ 0xffu);
            ++replaced;
        }
    }

    REQUIRE(replaced == 1);
    const auto lost =
        DecodeSaveData(scene.objects, access, description, content.View(), {}, allocator, nullptr);
    REQUIRE(!lost);
    CHECK(lost.Error() == ErrorCode::DependencyFailed);
}

TEST(SaveGame_ContentLimitsIssueList) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    ArchiveWriter number(allocator);
    REQUIRE(number.WriteU32(77));
    Array<uint8> content(allocator);
    REQUIRE(MakeContent(content, HeroField("coins"), WireType::U32, number.View(),
                        static_cast<uint32>(MaxSaveDataIssues) + 6));
    SaveDataIssues issues(allocator);
    issues.total = 12;
    REQUIRE(issues.items.TryPushBack(SaveDataIssue{}));
    REQUIRE(DecodeSaveData(scene.objects, scene.objects.OwnerAccess(), HeroDescription(),
                           content.View(), {}, allocator, &issues));
    CHECK(issues.items.Size() == MaxSaveDataIssues);
    CHECK(issues.total == MaxSaveDataIssues + 6);
}

// 해시까지 맞게 꾸민 깨진 내용에서도 객체를 남기지 않는다.
TEST(SaveGame_ContentRejectsDamagedGraph) {
    SystemAllocator allocator;
    SaveScene scene(allocator);
    REQUIRE(scene.ready);
    const ObjectAccessContext& access = scene.objects.OwnerAccess();
    Array<uint8> content(allocator);
    SaveDescription description;
    {
        RootRef<HeroSave> save = scene.Make<HeroSave>();
        REQUIRE(EncodeSaveData(scene.objects, access, save.Handle(), content, description));
    }

    REQUIRE(scene.objects.Collect(access));
    REQUIRE(scene.objects.Stats().liveObjects == 0);
    for (usize cut = 0; cut < content.Size(); ++cut) {
        const auto loaded =
            DecodeSaveData(scene.objects, access, description,
                           Span<const uint8>(content.Data(), cut), {}, allocator, nullptr);
        REQUIRE(!loaded);
        REQUIRE(scene.objects.Stats().liveObjects == 0);
        REQUIRE(scene.objects.Stats().reservedObjects == 0);
    }
}

TEST(SaveGame_ContentAllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    SaveScene scene(system);
    REQUIRE(scene.ready);
    const ObjectAccessContext& access = scene.objects.OwnerAccess();
    RootRef<HeroSave> save = scene.Make<HeroSave>();
    REQUIRE(scene.Get(save)->title.TryAssign("a title long enough to need its own allocation"));
    Array<uint8> valid(system);
    SaveDescription description;
    REQUIRE(EncodeSaveData(scene.objects, access, save.Handle(), valid, description));
    for (const bool encode : {true, false}) {
        bool finished = false;
        for (uint64 attempt = 1; !finished; ++attempt) {
            REQUIRE(attempt < 500);
            Array<uint8> content(allocator);
            SaveDescription written;
            allocator.FailOnAttempt(attempt);
            ErrorCode error = ErrorCode::None;
            if (encode) {
                const auto encoded =
                    EncodeSaveData(scene.objects, access, save.Handle(), content, written);
                error = encoded ? ErrorCode::None : encoded.Error();
            } else {
                const auto loaded = DecodeSaveData(scene.objects, access, description, valid.View(),
                                                   {}, allocator, nullptr);
                error = loaded ? ErrorCode::None : loaded.Error();
            }

            finished = allocator.Attempts() < attempt;
            allocator.DisableFailure();
            REQUIRE(error == (finished ? ErrorCode::None : ErrorCode::OutOfMemory));
            REQUIRE(!encode ||
                    (finished ? SameBytes(content.View(), valid.View()) : content.IsEmpty()));
            REQUIRE(scene.objects.Stats().reservedObjects == 0);
        }
    }
}

} // namespace save_data_content_tests_file
