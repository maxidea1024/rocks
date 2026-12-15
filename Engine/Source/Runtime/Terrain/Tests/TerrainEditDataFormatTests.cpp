// 편집 원천과 byte 형식 시험(Docs/Design/Terrain 2.3절, 12.1절 "저장"의 형식 부분, 10.1절 TN1a).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_edit_data_format_tests_file {

namespace {

// 가장 작은 component(7 quad × subsection 1 — 정점 64개)다. 형식 시험은 이 크기로 모든 잘림을 본다.
constexpr int32 SmallComponentQuads = 7;
constexpr usize SmallVertexCount = 64;
// 머리 12 byte(표지 4·판 2·예약 2·CSQ 4)다.
constexpr usize HeaderSize = 12;
constexpr usize VersionOffset = 4;
constexpr usize ReservedOffset = 6;
constexpr usize ComponentQuadsOffset = 8;
constexpr usize FirstLayerOffset = HeaderSize + 4;
// edit layer 하나(height alpha·칠 layer 없음)의 byte 수다: GUID 16 + 표지 1 + 높이 2V + 칠 layer
// 수 4.
constexpr usize PlainLayerSize = 16 + 1 + 2 * SmallVertexCount + 4;
constexpr usize GuidSize = 16;

Guid MakeGuid(uint64 high, uint64 low) noexcept {
    Guid value;
    value.high = high;
    value.low = low;
    return value;
}

AssetId MakeAssetId(uint64 high, uint64 low) noexcept {
    return AssetId{MakeGuid(high, low)};
}

template <typename T>
bool SamePlane(const Array<T>& left, const Array<T>& right) noexcept {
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

bool SameLayer(const TerrainEditLayerData& left, const TerrainEditLayerData& right) noexcept {
    if (!(left.layerGuid == right.layerGuid) || !SamePlane(left.heights, right.heights) ||
        !SamePlane(left.heightAlpha, right.heightAlpha) ||
        left.weights.Size() != right.weights.Size()) {
        return false;
    }

    for (usize index = 0; index < left.weights.Size(); ++index) {
        const TerrainEditLayerWeights& a = left.weights[index];
        const TerrainEditLayerWeights& b = right.weights[index];
        if (!(a.layerInfo == b.layerInfo) || !SamePlane(a.weights, b.weights) ||
            !SamePlane(a.alpha, b.alpha)) {
            return false;
        }
    }

    return true;
}

bool SameEditData(const TerrainComponentEditData& left,
                  const TerrainComponentEditData& right) noexcept {
    if (left.componentSizeQuads != right.componentSizeQuads ||
        left.layers.Size() != right.layers.Size() ||
        !SamePlane(left.merged.heights, right.merged.heights) ||
        !SamePlane(left.merged.normalX, right.merged.normalX) ||
        !SamePlane(left.merged.normalY, right.merged.normalY) ||
        left.merged.weights.Size() != right.merged.weights.Size()) {
        return false;
    }

    for (usize index = 0; index < left.layers.Size(); ++index) {
        if (!SameLayer(left.layers[index], right.layers[index])) {
            return false;
        }
    }

    for (usize index = 0; index < left.merged.weights.Size(); ++index) {
        if (!(left.merged.weights[index].layerInfo == right.merged.weights[index].layerInfo) ||
            !SamePlane(left.merged.weights[index].weights, right.merged.weights[index].weights)) {
            return false;
        }
    }

    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        if (!SamePlane(left.neighborEdges.directions[direction].heights,
                       right.neighborEdges.directions[direction].heights)) {
            return false;
        }
    }

    return true;
}

bool FillPlane16(Array<uint16>& plane, usize count, uint32 seed) noexcept {
    if (!plane.TryResize(count)) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        plane[index] = static_cast<uint16>((index * 2654435761u + seed) & 0xffffu);
    }

    return true;
}

bool FillPlane8(Array<uint8>& plane, usize count, uint32 seed) noexcept {
    if (!plane.TryResize(count)) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        plane[index] = static_cast<uint8>((index * 40503u + seed) & 0xffu);
    }

    return true;
}

// 모든 선택 평면을 쓰는 편집 원천: layer 둘(하나는 height alpha), 칠 layer 셋(하나는 alpha),
// 병합 칠 layer 둘, 이웃은 변 둘·모서리 하나.
bool BuildFullEditData(int32 componentSizeQuads, TerrainComponentEditData& out) noexcept {
    auto created = TerrainComponentEditData::TryCreate(componentSizeQuads);
    if (!created) {
        return false;
    }

    out = Move(created.Value());
    const usize count = out.VertexCount();
    auto base = out.TryAddLayer(MakeGuid(1, 2));
    if (!base || !FillPlane16(base.Value()->heights, count, 11)) {
        return false;
    }

    auto grass = base.Value()->TryAddWeights(MakeAssetId(10, 1), count);
    if (!grass || !FillPlane8(grass.Value()->weights, count, 3)) {
        return false;
    }

    auto rock = base.Value()->TryAddWeights(MakeAssetId(10, 2), count);
    if (!rock || !FillPlane8(rock.Value()->weights, count, 5) ||
        !FillPlane16(rock.Value()->alpha, count, 7)) {
        return false;
    }

    auto top = out.TryAddLayer(MakeGuid(3, 4));
    if (!top || !FillPlane16(top.Value()->heights, count, 13) ||
        !FillPlane16(top.Value()->heightAlpha, count, 17)) {
        return false;
    }

    auto sand = top.Value()->TryAddWeights(MakeAssetId(10, 3), count);
    if (!sand || !FillPlane8(sand.Value()->weights, count, 19)) {
        return false;
    }

    if (!FillPlane16(out.merged.heights, count, 23) || !FillPlane8(out.merged.normalX, count, 29) ||
        !FillPlane8(out.merged.normalY, count, 31)) {
        return false;
    }

    for (uint64 low = 1; low <= 2; ++low) {
        TerrainMergedWeights merged;
        merged.layerInfo = MakeAssetId(10, low);
        if (!FillPlane8(merged.weights, count, static_cast<uint32>(37 + low)) ||
            !out.merged.weights.TryPushBack(Move(merged))) {
            return false;
        }
    }

    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    return FillPlane16(out.neighborEdges.directions[1].heights, side, 41) &&
           FillPlane16(out.neighborEdges.directions[4].heights, side, 43) &&
           FillPlane16(out.neighborEdges.directions[7].heights, 1, 47);
}

bool WriteBytes(const TerrainComponentEditData& data, Array<uint8>& bytes) noexcept {
    return static_cast<bool>(TerrainEditDataFormat::TryWrite(data, bytes));
}

ErrorCode ReadError(const Array<uint8>& bytes) noexcept {
    auto read = TerrainEditDataFormat::TryRead(bytes.View());
    return read ? ErrorCode::None : read.Error();
}

} // namespace

TEST(Terrain_EditDataCreateDefaults) {
    auto created = TerrainComponentEditData::TryCreate(63);
    REQUIRE(created);
    const TerrainComponentEditData& data = created.Value();
    REQUIRE(data.VertexCount() == 64 * 64);
    REQUIRE(data.merged.heights.Size() == data.VertexCount());
    REQUIRE(data.merged.normalX.Size() == data.VertexCount());
    REQUIRE(data.merged.normalY.Size() == data.VertexCount());
    for (usize index = 0; index < data.VertexCount(); ++index) {
        CHECK(data.merged.heights[index] == TerrainHeightCodec::DefaultHeight);
        CHECK(data.merged.normalX[index] == TerrainHeightCodec::DefaultNormal);
        CHECK(data.merged.normalY[index] == TerrainHeightCodec::DefaultNormal);
    }

    CHECK(data.layers.IsEmpty());
    CHECK(data.merged.weights.IsEmpty());
    CHECK(data.Validate());

    auto twoSubsections = TerrainComponentEditData::TryCreate(510);
    REQUIRE(twoSubsections);
    CHECK(twoSubsections.Value().VertexCount() == 511 * 511);

    for (const int32 quads : {0, -7, 8, 64, 1020}) {
        auto bad = TerrainComponentEditData::TryCreate(quads);
        CHECK(!bad && bad.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(Terrain_EditDataLayersAndWeights) {
    auto created = TerrainComponentEditData::TryCreate(SmallComponentQuads);
    REQUIRE(created);
    TerrainComponentEditData& data = created.Value();

    auto nullLayer = data.TryAddLayer(Guid{});
    CHECK(!nullLayer && nullLayer.Error() == ErrorCode::InvalidArgument);

    auto layer = data.TryAddLayer(MakeGuid(5, 6));
    REQUIRE(layer);
    REQUIRE(layer.Value()->heights.Size() == SmallVertexCount);
    for (const uint16 height : layer.Value()->heights) {
        CHECK(height == TerrainHeightCodec::DefaultHeight);
    }

    CHECK(layer.Value()->heightAlpha.IsEmpty());
    auto again = data.TryAddLayer(MakeGuid(5, 6));
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    CHECK(data.FindLayer(MakeGuid(5, 6)) == &data.layers[0]);
    CHECK(data.FindLayer(MakeGuid(5, 7)) == nullptr);

    TerrainEditLayerData& target = data.layers[0];
    auto nullInfo = target.TryAddWeights(AssetId{}, SmallVertexCount);
    CHECK(!nullInfo && nullInfo.Error() == ErrorCode::InvalidArgument);
    auto noVertices = target.TryAddWeights(MakeAssetId(1, 1), 0);
    CHECK(!noVertices && noVertices.Error() == ErrorCode::InvalidArgument);
    auto weights = target.TryAddWeights(MakeAssetId(1, 1), SmallVertexCount);
    REQUIRE(weights);
    for (const uint8 weight : weights.Value()->weights) {
        CHECK(weight == 0);
    }

    auto duplicate = target.TryAddWeights(MakeAssetId(1, 1), SmallVertexCount);
    CHECK(!duplicate && duplicate.Error() == ErrorCode::AlreadyExists);
    CHECK(target.FindWeights(MakeAssetId(1, 1)) == &target.weights[0]);
    CHECK(target.FindWeights(MakeAssetId(1, 2)) == nullptr);
    CHECK(data.Validate());
}

TEST(Terrain_EditDataValidateRejects) {
    TerrainComponentEditData full;
    REQUIRE(BuildFullEditData(SmallComponentQuads, full));
    REQUIRE(full.Validate());

    {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        REQUIRE(data.layers[0].heights.TryResize(SmallVertexCount - 1));
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }

    {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        REQUIRE(data.layers[1].heightAlpha.TryResize(1));
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }

    {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        data.layers[1].layerGuid = data.layers[0].layerGuid;
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }

    {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        data.layers[0].weights[1].layerInfo = data.layers[0].weights[0].layerInfo;
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }

    {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        data.merged.weights[0].layerInfo = AssetId{};
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }

    {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        REQUIRE(data.merged.normalY.TryResize(0));
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }

    {
        // 모서리 방향은 정점 하나, 변 방향은 CSQ + 1개여야 한다.
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        REQUIRE(data.neighborEdges.directions[0].heights.TryResize(2));
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }

    {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        REQUIRE(data.neighborEdges.directions[3].heights.TryResize(1));
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }

    {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        data.componentSizeQuads = 6;
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
    }
}

TEST(Terrain_EditDataFormatRoundTrip) {
    SystemAllocator allocator;
    for (const int32 quads : {SmallComponentQuads, 63, 126}) {
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(quads, data));
        Array<uint8> bytes(allocator);
        REQUIRE(WriteBytes(data, bytes));
        auto read = TerrainEditDataFormat::TryRead(bytes.View());
        REQUIRE(read);
        CHECK(SameEditData(data, read.Value()));

        // 다시 쓰면 같은 byte다.
        Array<uint8> again(allocator);
        REQUIRE(WriteBytes(read.Value(), again));
        CHECK(SamePlane(bytes, again));
    }
}

// 판 1의 byte 배치: 머리·빈 layer 목록·병합 평면·칠 layer 수·이웃 표지.
TEST(Terrain_EditDataFormatLayout) {
    SystemAllocator allocator;
    auto created = TerrainComponentEditData::TryCreate(SmallComponentQuads);
    REQUIRE(created);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytes(created.Value(), bytes));
    constexpr usize MergedSize = 2 * SmallVertexCount + SmallVertexCount + SmallVertexCount;
    REQUIRE(bytes.Size() == HeaderSize + 4 + MergedSize + 4 + 1);
    CHECK(bytes[0] == 'T' && bytes[1] == 'N' && bytes[2] == 'E' && bytes[3] == 'D');
    CHECK(bytes[VersionOffset] == 1 && bytes[VersionOffset + 1] == 0);
    CHECK(bytes[ReservedOffset] == 0 && bytes[ReservedOffset + 1] == 0);
    CHECK(bytes[ComponentQuadsOffset] == SmallComponentQuads &&
          bytes[ComponentQuadsOffset + 1] == 0);
    // 병합 높이 32768 = 0x8000 little-endian.
    CHECK(bytes[FirstLayerOffset] == 0x00 && bytes[FirstLayerOffset + 1] == 0x80);
    CHECK(bytes[bytes.Size() - 1] == 0);

    // 이웃 표지는 있는 방향의 bit다.
    TerrainComponentEditData full;
    REQUIRE(BuildFullEditData(SmallComponentQuads, full));
    Array<uint8> fullBytes(allocator);
    REQUIRE(WriteBytes(full, fullBytes));
    constexpr usize NeighborBytes = 2 * (SmallComponentQuads + 1) * 2 + 2;
    const uint8 mask = fullBytes[fullBytes.Size() - NeighborBytes - 1];
    CHECK(mask == ((1u << 1) | (1u << 4) | (1u << 7)));
}

TEST(Terrain_EditDataFormatWriteAppendsAndRejectsInvalid) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    Array<uint8> bytes(allocator);
    REQUIRE(bytes.TryPushBack(uint8{0xab}));
    REQUIRE(WriteBytes(data, bytes));
    CHECK(bytes[0] == 0xab);
    CHECK(bytes[1] == 'T');

    Array<uint8> plain(allocator);
    REQUIRE(WriteBytes(data, plain));
    CHECK(bytes.Size() == plain.Size() + 1);

    data.layers[0].layerGuid = Guid{};
    Array<uint8> rejected(allocator);
    REQUIRE(rejected.TryPushBack(uint8{7}));
    auto written = TerrainEditDataFormat::TryWrite(data, rejected);
    CHECK(!written && written.Error() == ErrorCode::InvalidArgument);
    CHECK(rejected.Size() == 1 && rejected[0] == 7);
}

TEST(Terrain_EditDataFormatTruncatedAndTrailing) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytes(data, bytes));

    for (usize length = 0; length < bytes.Size(); ++length) {
        auto read = TerrainEditDataFormat::TryRead(Span<const uint8>(bytes.Data(), length));
        if (read || read.Error() != ErrorCode::CorruptData) {
            CHECK(false);
            break;
        }
    }

    REQUIRE(bytes.TryPushBack(uint8{0}));
    CHECK(ReadError(bytes) == ErrorCode::CorruptData);
}

TEST(Terrain_EditDataFormatRejectsHeader) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    Array<uint8> original(allocator);
    REQUIRE(WriteBytes(data, original));

    const auto mutated = [&](usize offset, uint8 value) noexcept {
        Array<uint8> copy(allocator);
        (void)copy.TryAppend(original.View());
        copy[offset] = value;
        return ReadError(copy);
    };

    CHECK(mutated(0, 'X') == ErrorCode::CorruptData);
    CHECK(mutated(3, 'd') == ErrorCode::CorruptData);
    CHECK(mutated(VersionOffset, 0) == ErrorCode::CorruptData);
    CHECK(mutated(VersionOffset, 2) == ErrorCode::Unsupported);
    CHECK(mutated(ReservedOffset, 1) == ErrorCode::CorruptData);
    CHECK(mutated(ComponentQuadsOffset, 8) == ErrorCode::CorruptData);
    CHECK(mutated(ComponentQuadsOffset + 3, 0x80) == ErrorCode::CorruptData);
    // 첫 layer의 표지 byte에 알 수 없는 bit.
    CHECK(mutated(FirstLayerOffset + GuidSize, 0x02) == ErrorCode::CorruptData);
}

TEST(Terrain_EditDataFormatRejectsDuplicateAndNullIds) {
    SystemAllocator allocator;
    auto created = TerrainComponentEditData::TryCreate(SmallComponentQuads);
    REQUIRE(created);
    TerrainComponentEditData& data = created.Value();
    REQUIRE(data.TryAddLayer(MakeGuid(1, 1)));
    REQUIRE(data.TryAddLayer(MakeGuid(2, 2)));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytes(data, bytes));
    REQUIRE(ReadError(bytes) == ErrorCode::None);

    // 두 번째 layer GUID를 첫 번째와 같게 고친다.
    const usize secondLayer = FirstLayerOffset + PlainLayerSize;
    for (usize index = 0; index < GuidSize; ++index) {
        bytes[secondLayer + index] = bytes[FirstLayerOffset + index];
    }

    CHECK(ReadError(bytes) == ErrorCode::CorruptData);

    // null layer GUID.
    for (usize index = 0; index < GuidSize; ++index) {
        bytes[FirstLayerOffset + index] = 0;
    }

    CHECK(ReadError(bytes) == ErrorCode::CorruptData);
}

} // namespace rocks::test::terrain_edit_data_format_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
