// grass map의 값 객체, byte 형식, 편집 소스 안 저장, 생성 키 시험(Docs/Design/Terrain 6.8.7절 2).
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/Edit/TerrainGrassMapKey.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/Layers/TerrainHoleWeight.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TestSupport/Test.h>

#include "TerrainEditDataOlderVersion.h"
#include "TerrainGrassMapTestSupport.h"
#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_grass_map_tests_file {

namespace {

using terrain_grass_map::GrassKey;
using terrain_grass_map::GrassMapInput;

constexpr int32 GrassMapQuads = 7;
constexpr usize GrassMapVertices = 64;
constexpr usize GrassMapHeaderBytes = 16;
constexpr usize GrassMapVersionOffset = 4;
constexpr usize GrassMapFlagsOffset = 6;
constexpr usize GrassMapQuadsOffset = 8;
// 49칸의 bit 평면이다.
constexpr usize GrassMapHoleBytes = 7;

ErrorCode GrassMapReadError(const Array<uint8>& bytes) noexcept {
    auto read = TerrainGrassMapFormat::TryRead(bytes.View());
    return read ? ErrorCode::None : read.Error();
}

bool SameGrassBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 이름 둘(하나는 비ASCII), 울퉁불퉁한 높이, 구멍 하나가 있는 입력이다.
bool FillGrassMap(GrassMapInput& input) noexcept {
    input.SetHeights([](int32 x, int32 y) noexcept { return static_cast<float>(x * 3 - y); });
    const bool added = input.ok && input.Add("Meadow", 200) && input.Add("들꽃_2", 40);
    if (!added) {
        return false;
    }

    input.planes[1].weights[9] = 0;
    return input.Hole(2, 3);
}

} // namespace

// 없음(null)과 비었음과 값 있음은 서로 다르다. 0인 평면은 버리고, 남은 평면이 없으면 비었음이다.
TEST(Terrain_GrassMapStates) {
    GrassMapInput zero(GrassMapQuads);
    REQUIRE(zero.ok && zero.Add("Meadow", 0) && zero.Hole(1, 1));
    auto dropped = zero.Make();
    REQUIRE(dropped);
    CHECK(dropped.Value()->IsEmpty());
    CHECK(dropped.Value()->Heights().Size() == 0);
    CHECK(!dropped.Value()->HasHoles());
    CHECK(dropped.Value()->ComponentSizeQuads() == GrassMapQuads);

    auto empty = TerrainGrassMap::TryCreateEmpty(GrassMapQuads);
    REQUIRE(empty);
    CHECK(empty.Value()->IsEmpty() && empty.Value()->MemoryBytes() == 0);

    GrassMapInput mixed(GrassMapQuads);
    REQUIRE(mixed.ok && mixed.Add("Bare", 0) && mixed.Add("Meadow", 0));
    mixed.planes[1].weights[GrassMapVertices - 1] = 1;
    auto made = mixed.Make();
    REQUIRE(made);
    CHECK(made.Value()->Planes().Size() == 1);
    CHECK(made.Value()->FindPlane(GrassKey("Bare")) == nullptr);
    // 이름은 대소문자를 가리지 않는다.
    const TerrainGrassPlane* meadow = made.Value()->FindPlane(GrassKey("MEADOW"));
    REQUIRE(meadow != nullptr);
    CHECK(meadow->name.View() == "Meadow");
    CHECK(made.Value()->Heights().Size() == GrassMapVertices);
}

// 칸의 구멍은 왼쪽 위 정점이 정한다. 문턱값은 구멍이 아니고, 마지막 줄의 정점은 칸이 없다.
TEST(Terrain_GrassMapHoles) {
    GrassMapInput input(GrassMapQuads);
    REQUIRE(input.ok && input.Add("Meadow", 255));
    REQUIRE(input.Hole(2, 3, TerrainHoleWeightThreshold + 1));
    REQUIRE(input.Hole(4, 4, TerrainHoleWeightThreshold));
    REQUIRE(input.Hole(GrassMapQuads, 0));
    auto made = input.Make();
    REQUIRE(made);
    const TerrainGrassMap& map = *made.Value();
    CHECK(map.HasHoles() && map.HoleBits().Size() == GrassMapHoleBytes);
    for (int32 y = -1; y <= GrassMapQuads; ++y) {
        for (int32 x = -1; x <= GrassMapQuads; ++x) {
            CHECK(map.IsHole(x, y) == (x == 2 && y == 3));
        }
    }

    // 칸이 있는 구멍이 없으면 평면도 없다.
    GrassMapInput border(GrassMapQuads);
    REQUIRE(border.ok && border.Add("Meadow", 255) && border.Hole(GrassMapQuads, 2));
    auto without = border.Make();
    REQUIRE(without);
    CHECK(!without.Value()->HasHoles());
}

TEST(Terrain_GrassMapRefusesBadInput) {
    {
        GrassMapInput input(GrassMapQuads);
        REQUIRE(input.ok && input.Add("Meadow", 1) && input.Add("meadow", 2));
        CHECK(input.Make().Error() == ErrorCode::AlreadyExists);
    }

    for (const StringView name : {StringView(""), StringView("None"), StringView("\xff\xfe")}) {
        GrassMapInput input(GrassMapQuads);
        REQUIRE(input.ok && input.Add("Meadow", 1));
        // 잘못된 UTF-8은 String이 먼저 거부할 수 있다.
        if (!input.planes[0].name.TryAssign(name)) {
            continue;
        }

        CHECK(input.Make().Error() == ErrorCode::InvalidArgument);
    }

    {
        GrassMapInput input(GrassMapQuads);
        REQUIRE(input.ok && input.Add("Meadow", 1));
        REQUIRE(input.planes[0].weights.TryResize(GrassMapVertices - 1));
        CHECK(input.Make().Error() == ErrorCode::InvalidArgument);
    }

    {
        GrassMapInput input(GrassMapQuads);
        REQUIRE(input.ok && input.Add("Meadow", 1) && input.holes.TryResize(3));
        CHECK(input.Make().Error() == ErrorCode::InvalidArgument);
    }

    {
        GrassMapInput input(GrassMapQuads);
        REQUIRE(input.ok);
        input.quads = 8;
        CHECK(input.Make().Error() == ErrorCode::InvalidArgument);
    }

    CHECK(TerrainGrassMap::TryCreateEmpty(0).Error() == ErrorCode::InvalidArgument);
}

TEST(Terrain_GrassMapFormatRoundTrip) {
    SystemAllocator allocator;
    GrassMapInput input(GrassMapQuads);
    REQUIRE(FillGrassMap(input));
    auto made = input.Make();
    REQUIRE(made);
    Array<uint8> bytes(allocator);
    REQUIRE(TerrainGrassMapFormat::TryWrite(*made.Value(), bytes));
    CHECK(bytes.Size() == GrassMapHeaderBytes + 2 * GrassMapVertices + GrassMapHoleBytes +
                              2 * (2 + GrassMapVertices) + StringView("Meadow").ByteCount() +
                              StringView("들꽃_2").ByteCount());

    auto read = TerrainGrassMapFormat::TryRead(bytes.View());
    REQUIRE(read);
    const TerrainGrassMap& map = *read.Value();
    CHECK(map.ComponentSizeQuads() == GrassMapQuads && map.Planes().Size() == 2);
    CHECK(map.IsHole(2, 3) && !map.IsHole(3, 2));
    CHECK(map.Heights()[1] == TerrainHeightCodec::FromLocalHeight(3.0f));
    const TerrainGrassPlane* flowers = map.FindPlane(GrassKey("들꽃_2"));
    REQUIRE(flowers != nullptr);
    CHECK(flowers->weights[8] == 40 && flowers->weights[9] == 0);

    Array<uint8> again(allocator);
    REQUIRE(TerrainGrassMapFormat::TryWrite(map, again));
    CHECK(SameGrassBytes(bytes, again));

    // 평면을 넣은 순서는 byte를 바꾸지 않는다.
    GrassMapInput swapped(GrassMapQuads);
    REQUIRE(FillGrassMap(swapped));
    TerrainGrassPlane first = Move(swapped.planes[0]);
    swapped.planes[0] = Move(swapped.planes[1]);
    swapped.planes[1] = Move(first);
    auto remade = swapped.Make();
    REQUIRE(remade);
    Array<uint8> reordered(allocator);
    REQUIRE(TerrainGrassMapFormat::TryWrite(*remade.Value(), reordered));
    CHECK(SameGrassBytes(bytes, reordered));

    auto empty = TerrainGrassMap::TryCreateEmpty(GrassMapQuads);
    REQUIRE(empty);
    Array<uint8> emptyBytes(allocator);
    REQUIRE(TerrainGrassMapFormat::TryWrite(*empty.Value(), emptyBytes));
    CHECK(emptyBytes.Size() == GrassMapHeaderBytes);
    auto emptyRead = TerrainGrassMapFormat::TryRead(emptyBytes.View());
    REQUIRE(emptyRead);
    CHECK(emptyRead.Value()->IsEmpty() && emptyRead.Value()->ComponentSizeQuads() == GrassMapQuads);

    Array<uint8> refused(allocator);
    CHECK(TerrainGrassMapFormat::TryWrite(TerrainGrassMap(), refused).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(refused.IsEmpty());
}

TEST(Terrain_GrassMapFormatRejectsDamage) {
    SystemAllocator allocator;
    GrassMapInput input(GrassMapQuads);
    REQUIRE(FillGrassMap(input));
    auto made = input.Make();
    REQUIRE(made);
    Array<uint8> bytes(allocator);
    REQUIRE(TerrainGrassMapFormat::TryWrite(*made.Value(), bytes));

    for (usize length = 0; length < bytes.Size(); ++length) {
        auto read = TerrainGrassMapFormat::TryRead(Span<const uint8>(bytes.Data(), length));
        REQUIRE(!read && read.Error() == ErrorCode::CorruptData);
    }

    const auto mutated = [&](usize offset, uint8 value) noexcept {
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(bytes.View())) {
            return ErrorCode::OutOfMemory;
        }

        copy[offset] = value;
        return GrassMapReadError(copy);
    };
    CHECK(mutated(0, 'X') == ErrorCode::CorruptData);
    CHECK(mutated(GrassMapVersionOffset, 0) == ErrorCode::CorruptData);
    CHECK(mutated(GrassMapVersionOffset, TerrainGrassMapFormat::Version + 1) ==
          ErrorCode::Unsupported);
    CHECK(mutated(GrassMapFlagsOffset, 3) == ErrorCode::CorruptData);
    CHECK(mutated(GrassMapQuadsOffset, 8) == ErrorCode::CorruptData);

    // 구멍 평면: 49번째 뒤의 bit가 켜졌거나, 구멍이 하나도 없다.
    constexpr usize HoleOffset = GrassMapHeaderBytes + 2 * GrassMapVertices;
    CHECK(mutated(HoleOffset + GrassMapHoleBytes - 1, 0x02) == ErrorCode::CorruptData);
    constexpr usize HoleBit = 3 * GrassMapQuads + 2;
    CHECK(mutated(HoleOffset + HoleBit / 8, 0) == ErrorCode::CorruptData);

    REQUIRE(bytes.TryPushBack(uint8{0}));
    CHECK(GrassMapReadError(bytes) == ErrorCode::CorruptData);
}

// 순서가 어긋나거나 겹친 이름, 모두 0인 평면은 읽지 않는다(같은 map은 byte가 하나뿐이다).
TEST(Terrain_GrassMapFormatIsCanonical) {
    SystemAllocator allocator;
    GrassMapInput input(GrassMapQuads);
    REQUIRE(input.ok && input.Add("Ab", 1) && input.Add("Cd", 2));
    auto made = input.Make();
    REQUIRE(made);
    Array<uint8> bytes(allocator);
    REQUIRE(TerrainGrassMapFormat::TryWrite(*made.Value(), bytes));
    constexpr usize PlaneBytes = 2 + 2 + GrassMapVertices;
    constexpr usize FirstPlane = GrassMapHeaderBytes + 2 * GrassMapVertices;
    REQUIRE(bytes.Size() == FirstPlane + 2 * PlaneBytes);

    Array<uint8> swapped(allocator);
    REQUIRE(swapped.TryAppend(Span<const uint8>(bytes.Data(), FirstPlane)));
    REQUIRE(
        swapped.TryAppend(Span<const uint8>(bytes.Data() + FirstPlane + PlaneBytes, PlaneBytes)));
    REQUIRE(swapped.TryAppend(Span<const uint8>(bytes.Data() + FirstPlane, PlaneBytes)));
    CHECK(GrassMapReadError(swapped) == ErrorCode::CorruptData);

    Array<uint8> twice(allocator);
    REQUIRE(twice.TryAppend(Span<const uint8>(bytes.Data(), FirstPlane + PlaneBytes)));
    REQUIRE(twice.TryAppend(Span<const uint8>(bytes.Data() + FirstPlane, PlaneBytes)));
    CHECK(GrassMapReadError(twice) == ErrorCode::CorruptData);

    for (usize index = 0; index < GrassMapVertices; ++index) {
        bytes[FirstPlane + 4 + index] = 0;
    }

    CHECK(GrassMapReadError(bytes) == ErrorCode::CorruptData);
}

// 쿠킹한 byte는 풀면 같은 map이고, 잘리거나 어긋난 byte는 거부한다.
TEST(Terrain_GrassMapPackRoundTrip) {
    SystemAllocator allocator;
    GrassMapInput input(GrassMapQuads);
    REQUIRE(FillGrassMap(input));
    auto made = input.Make();
    REQUIRE(made);
    Array<uint8> packed(allocator);
    REQUIRE(TerrainGrassMapFormat::TryPack(*made.Value(), packed));
    auto unpacked = TerrainGrassMapFormat::TryUnpack(packed.View());
    REQUIRE(unpacked);
    Array<uint8> before(allocator);
    Array<uint8> after(allocator);
    REQUIRE(TerrainGrassMapFormat::TryWrite(*made.Value(), before));
    REQUIRE(TerrainGrassMapFormat::TryWrite(*unpacked.Value(), after));
    CHECK(SameGrassBytes(before, after));

    for (usize length = 0; length < packed.Size(); ++length) {
        auto cut = TerrainGrassMapFormat::TryUnpack(Span<const uint8>(packed.Data(), length));
        REQUIRE(!cut && cut.Error() == ErrorCode::CorruptData);
    }

    packed[0] = TerrainGrassMapFormat::PackedVersion + 1;
    CHECK(TerrainGrassMapFormat::TryUnpack(packed.View()).Error() == ErrorCode::Unsupported);
    packed[0] = 0;
    CHECK(TerrainGrassMapFormat::TryUnpack(packed.View()).Error() == ErrorCode::CorruptData);
    packed[0] = TerrainGrassMapFormat::PackedVersion;
    REQUIRE(packed.TryPushBack(uint8{0}));
    CHECK(TerrainGrassMapFormat::TryUnpack(packed.View()).Error() == ErrorCode::CorruptData);

    // 빈 map은 쿠킹하지 않는다.
    auto empty = TerrainGrassMap::TryCreateEmpty(GrassMapQuads);
    REQUIRE(empty);
    Array<uint8> refused(allocator);
    CHECK(TerrainGrassMapFormat::TryPack(*empty.Value(), refused).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(refused.IsEmpty());
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

const AssetId GrassMeadowLayer{Guid{0x7a30, 1}};
const AssetId GrassRockLayer{Guid{0x7a30, 2}};

// 높이가 울퉁불퉁하고 Meadow를 칠한 편집 소스다.
bool FillGrassEditData(TerrainComponentEditData& data) noexcept {
    auto created = TerrainComponentEditData::TryCreate(GrassMapQuads);
    if (!created) {
        return false;
    }

    data = Move(created.Value());
    for (usize index = 0; index < data.VertexCount(); ++index) {
        data.merged.heights[index] = static_cast<uint16>(32000 + index * 3);
    }

    TerrainMergedWeights meadow;
    meadow.layerInfo = GrassMeadowLayer;
    if (!meadow.weights.TryResize(data.VertexCount())) {
        return false;
    }

    meadow.weights[5] = 77;
    return data.merged.weights.TryPushBack(Move(meadow)).IsOk();
}

ContentHash GrassKeyOf(const TerrainComponentEditData& data, uint8 material = 1) noexcept {
    ContentHash materialHash;
    materialHash.bytes[0] = material;
    auto key = TerrainGrassMapKey({data, materialHash});
    return key ? key.Value() : ContentHash{};
}

} // namespace

// 편집 소스의 bulk에 키와 함께 저장한다. 앞 판은 grass map 없음으로 읽는다.
TEST(Terrain_GrassMapStoredWithEditData) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(FillGrassEditData(data));
    Array<uint8> without(allocator);
    REQUIRE(TerrainEditDataFormat::TryWrite(data, without));

    GrassMapInput input(GrassMapQuads);
    REQUIRE(FillGrassMap(input));
    auto made = input.Make();
    REQUIRE(made);
    data.grass.map = Move(made.Value());
    data.grass.key.bytes[0] = 0x5a;
    data.grass.key.bytes[ContentHash::Bytes - 1] = 0xa5;
    data.grass.placement.bytes[0] = 0x3c;
    data.grass.placement.bytes[ContentHash::Bytes - 1] = 0xc3;
    Array<uint8> bytes(allocator);
    REQUIRE(TerrainEditDataFormat::TryWrite(data, bytes));

    auto read = TerrainEditDataFormat::TryRead(bytes.View());
    REQUIRE(read);
    CHECK(read.Value().grass.key == data.grass.key);
    CHECK(read.Value().grass.placement == data.grass.placement);
    REQUIRE(read.Value().grass.map);
    CHECK(read.Value().grass.map->IsHole(2, 3) && read.Value().grass.map->Planes().Size() == 2);
    Array<uint8> again(allocator);
    REQUIRE(TerrainEditDataFormat::TryWrite(read.Value(), again));
    CHECK(SameGrassBytes(bytes, again));

    // 비었음도 저장한다: 다시 열었을 때 "아직 없음"으로 돌아가지 않는다.
    auto empty = TerrainGrassMap::TryCreateEmpty(GrassMapQuads);
    REQUIRE(empty);
    data.grass.map = empty.Value();
    Array<uint8> emptyBytes(allocator);
    REQUIRE(TerrainEditDataFormat::TryWrite(data, emptyBytes));
    auto emptyRead = TerrainEditDataFormat::TryRead(emptyBytes.View());
    REQUIRE(emptyRead);
    REQUIRE(emptyRead.Value().grass.map);
    CHECK(emptyRead.Value().grass.map->IsEmpty());

    // 사본은 같은 map을 함께 쥔다.
    auto clone = data.TryClone();
    REQUIRE(clone);
    CHECK(clone.Value().grass.map.Get() == data.grass.map.Get());
    CHECK(clone.Value().grass.key == data.grass.key);
    CHECK(clone.Value().grass.placement == data.grass.placement);

    // 크기가 다른 map은 쓰지 않는다.
    auto other = TerrainGrassMap::TryCreateEmpty(15);
    REQUIRE(other);
    data.grass.map = other.Value();
    Array<uint8> refused(allocator);
    CHECK(TerrainEditDataFormat::TryWrite(data, refused).Error() == ErrorCode::InvalidArgument);
    CHECK(refused.IsEmpty());

    // 판 3은 끝에 grass map, 패치 수, brush 결과 수의 자리가 없다.
    constexpr usize CountSize = 4;
    constexpr usize TailSize = 2 * CountSize;
    Array<uint8> older(allocator);
    REQUIRE(MakeOlderTerrainEditData(
        Span<const uint8>(without.Data(), without.Size() - TailSize - 1), 3, older));
    auto olderRead = TerrainEditDataFormat::TryRead(older.View());
    REQUIRE(olderRead);
    CHECK(!olderRead.Value().grass.map);

    // 잘린 bulk는 읽지 않는다.
    for (usize length = without.Size(); length < bytes.Size(); ++length) {
        auto cut = TerrainEditDataFormat::TryRead(Span<const uint8>(bytes.Data(), length));
        REQUIRE(!cut && cut.Error() == ErrorCode::CorruptData);
    }

    // 안의 map만 어긋났거나 다른 크기의 것이면 편집 소스는 읽고 grass map만 없음이 된다. 있음 1 +
    // 키 32 + 자리 32 + 수 4 뒤가 map의 마커다.
    const usize mapStart = without.Size() - TailSize + 2 * ContentHash::Bytes + 4;
    TerrainTestLogs logs;
    bytes[mapStart] = 'X';
    auto damaged = TerrainEditDataFormat::TryRead(bytes.View());
    REQUIRE(damaged);
    CHECK(!damaged.Value().grass.map && damaged.Value().grass.key == ContentHash{});
    CHECK(damaged.Value().grass.placement == ContentHash{});
    CHECK(damaged.Value().merged.heights[5] == data.merged.heights[5]);
    CHECK(logs.Warnings() == 1);

    Array<uint8> otherMap(allocator);
    REQUIRE(TerrainGrassMapFormat::TryWrite(*other.Value(), otherMap));
    Array<uint8> resized(allocator);
    REQUIRE(resized.TryAppend(Span<const uint8>(bytes.Data(), mapStart)));
    REQUIRE(resized.TryAppend(otherMap.View()));
    resized[mapStart - 4] = static_cast<uint8>(otherMap.Size());
    resized[mapStart - 3] = static_cast<uint8>(otherMap.Size() >> 8);
    // 충돌 map의 byte 수(0), 패치 수(0), brush 결과 수(0)다.
    REQUIRE(resized.TryResize(resized.Size() + CountSize + TailSize));
    auto mismatched = TerrainEditDataFormat::TryRead(resized.View());
    REQUIRE(mismatched);
    CHECK(!mismatched.Value().grass.map && logs.Warnings() == 2);
}

// 머티리얼, 높이, 법선, 칠한 layer가 바뀌면 키가 바뀐다. layer의 순서와 칠하지 않은 layer는 키를
// 바꾸지 않는다.
TEST(Terrain_GrassMapKeyFollowsInputs) {
    TerrainComponentEditData data;
    REQUIRE(FillGrassEditData(data));
    const ContentHash base = GrassKeyOf(data);
    CHECK(!(base == ContentHash{}));
    CHECK(GrassKeyOf(data) == base);
    CHECK(!(GrassKeyOf(data, 2) == base));

    // 머티리얼이 옮긴 높이를 충돌에 굽는지만 달라도 다시 만든다.
    TerrainGrassMapKeyInput baked{data, ContentHash{}};
    auto unbakedKey = TerrainGrassMapKey(baked);
    baked.bakesHeight = true;
    auto bakedKey = TerrainGrassMapKey(baked);
    REQUIRE(unbakedKey && bakedKey);
    CHECK(!(unbakedKey.Value() == bakedKey.Value()));

    data.merged.normalX[3] ^= 9;
    const ContentHash turnedX = GrassKeyOf(data);
    CHECK(!(turnedX == base));
    data.merged.normalX[3] ^= 9;
    data.merged.normalY[3] ^= 9;
    CHECK(!(GrassKeyOf(data) == base));
    CHECK(!(GrassKeyOf(data) == turnedX));
    data.merged.normalY[3] ^= 9;

    data.merged.heights[GrassMapVertices - 1] ^= 1;
    CHECK(!(GrassKeyOf(data) == base));
    data.merged.heights[GrassMapVertices - 1] ^= 1;
    CHECK(GrassKeyOf(data) == base);

    data.merged.weights[0].weights[5] = 78;
    CHECK(!(GrassKeyOf(data) == base));
    data.merged.weights[0].weights[5] = 77;

    // 모두 0인 layer는 없는 것과 같다.
    TerrainMergedWeights painted;
    painted.layerInfo = GrassRockLayer;
    REQUIRE(painted.weights.TryResize(data.VertexCount()));
    REQUIRE(data.merged.weights.TryPushBack(Move(painted)));
    CHECK(GrassKeyOf(data) == base);

    data.merged.weights[1].weights[9] = 200;
    const ContentHash both = GrassKeyOf(data);
    CHECK(!(both == base));
    TerrainMergedWeights first = Move(data.merged.weights[0]);
    data.merged.weights[0] = Move(data.merged.weights[1]);
    data.merged.weights[1] = Move(first);
    CHECK(GrassKeyOf(data) == both);
    // 같은 weight라도 다른 layer의 것이면 다르다.
    data.merged.weights[0].layerInfo = EngineTerrainHoleLayerId;
    CHECK(!(GrassKeyOf(data) == both));

    TerrainComponentEditData broken;
    CHECK(TerrainGrassMapKey({broken, ContentHash{}}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(data.merged.weights[0].weights.TryResize(3));
    CHECK(TerrainGrassMapKey({data, ContentHash{}}).Error() == ErrorCode::InvalidArgument);
}

// 같은 회전의 두 quaternion은 같은 자리다.
TEST(Terrain_GrassMapPlacementKeyFollowsTransform) {
    Transform placement;
    placement.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5);
    placement.translation = Vec3d(100.0, 0.0, -20.0);
    placement.scale = Vec3d(100.0, 100.0, 50.0);
    const ContentHash placed = TerrainGrassMapPlacementKey(placement);
    CHECK(!(placed == TerrainGrassMapPlacementKey(Transform())));

    Transform negated = placement;
    negated.rotation = Quatd(-placement.rotation.x, -placement.rotation.y, -placement.rotation.z,
                             -placement.rotation.w);
    CHECK(TerrainGrassMapPlacementKey(negated) == placed);

    // 반 바퀴는 w가 0이다.
    Transform half = placement;
    half.rotation = Quatd(0.0, 0.0, 1.0, 0.0);
    Transform halfNegated = placement;
    halfNegated.rotation = Quatd(0.0, 0.0, -1.0, 0.0);
    CHECK(TerrainGrassMapPlacementKey(half) == TerrainGrassMapPlacementKey(halfNegated));

    Transform zero = placement;
    zero.translation.y = -0.0;
    CHECK(TerrainGrassMapPlacementKey(zero) == placed);

    Transform moved = placement;
    moved.translation.z += 1.0;
    CHECK(!(TerrainGrassMapPlacementKey(moved) == placed));
    Transform scaled = placement;
    scaled.scale.z = 51.0;
    CHECK(!(TerrainGrassMapPlacementKey(scaled) == placed));
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::test::terrain_grass_map_tests_file
