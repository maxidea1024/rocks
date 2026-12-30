#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/TypeSchema.h>
#include <Prefab/PrefabOverride.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <WorldBody/WorldBody.h>

// override 집합 payload 안 Soft 값 모으기 시험이다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.4절 PF7g2): 값 항목 payload·Record 안, Soft 종류 key, Map
// 값, 추가 노드 record의 Soft 값을 정렬·중복 제거해 out에 합치는지, null은 넘기는지, 손상은
// CorruptData이고 out이 그대로인지, 고르기 콜백이 자리를 거르는지, 의존 쓰임 합치기(
// MergeWorldBodySoftUses)가 정렬·표지를 지키는지 본다.
using namespace rocks;
namespace prefab_override_soft_values_tests_file {

namespace {

// 시험 Record의 schema다(걷기는 schema를 보지 않는다).
constexpr Guid SoftSchema{0x50534f46ull, 1};
// 시험 Soft 값 asset의 high다(low가 정렬 순서).
constexpr uint64 SoftAssetHigh = 0x50534f4654ull;

AssetId SoftAsset(uint64 low) noexcept {
    return AssetId{Guid{SoftAssetHigh, low}};
}

Guid FieldOf(uint64 index) noexcept {
    return Guid{0x50534646ull, index};
}

// Soft 값 wire byte다(asset Guid + 경로).
Array<uint8> SoftBytes(Allocator& allocator, AssetId asset, const char* path) noexcept {
    ArchiveWriter writer(allocator);
    CHECK(writer.WriteGuid(asset.value));
    CHECK(writer.WriteString(path));
    Array<uint8> out(allocator);
    CHECK(out.TryAppend(writer.View()));
    return out;
}

// Soft 필드 하나와 Bytes 필드 하나(opaque)인 Record다.
Array<uint8> SoftRecordBytes(Allocator& allocator, AssetId asset) noexcept {
    const Array<uint8> soft = SoftBytes(allocator, asset, "/Game/Inner");
    const uint8 opaque[] = {1, 2, 3};
    RecordBuilder record(allocator, SoftSchema, 1);
    CHECK(record.AddField(FieldOf(1), WireType::SoftObjectReference, soft.View()));
    CHECK(record.AddField(FieldOf(2), WireType::Bytes, Span<const uint8>(opaque, 3)));
    auto built = record.Build();
    CHECK(built);
    return built ? Move(built.Value()) : Array<uint8>(allocator);
}

void AddValue(PrefabOverrideSet& set, WireType wire, Array<uint8>&& payload) noexcept {
    PrefabValueOverride value(set.values.GetAllocator());
    value.address = 1;
    value.wireType = static_cast<uint32>(wire);
    CHECK(value.path.TryPushBack(FieldOf(set.values.Size() + 1)));
    value.payload = Move(payload);
    CHECK(set.values.TryPushBack(Move(value)));
}

bool Holds(const SoftObjectRef<>& value, uint64 low, const char* path) noexcept {
    return value.asset == SoftAsset(low) && value.objectPath.View() == StringView(path);
}

} // namespace

// 값 payload(Soft wire, Record 안), Soft 종류 key, Map 값, 추가 노드 record에서 모으고, out의 앞
// 값과 합쳐 (asset, 경로) 순·중복 없음이다. null Soft 값은 넘긴다.
TEST(PrefabSoftValues_CollectsEveryPayloadSpot) {
    SystemAllocator allocator;
    PrefabOverrideSet set(allocator);
    AddValue(set, WireType::SoftObjectReference, SoftBytes(allocator, SoftAsset(4), "/Game/D"));
    AddValue(set, WireType::Record, SoftRecordBytes(allocator, SoftAsset(2)));
    AddValue(set, WireType::SoftObjectReference, SoftBytes(allocator, AssetId{}, ""));

    PrefabKeyOverride setKey(allocator);
    setKey.address = 1;
    setKey.keyKind = static_cast<uint32>(ValueKind::SoftObjectReference);
    setKey.key = SoftBytes(allocator, SoftAsset(1), "/Game/A");
    CHECK(setKey.path.TryPushBack(FieldOf(10)));
    REQUIRE(set.keys.TryPushBack(Move(setKey)));
    PrefabKeyOverride mapKey(allocator);
    mapKey.address = 1;
    mapKey.keyKind = static_cast<uint32>(ValueKind::Int32);
    const uint8 key[] = {7, 0, 0, 0, 0, 0, 0, 0};
    CHECK(mapKey.key.TryAppend(Span<const uint8>(key, sizeof(key))));
    mapKey.valueWireType = static_cast<uint32>(WireType::SoftObjectReference);
    mapKey.value = SoftBytes(allocator, SoftAsset(4), "/Game/D");
    CHECK(mapKey.path.TryPushBack(FieldOf(11)));
    REQUIRE(set.keys.TryPushBack(Move(mapKey)));

    PrefabAddedNode added(allocator);
    added.type = FieldOf(20);
    added.schemaVersion = 1;
    added.record = SoftRecordBytes(allocator, SoftAsset(5));
    REQUIRE(set.added.TryPushBack(Move(added)));

    // out은 앞 결과(정렬)다: 3과 2(Record 안 값과 같음).
    Array<SoftObjectRef<>> out(allocator);
    SoftObjectRef<> three(allocator);
    SoftObjectRef<> two(allocator);
    REQUIRE(two.TryAssign(SoftAsset(2), "/Game/Inner"));
    REQUIRE(three.TryAssign(SoftAsset(3), "/Game/C"));
    REQUIRE(out.TryPushBack(Move(two)));
    REQUIRE(out.TryPushBack(Move(three)));

    REQUIRE(CollectPrefabOverrideSoftValues(allocator, set, out));
    REQUIRE(out.Size() == 5);
    CHECK(Holds(out[0], 1, "/Game/A"));
    CHECK(Holds(out[1], 2, "/Game/Inner"));
    CHECK(Holds(out[2], 3, "/Game/C"));
    CHECK(Holds(out[3], 4, "/Game/D"));
    CHECK(Holds(out[4], 5, "/Game/Inner"));

    // 다시 모아도 같다(멱등).
    REQUIRE(CollectPrefabOverrideSoftValues(allocator, set, out));
    CHECK(out.Size() == 5);

    // 빈 집합은 out을 바꾸지 않는다.
    PrefabOverrideSet empty(allocator);
    REQUIRE(CollectPrefabOverrideSoftValues(allocator, empty, out));
    CHECK(out.Size() == 5);
}

// 손상된 payload(Soft 경로가 잘림)·record는 CorruptData이고 out은 그대로다.
TEST(PrefabSoftValues_CorruptPayloadKeepsOut) {
    SystemAllocator allocator;
    Array<SoftObjectRef<>> out(allocator);
    SoftObjectRef<> kept(allocator);
    REQUIRE(kept.TryAssign(SoftAsset(9), "/Game/Kept"));
    REQUIRE(out.TryPushBack(Move(kept)));

    PrefabOverrideSet set(allocator);
    AddValue(set, WireType::SoftObjectReference, SoftBytes(allocator, SoftAsset(1), "/Game/A"));
    Array<uint8> truncated = SoftBytes(allocator, SoftAsset(2), "/Game/Truncated");
    REQUIRE(truncated.TryResize(truncated.Size() - 3));
    AddValue(set, WireType::SoftObjectReference, Move(truncated));
    auto collected = CollectPrefabOverrideSoftValues(allocator, set, out);
    CHECK(!collected && collected.Error() == ErrorCode::CorruptData);
    REQUIRE(out.Size() == 1);
    CHECK(Holds(out[0], 9, "/Game/Kept"));

    PrefabOverrideSet broken(allocator);
    PrefabAddedNode added(allocator);
    added.type = FieldOf(20);
    const uint8 garbage[] = {0xff, 0xff, 0xff};
    REQUIRE(added.record.TryAppend(Span<const uint8>(garbage, 3)));
    REQUIRE(broken.added.TryPushBack(Move(added)));
    collected = CollectPrefabOverrideSoftValues(allocator, broken, out);
    CHECK(!collected && collected.Error() == ErrorCode::CorruptData);
    CHECK(out.Size() == 1);
}

// 고르기: acceptPath가 거절한 값·key 항목은 걷지 않고, selectRecord가 준 record를 추가 노드 record
// 대신 걷는다(빈 Span이면 건너뛴다). 콜백의 오류는 그대로 나오고 out은 그대로다.
TEST(PrefabSoftValues_FilterSelectsSpots) {
    struct Selection {
        Guid rejected{};
        Span<const uint8> record{};
        ErrorCode error = ErrorCode::None;
        usize asked = 0;
    };

    SystemAllocator allocator;
    PrefabOverrideSet set(allocator);
    AddValue(set, WireType::SoftObjectReference, SoftBytes(allocator, SoftAsset(1), "/Game/A"));
    AddValue(set, WireType::SoftObjectReference, SoftBytes(allocator, SoftAsset(2), "/Game/B"));
    PrefabKeyOverride key(allocator);
    key.address = 1;
    key.keyKind = static_cast<uint32>(ValueKind::SoftObjectReference);
    key.key = SoftBytes(allocator, SoftAsset(3), "/Game/C");
    REQUIRE(key.path.TryPushBack(FieldOf(1)));
    REQUIRE(set.keys.TryPushBack(Move(key)));
    PrefabAddedNode added(allocator);
    added.type = FieldOf(20);
    added.schemaVersion = 1;
    added.record = SoftRecordBytes(allocator, SoftAsset(5));
    REQUIRE(set.added.TryPushBack(Move(added)));
    PrefabAddedNode empty(allocator);
    empty.type = FieldOf(20);
    REQUIRE(set.added.TryPushBack(Move(empty)));

    Selection selection;
    PrefabSoftValueFilter filter;
    filter.user = &selection;
    filter.acceptPath = [](void* user, Span<const Guid> path) noexcept {
        return path[0] != static_cast<Selection*>(user)->rejected;
    };
    filter.selectRecord = [](void* user, usize) noexcept {
        auto& chosen = *static_cast<Selection*>(user);
        ++chosen.asked;
        return chosen.error == ErrorCode::None ? Result<Span<const uint8>>::Success(chosen.record)
                                               : Result<Span<const uint8>>::Failure(chosen.error);
    };

    // 첫 값과 key는 같은 필드라 함께 빠지고, 추가 노드는 건너뛴다.
    selection.rejected = FieldOf(1);
    Array<SoftObjectRef<>> out(allocator);
    REQUIRE(CollectPrefabOverrideSoftValues(allocator, set, filter, out));
    REQUIRE(out.Size() == 1);
    CHECK(Holds(out[0], 2, "/Game/B"));
    // record가 빈 노드는 묻지 않는다.
    CHECK(selection.asked == 1);

    const Array<uint8> replaced = SoftRecordBytes(allocator, SoftAsset(6));
    selection.record = replaced.View();
    out.Clear();
    REQUIRE(CollectPrefabOverrideSoftValues(allocator, set, filter, out));
    REQUIRE(out.Size() == 2);
    CHECK(Holds(out[1], 6, "/Game/Inner"));

    selection.error = ErrorCode::OutOfMemory;
    auto failed = CollectPrefabOverrideSoftValues(allocator, set, filter, out);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    CHECK(out.Size() == 2);

    // 빈 filter는 고르지 않는 모으기와 같다.
    out.Clear();
    REQUIRE(CollectPrefabOverrideSoftValues(allocator, set, PrefabSoftValueFilter{}, out));
    CHECK(out.Size() == 4);
}

// 쓰임끼리 합치기(부분 그래프 쓰임 모으기 — Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절
// E7): 같은 값은 네 표지를 OR하고, 새 값은 정렬 자리에 표지 그대로 들어가며, 빈 목록은 그대로다.
TEST(PrefabSoftValues_UsesMergeOrsFlags) {
    SystemAllocator allocator;
    auto use = [&](uint64 low, const char* path, bool plain, bool lazy, bool editorOnly,
                   bool required) noexcept {
        WorldBodySoftUse out(allocator);
        CHECK(out.value.TryAssign(SoftAsset(low), path));
        out.plain = plain;
        out.lazy = lazy;
        out.editorOnly = editorOnly;
        out.required = required;
        return out;
    };

    Array<WorldBodySoftUse> uses(allocator);
    REQUIRE(uses.TryPushBack(use(2, "/Game/B", false, true, false, false)));
    REQUIRE(uses.TryPushBack(use(4, "/Game/D", false, false, true, false)));
    Array<WorldBodySoftUse> added(allocator);
    REQUIRE(added.TryPushBack(use(1, "/Game/A", false, false, false, true)));
    REQUIRE(added.TryPushBack(use(2, "/Game/B", true, false, false, true)));
    REQUIRE(added.TryPushBack(use(5, "/Game/E", false, true, true, false)));

    REQUIRE(MergeWorldBodySoftUses(added.View(), uses));
    REQUIRE(uses.Size() == 4);
    CHECK(Holds(uses[0].value, 1, "/Game/A"));
    CHECK(!uses[0].plain && !uses[0].lazy && !uses[0].editorOnly && uses[0].required);
    CHECK(Holds(uses[1].value, 2, "/Game/B"));
    CHECK(uses[1].plain && uses[1].lazy && !uses[1].editorOnly && uses[1].required);
    CHECK(Holds(uses[2].value, 4, "/Game/D"));
    CHECK(!uses[2].plain && !uses[2].lazy && uses[2].editorOnly && !uses[2].required);
    CHECK(Holds(uses[3].value, 5, "/Game/E"));
    CHECK(!uses[3].plain && uses[3].lazy && uses[3].editorOnly && !uses[3].required);

    // 빈 목록은 쓰임을 바꾸지 않고, 빈 쓰임에 합치면 added 그대로다.
    REQUIRE(MergeWorldBodySoftUses(Span<const WorldBodySoftUse>(), uses));
    CHECK(uses.Size() == 4);
    Array<WorldBodySoftUse> empty(allocator);
    REQUIRE(MergeWorldBodySoftUses(added.View(), empty));
    REQUIRE(empty.Size() == 3);
    CHECK(Holds(empty[1].value, 2, "/Game/B"));
    CHECK(empty[1].plain && !empty[1].lazy && empty[1].required);
}

// plain 쓰임 더하기: 순서 없는 값과 중복은 정렬된 쓰임 하나가 되고, 이미 있는 값은 plain만 켜지며,
// null과 빈 목록은 쓰임을 바꾸지 않는다.
TEST(PrefabSoftValues_PlainUsesSortAndMerge) {
    SystemAllocator allocator;
    Array<WorldBodySoftUse> uses(allocator);
    WorldBodySoftUse lazy(allocator);
    REQUIRE(lazy.value.TryAssign(SoftAsset(3), "/Game/C"));
    lazy.lazy = true;
    REQUIRE(uses.TryPushBack(Move(lazy)));

    Array<SoftObjectRef<>> values(allocator);
    auto add = [&](uint64 low, const char* path) noexcept {
        SoftObjectRef<> value(allocator);
        CHECK(value.TryAssign(SoftAsset(low), path));
        CHECK(values.TryPushBack(Move(value)));
    };
    add(5, "/Game/E");
    add(3, "/Game/C");
    add(1, "/Game/A");
    add(5, "/Game/E");
    REQUIRE(values.TryPushBack(SoftObjectRef<>(allocator)));

    REQUIRE(AddWorldBodyPlainSoftUses(values.View(), uses));
    REQUIRE(uses.Size() == 3);
    CHECK(Holds(uses[0].value, 1, "/Game/A"));
    CHECK(uses[0].plain && !uses[0].lazy && !uses[0].editorOnly && !uses[0].required);
    CHECK(Holds(uses[1].value, 3, "/Game/C"));
    CHECK(uses[1].plain && uses[1].lazy);
    CHECK(Holds(uses[2].value, 5, "/Game/E"));
    CHECK(uses[2].plain && !uses[2].lazy);

    REQUIRE(AddWorldBodyPlainSoftUses(Span<const SoftObjectRef<>>(), uses));
    CHECK(uses.Size() == 3);
}

// 다시 쓰기(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G5): 값 payload(Soft wire, Record
// 안), Soft 종류 key, Map 값, 추가 노드 record의 표 안 asset만 사본 id로 바뀌고 경로·표 밖
// 값·null은 그대로다. 바뀐 Soft key는 차례 규칙에 맞게 다시 정렬되고 집합은 검증을 지난다. 빈 표는
// 바꾸지 않는다.
TEST(PrefabOverride_RewriteSoftValues) {
    SystemAllocator allocator;
    PrefabOverrideSet set(allocator);
    AddValue(set, WireType::SoftObjectReference, SoftBytes(allocator, SoftAsset(4), "/Game/D"));
    AddValue(set, WireType::Record, SoftRecordBytes(allocator, SoftAsset(2)));
    AddValue(set, WireType::SoftObjectReference, SoftBytes(allocator, AssetId{}, ""));

    // Soft key 둘(같은 주소·사슬): 1 < 3. 1이 9로 바뀌면 차례가 3, 9가 된다.
    for (const uint64 low : {uint64{1}, uint64{3}}) {
        PrefabKeyOverride key(allocator);
        key.address = 1;
        key.keyKind = static_cast<uint32>(ValueKind::SoftObjectReference);
        key.key = SoftBytes(allocator, SoftAsset(low), "/Game/K");
        CHECK(key.path.TryPushBack(FieldOf(10)));
        REQUIRE(set.keys.TryPushBack(Move(key)));
    }

    PrefabKeyOverride mapKey(allocator);
    mapKey.address = 1;
    mapKey.keyKind = static_cast<uint32>(ValueKind::Int32);
    const uint8 key[] = {7, 0, 0, 0, 0, 0, 0, 0};
    CHECK(mapKey.key.TryAppend(Span<const uint8>(key, sizeof(key))));
    mapKey.valueWireType = static_cast<uint32>(WireType::SoftObjectReference);
    mapKey.value = SoftBytes(allocator, SoftAsset(4), "/Game/D");
    CHECK(mapKey.path.TryPushBack(FieldOf(11)));
    REQUIRE(set.keys.TryPushBack(Move(mapKey)));

    PrefabAddedNode added(allocator);
    added.type = FieldOf(20);
    added.schemaVersion = 1;
    added.record = SoftRecordBytes(allocator, SoftAsset(5));
    REQUIRE(set.added.TryPushBack(Move(added)));

    // 표(from 정렬): 1 → 9, 4 → 14, 5 → 15. 2·3은 표 밖이다.
    const PackageAssetRemap table[] = {
        {SoftAsset(1), SoftAsset(9)}, {SoftAsset(4), SoftAsset(14)}, {SoftAsset(5), SoftAsset(15)}};
    auto rewritten = RewritePrefabOverrideSoftValues(allocator, set, table);
    REQUIRE(rewritten);
    // 값 4(D), key 1, Map 값 4, 추가 record 5.
    CHECK(rewritten.Value() == 4);

    Array<SoftObjectRef<>> out(allocator);
    REQUIRE(CollectPrefabOverrideSoftValues(allocator, set, out));
    REQUIRE(out.Size() == 5);
    CHECK(Holds(out[0], 2, "/Game/Inner"));
    CHECK(Holds(out[1], 3, "/Game/K"));
    CHECK(Holds(out[2], 9, "/Game/K"));
    CHECK(Holds(out[3], 14, "/Game/D"));
    CHECK(Holds(out[4], 15, "/Game/Inner"));

    // key 차례: (주소, 사슬 10) Soft key 3·9 다음 (사슬 11) Map 항목이다.
    REQUIRE(set.keys.Size() == 3);
    const auto keyAsset = [](const PrefabKeyOverride& entry) noexcept {
        return Guid{LoadLittleEndian<uint64>(entry.key.Data()),
                    LoadLittleEndian<uint64>(entry.key.Data() + sizeof(uint64))};
    };
    CHECK(keyAsset(set.keys[0]) == SoftAsset(3).value);
    CHECK(keyAsset(set.keys[1]) == SoftAsset(9).value);
    CHECK(set.keys[2].path[0] == FieldOf(11));

    // 빈 표·표 밖 값만 있는 표는 바꾸지 않는다.
    auto none = RewritePrefabOverrideSoftValues(allocator, set, Span<const PackageAssetRemap>());
    REQUIRE(none);
    CHECK(none.Value() == 0);
    const PackageAssetRemap outside[] = {{SoftAsset(7), SoftAsset(17)}};
    auto missed = RewritePrefabOverrideSoftValues(allocator, set, outside);
    REQUIRE(missed);
    CHECK(missed.Value() == 0);
}

// 다시 쓰기 오류: 손상 payload는 CorruptData, 콜백 null은 InvalidArgument, 서로 다른 Soft key가
// 같은 값이 되면(표가 둘을 한 값으로 모음) InvalidArgument다.
TEST(PrefabOverride_RewriteSoftValuesErrors) {
    SystemAllocator allocator;
    const PackageAssetRemap table[] = {{SoftAsset(1), SoftAsset(9)}};
    {
        PrefabOverrideSet set(allocator);
        Array<uint8> truncated = SoftBytes(allocator, SoftAsset(1), "/Game/Truncated");
        REQUIRE(truncated.TryResize(truncated.Size() - 3));
        AddValue(set, WireType::SoftObjectReference, Move(truncated));
        auto rewritten = RewritePrefabOverrideSoftValues(allocator, set, table);
        CHECK(!rewritten && rewritten.Error() == ErrorCode::CorruptData);
        auto callback = RewritePrefabOverrideSoftValues(allocator, set, nullptr, nullptr);
        CHECK(!callback && callback.Error() == ErrorCode::InvalidArgument);
    }

    {
        PrefabOverrideSet set(allocator);
        for (const uint64 low : {uint64{1}, uint64{9}}) {
            PrefabKeyOverride key(allocator);
            key.address = 1;
            key.keyKind = static_cast<uint32>(ValueKind::SoftObjectReference);
            key.key = SoftBytes(allocator, SoftAsset(low), "/Game/K");
            CHECK(key.path.TryPushBack(FieldOf(10)));
            REQUIRE(set.keys.TryPushBack(Move(key)));
        }

        auto merged = RewritePrefabOverrideSoftValues(allocator, set, table);
        CHECK(!merged && merged.Error() == ErrorCode::InvalidArgument);
    }
}

} // namespace prefab_override_soft_values_tests_file
