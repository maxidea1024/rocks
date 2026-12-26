#include "WorldSaveTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Encoding/ByteWriter.h>
#include <WorldSave/Private/SavedWorldFormat.h>
#include <string.h>

// World 상태 byte 형식의 시험이다(Docs/Design/SaveGame.ko.md 7.2절).
namespace rocks::saved_world_format_tests_file {

using namespace world_save;

namespace {

constexpr Guid ActorId{0x10ull, 1};
constexpr Guid SpawnClassId{0x20ull, 2};
constexpr Guid SpawnPrefabId{0x20ull, 1};
constexpr Guid SourceId{0x30ull, 1};
constexpr Guid ObjectType{0x40ull, 1};
// 고정 부분의 byte 수다: magic, 버전, 목록 셋의 수.
constexpr usize EmptyBytes = 20;
constexpr usize VersionOffset = 4;
constexpr usize RemovedCountOffset = 8;

bool AddObject(Allocator& allocator, SavedActor& actor, StringView path, uint8 value) noexcept {
    SavedObject object(allocator);
    object.type = ObjectType;
    return object.path.TryAssign(path) && object.record.TryPushBack(value) &&
           actor.objects.TryPushBack(Move(object));
}

Transform PlaceAt(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 2.0, 3.0), Vec3d::One());
}

SavedSpawn MakeClassSpawn(Allocator& allocator, uint8 value) noexcept {
    SavedSpawn spawn(allocator);
    spawn.kind = SavedSpawnKind::Class;
    spawn.source = SourceId;
    spawn.id = SpawnClassId;
    SavedActor actor(allocator);
    actor.hasRoot = true;
    actor.rootWorld = PlaceAt(5.0);
    CHECK(AddObject(allocator, actor, "", value));
    CHECK(spawn.actors.Insert(SpawnClassId, Move(actor)));
    return spawn;
}

// 모든 칸을 하나씩 쓰는 상태다. reversed면 넣는 순서를 뒤집는다.
SavedWorld MakeWorldState(Allocator& allocator, bool reversed = false) noexcept {
    SavedWorld saved(allocator);
    SavedActor actor(allocator);
    actor.hasRoot = true;
    actor.rootWorld = PlaceAt(1.0);
    CHECK(AddObject(allocator, actor, reversed ? "Wheel" : "", 1));
    CHECK(AddObject(allocator, actor, reversed ? "" : "Wheel", 1));
    CHECK(saved.actors.Insert(ActorId, Move(actor)));
    CHECK(saved.removed.Insert(Guid{0x50ull, reversed ? 2u : 1u}, reversed));
    CHECK(saved.removed.Insert(Guid{0x50ull, reversed ? 1u : 2u}, !reversed));

    SavedSpawn prefab(allocator);
    prefab.level.instance = Guid{0x60ull, 1};
    prefab.level.asset = AssetId{Guid{0x60ull, 2}};
    prefab.level.cell = 4;
    prefab.kind = SavedSpawnKind::Prefab;
    prefab.source = SourceId;
    prefab.id = SpawnPrefabId;
    prefab.transform = PlaceAt(9.0);
    CHECK(prefab.removed.TryPushBack(Guid{0x70ull, 3}));
    CHECK(prefab.removed.TryPushBack(Guid{0x70ull, 1}));
    CHECK(prefab.actors.Insert(Guid{0x70ull, 2}, SavedActor(allocator)));
    if (reversed) {
        CHECK(saved.spawned.TryPushBack(MakeClassSpawn(allocator, 1)));
        CHECK(saved.spawned.TryPushBack(Move(prefab)));
    } else {
        CHECK(saved.spawned.TryPushBack(Move(prefab)));
        CHECK(saved.spawned.TryPushBack(MakeClassSpawn(allocator, 1)));
    }

    return saved;
}

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() && memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

} // namespace

// 배치가 바뀌면 옛 저장을 읽지 못한다. 바꾸려면 SavedWorldFormatVersion을 올린다.
TEST(WorldSave_FormatLayoutIsFixed) {
    SystemAllocator allocator;
    SavedWorld saved(allocator);
    REQUIRE(saved.removed.Insert(Guid{0x0102030405060708ull, 0x090a0b0c0d0e0f10ull}, true));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSavedWorld(allocator, saved, {}, bytes));
    const uint8 expected[] = {'R', 'W', 'S', 'T', 2,  0,  0,  0,  1,  0,  0, 0, 1, 2, 3, 4, 5, 6, 7,
                              8,   9,   10,  11,  12, 13, 14, 15, 16, 1, 0, 0, 0, 0, 0, 0, 0, 0};
    REQUIRE(bytes.Size() == sizeof(expected));
    CHECK(memcmp(bytes.Data(), expected, sizeof(expected)) == 0);

    // 모든 칸을 쓰는 상태의 크기다. Guid 16, 수 4, Transform 80 byte, 지운 Actor 17 byte다.
    REQUIRE(WriteSavedWorld(allocator, MakeWorldState(allocator), {}, bytes));
    constexpr usize objectBytes = 4 + 16 + 4 + 1;
    constexpr usize actorHeader = 16 + 1 + 4;
    constexpr usize spawnHeader = 4 * 16 + 1 + 4 + 2 * 4;
    CHECK(bytes.Size() == EmptyBytes + 2 * 17 + (spawnHeader + 80 + 2 * 16 + actorHeader) +
                              (spawnHeader + actorHeader + 80 + objectBytes) +
                              (actorHeader + 80 + 2 * objectBytes + 5));
}

TEST(WorldSave_FormatRoundTripsInFixedOrder) {
    SystemAllocator allocator;
    Array<uint8> first(allocator);
    Array<uint8> second(allocator);
    REQUIRE(WriteSavedWorld(allocator, MakeWorldState(allocator), {}, first));
    REQUIRE(WriteSavedWorld(allocator, MakeWorldState(allocator, true), {}, second));
    CHECK(SameBytes(first, second));

    auto read = ReadSavedWorld(allocator, first.View());
    REQUIRE(read);
    const SavedWorld& saved = read.Value();
    CHECK(saved.removed.Count() == 2 && saved.removed.Contains(Guid{0x50ull, 2}));
    const bool* told = saved.removed.Find(Guid{0x50ull, 2});
    const bool* silent = saved.removed.Find(Guid{0x50ull, 1});
    CHECK(told != nullptr && *told);
    CHECK(silent != nullptr && !*silent);
    const SavedActor* actor = saved.actors.Find(ActorId);
    REQUIRE(actor != nullptr && actor->hasRoot);
    CHECK(actor->rootWorld.translation == Vec3d(1.0, 2.0, 3.0));
    CHECK(actor->Find("Wheel", ObjectType) != nullptr);
    REQUIRE(saved.spawned.Size() == 2);
    const SavedSpawn& prefab = saved.spawned[0];
    CHECK(prefab.id == SpawnPrefabId && prefab.kind == SavedSpawnKind::Prefab);
    CHECK((prefab.level.cell == 4 && prefab.level.instance == Guid{0x60ull, 1}));
    CHECK(prefab.removed.Size() == 2 && prefab.transform.translation.x == 9.0);
    CHECK(saved.spawned[1].level == SavedLevelKey{});
    REQUIRE(WriteSavedWorld(allocator, saved, {}, second));
    CHECK(SameBytes(first, second));
}

// 지금 World에 있는 것이 같은 id의 옛 기록을 이긴다.
TEST(WorldSave_FormatPrefersLiveSpawns) {
    SystemAllocator allocator;
    const SavedSpawn live[] = {MakeClassSpawn(allocator, 7)};
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSavedWorld(allocator, MakeWorldState(allocator), live, bytes));
    auto read = ReadSavedWorld(allocator, bytes.View());
    REQUIRE(read && read.Value().spawned.Size() == 2);
    const SavedActor* actor = read.Value().spawned[1].actors.Find(SpawnClassId);
    REQUIRE(actor != nullptr && actor->objects.Size() == 1);
    CHECK(actor->objects[0].record[0] == 7);
}

TEST(WorldSave_FormatRejectsEveryTruncation) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSavedWorld(allocator, MakeWorldState(allocator), {}, bytes));
    for (usize size = 0; size < bytes.Size(); ++size) {
        auto read = ReadSavedWorld(allocator, Span<const uint8>(bytes.Data(), size));
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }

    REQUIRE(bytes.TryPushBack(0));
    CHECK(ReadSavedWorld(allocator, bytes.View()).Error() == ErrorCode::CorruptData);
}

// 어느 byte가 달라져도 멈추지 않고, 읽었다면 다시 쓸 수 있다.
TEST(WorldSave_FormatSurvivesEveryDamagedByte) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    Array<uint8> again(allocator);
    REQUIRE(WriteSavedWorld(allocator, MakeWorldState(allocator), {}, bytes));
    for (usize index = 0; index < bytes.Size(); ++index) {
        for (const uint8 mask : {uint8{0x01}, uint8{0x80}, uint8{0xff}}) {
            bytes[index] = static_cast<uint8>(bytes[index] ^ mask);
            auto read = ReadSavedWorld(allocator, bytes.View());
            if (read) {
                CHECK(WriteSavedWorld(allocator, read.Value(), {}, again) &&
                      SameBytes(bytes, again));
            } else {
                CHECK(read.Error() == ErrorCode::CorruptData ||
                      read.Error() == ErrorCode::Unsupported);
            }

            bytes[index] = static_cast<uint8>(bytes[index] ^ mask);
        }
    }
}

TEST(WorldSave_FormatRejectsBadValues) {
    SystemAllocator allocator;
    SavedWorld saved(allocator);
    REQUIRE(saved.removed.Insert(Guid{0, 1}, false) && saved.removed.Insert(Guid{0, 2}, true));
    Array<uint8> bytes(allocator);
    const auto readAfter = [&](usize offset, uint32 value) noexcept {
        CHECK(WriteSavedWorld(allocator, saved, {}, bytes));
        ByteWriter(bytes).PatchLittleEndian<uint32>(offset, value);
        return ReadSavedWorld(allocator, bytes.View()).Error();
    };
    CHECK(readAfter(VersionOffset, SavedWorldFormatVersion + 1) == ErrorCode::Unsupported);
    // 앞 버전도 읽지 않는다.
    CHECK(readAfter(VersionOffset, SavedWorldFormatVersion - 1) == ErrorCode::Unsupported);
    CHECK(readAfter(VersionOffset, 0) == ErrorCode::CorruptData);
    // 남은 byte로 될 수 없는 수는 자리를 잡기 전에 거부한다.
    CHECK(readAfter(RemovedCountOffset, 0xffffffffu) == ErrorCode::CorruptData);
    // 둘째 Guid의 끝 byte를 1로 바꾸면 앞의 것과 같다.
    CHECK(readAfter(RemovedCountOffset + 4 + 17 + 12, 0x01000000u) == ErrorCode::CorruptData);
    // 알릴 것인지는 0과 1뿐이다. 첫 항목의 그 byte부터 네 byte를 덮는다.
    CHECK(readAfter(RemovedCountOffset + 4 + 16, 0x00000002u) == ErrorCode::CorruptData);

    // 회전이 단위가 아닌 위치다.
    SavedWorld bent = MakeWorldState(allocator);
    bent.actors.Find(ActorId)->rootWorld.rotation.w = 3.0;
    REQUIRE(WriteSavedWorld(allocator, bent, {}, bytes));
    CHECK(ReadSavedWorld(allocator, bytes.View()).Error() == ErrorCode::CorruptData);

    // 클래스로 만든 것에는 자기 상태가 꼭 하나 있다.
    SavedWorld hollow = MakeWorldState(allocator);
    hollow.spawned[1].actors.Clear();
    REQUIRE(WriteSavedWorld(allocator, hollow, {}, bytes));
    CHECK(ReadSavedWorld(allocator, bytes.View()).Error() == ErrorCode::CorruptData);
}

} // namespace rocks::saved_world_format_tests_file
