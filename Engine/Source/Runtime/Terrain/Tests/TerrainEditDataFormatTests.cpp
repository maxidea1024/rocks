// 편집 소스와 byte 형식 시험(Docs/Design/Terrain 2.3절, 12.1절 "저장"의 형식 부분, 10.1절 TN1a).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TestSupport/Test.h>

#include "TerrainEditDataOlderVersion.h"

namespace rocks::test::terrain_edit_data_format_tests_file {

namespace {

// 가장 작은 component(7 quad × subsection 1 — 정점 64개)다. 형식 시험은 이 크기로 모든 잘림을 본다.
constexpr int32 SmallComponentQuads = 7;
constexpr usize SmallVertexCount = 64;
// 앞부분 36 byte(마커 4·판 2·남은 병합 2·CSQ 4·지형 GUID 16·sectionBase 8)다.
constexpr usize HeaderSize = 36;
static_assert(HeaderSize == TerrainEditDataFormat::HeaderBytes);
constexpr usize VersionOffset = 4;
constexpr usize PendingOffset = 6;
constexpr usize ComponentQuadsOffset = 8;
constexpr usize OwnerOffset = 12;
constexpr usize FirstLayerOffset = HeaderSize + 4;
// edit layer 하나(height alpha·칠 layer 없음)의 byte 수다: GUID 16 + 마커 1 + 높이 2V + 칠 layer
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
        const TerrainNeighborEdge& a = left.neighborEdges.directions[direction];
        const TerrainNeighborEdge& b = right.neighborEdges.directions[direction];
        if (a.terrainGuid != b.terrainGuid || !SamePlane(a.heights, b.heights)) {
            return false;
        }
    }

    return SamePlane(left.merged.patches, right.merged.patches);
}

ContentHash MakeState(uint8 first) noexcept {
    ContentHash state;
    state.bytes[0] = first;
    state.bytes[ContentHash::Bytes - 1] = 1;
    return state;
}

// 저장하는 것만 견준다. 낡음은 까닭을 나누지 않는다.
bool SameBrushStages(const TerrainComponentEditData& left,
                     const TerrainComponentEditData& right) noexcept {
    const Array<TerrainBrushStageData>& a = left.merged.brushStages;
    const Array<TerrainBrushStageData>& b = right.merged.brushStages;
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index].layer != b[index].layer || a[index].heightState != b[index].heightState ||
            a[index].weightState != b[index].weightState ||
            a[index].heightInput != b[index].heightInput ||
            a[index].StaleKinds() != b[index].StaleKinds() ||
            !SamePlane(a[index].heights, b[index].heights) ||
            a[index].weights.Size() != b[index].weights.Size()) {
            return false;
        }

        for (usize entry = 0; entry < a[index].weights.Size(); ++entry) {
            const TerrainBrushStageWeights& first = a[index].weights[entry];
            const TerrainBrushStageWeights& second = b[index].weights[entry];
            if (first.layerInfo != second.layerInfo || first.input != second.input ||
                !SamePlane(first.weights, second.weights)) {
                return false;
            }
        }
    }

    return true;
}

// 순서에 맞는 패치 행 둘이다: 같은 레벨에서 높이를 바꾼 것과, 로드되지 않은 레벨에서 빠진 것.
bool AddAppliedPatches(TerrainComponentEditData& data) noexcept {
    TerrainAppliedPatch applied;
    applied.key = MakeGuid(30, 1);
    applied.layer = MakeGuid(31, 1);
    applied.heightState = MakeState(51);
    TerrainAppliedPatch missing;
    missing.key = MakeGuid(30, 2);
    missing.layer = MakeGuid(31, 2);
    missing.level = MakeAssetId(32, 1);
    missing.levelInstance = MakeGuid(33, 1);
    missing.weightState = MakeState(53);
    missing.missing = true;
    return data.merged.patches.TryPushBack(applied) && data.merged.patches.TryPushBack(missing);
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

// brush 결과 행 둘이다: 높이와 칠 layer 둘(뒤의 것은 입력과 같은 결과)을 바꾼 것과, 아직 결과 없이
// 높이가 낡은 것.
bool AddBrushStages(TerrainComponentEditData& data) noexcept {
    const usize count = data.VertexCount();
    TerrainBrushStageData done;
    done.layer = MakeGuid(40, 1);
    done.heightState = MakeState(61);
    done.weightState = MakeState(62);
    done.heightInput = MakeState(63);
    TerrainBrushStageWeights changed;
    changed.layerInfo = MakeAssetId(10, 2);
    changed.input = MakeState(64);
    TerrainBrushStageWeights same;
    same.layerInfo = MakeAssetId(10, 1);
    same.input = MakeState(65);
    TerrainBrushStageData waiting;
    waiting.layer = MakeGuid(40, 2);
    waiting.staleStates = TerrainMergeKind::Heightmap;
    return FillPlane16(done.heights, count, 67) && FillPlane16(done.inputHeights, count, 71) &&
           FillPlane8(changed.weights, count, 73) && FillPlane8(changed.inputWeights, count, 79) &&
           done.weights.TryPushBack(Move(changed)) && done.weights.TryPushBack(Move(same)) &&
           data.merged.brushStages.TryPushBack(Move(done)) &&
           data.merged.brushStages.TryPushBack(Move(waiting));
}

// 모든 선택 평면을 쓰는 편집 소스: layer 둘(하나는 height alpha), 칠 layer 셋(하나는 alpha),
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

    out.neighborEdges.directions[1].terrainGuid = MakeGuid(20, 1);
    out.neighborEdges.directions[4].terrainGuid = MakeGuid(20, 2);
    out.neighborEdges.directions[7].terrainGuid = MakeGuid(20, 3);
    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    return FillPlane16(out.neighborEdges.directions[1].heights, side, 41) &&
           FillPlane16(out.neighborEdges.directions[4].heights, side, 43) &&
           FillPlane16(out.neighborEdges.directions[7].heights, 1, 47);
}

// BuildFullEditData(7)의 판 5 byte 배치(스펙 2.3절)를 손으로 셈한 구간 시작이다.
constexpr usize Plane16Size = 2 * SmallVertexCount;
constexpr usize Plane8Size = SmallVertexCount;
constexpr usize EdgeSize = 2 * (SmallComponentQuads + 1);
constexpr usize BaseLayerOffset = FirstLayerOffset; // GUID (1, 2)
constexpr usize BaseWeightCountOffset = BaseLayerOffset + GuidSize + 1 + Plane16Size;
constexpr usize GrassOffset = BaseWeightCountOffset + 4;              // layerInfo (10, 1)
constexpr usize RockOffset = GrassOffset + GuidSize + 1 + Plane8Size; // layerInfo (10, 2)
constexpr usize TopLayerOffset = RockOffset + GuidSize + 1 + Plane8Size + Plane16Size;
constexpr usize TopWeightCountOffset = TopLayerOffset + GuidSize + 1 + 2 * Plane16Size;
constexpr usize SandOffset = TopWeightCountOffset + 4; // layerInfo (10, 3)
constexpr usize MergedOffset = SandOffset + GuidSize + 1 + Plane8Size;
constexpr usize MergedWeightCountOffset = MergedOffset + Plane16Size + 2 * Plane8Size;
constexpr usize MergedFirstOffset = MergedWeightCountOffset + 4; // layerInfo (10, 1)
constexpr usize MergedSecondOffset = MergedFirstOffset + GuidSize + Plane8Size;
constexpr usize NeighborMaskOffset = MergedSecondOffset + GuidSize + Plane8Size;
constexpr usize FirstEdgeOffset = NeighborMaskOffset + 1; // GUID (20, 1)
constexpr usize SecondEdgeOffset = FirstEdgeOffset + GuidSize + EdgeSize;
constexpr usize CornerEdgeOffset = SecondEdgeOffset + GuidSize + EdgeSize;
constexpr usize GrassFlagOffset = CornerEdgeOffset + GuidSize + 2;
constexpr usize PatchCountOffset = GrassFlagOffset + 1;
constexpr usize FirstPatchOffset = PatchCountOffset + 4;
// 패치 행 하나다: GUID 넷, 마커, 해시 둘.
constexpr usize PatchRowSize = 4 * GuidSize + 1 + 2 * ContentHash::Bytes;

// 패치가 없을 때의 brush 결과 자리다. 행 하나는 GUID, 마커, 해시 셋, 높이(있으면), 칠 layer 수와
// 칠 layer마다 GUID, 마커, 해시, weight(있으면)다.
constexpr usize StageCountOffset = FirstPatchOffset;
constexpr usize FirstStageOffset = StageCountOffset + 4;
constexpr usize StageHeightsOffset = GuidSize + 1 + 3 * ContentHash::Bytes;
constexpr usize StagePaintSize = GuidSize + 1 + ContentHash::Bytes;
constexpr usize FullSize = FirstStageOffset;

uint32 ReadU32At(const Array<uint8>& bytes, usize offset) noexcept {
    return static_cast<uint32>(bytes[offset]) | (static_cast<uint32>(bytes[offset + 1]) << 8) |
           (static_cast<uint32>(bytes[offset + 2]) << 16) |
           (static_cast<uint32>(bytes[offset + 3]) << 24);
}

uint64 ReadU64At(const Array<uint8>& bytes, usize offset) noexcept {
    return static_cast<uint64>(ReadU32At(bytes, offset)) |
           (static_cast<uint64>(ReadU32At(bytes, offset + 4)) << 32);
}

bool GuidAt(const Array<uint8>& bytes, usize offset, uint64 high, uint64 low) noexcept {
    return ReadU64At(bytes, offset) == high && ReadU64At(bytes, offset + 8) == low;
}

// offset부터 FillPlane16(count, seed)와 같은 little-endian 값이 있는지 본다.
bool Plane16At(const Array<uint8>& bytes, usize offset, usize count, uint32 seed) noexcept {
    for (usize index = 0; index < count; ++index) {
        const uint16 expected = static_cast<uint16>((index * 2654435761u + seed) & 0xffffu);
        const usize at = offset + index * 2;
        if (bytes[at] != (expected & 0xffu) || bytes[at + 1] != (expected >> 8)) {
            return false;
        }
    }

    return true;
}

bool Plane8At(const Array<uint8>& bytes, usize offset, usize count, uint32 seed) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (bytes[offset + index] != static_cast<uint8>((index * 40503u + seed) & 0xffu)) {
            return false;
        }
    }

    return true;
}

// 빈 편집 소스(layer·칠 layer·이웃 없음, 병합 평면 기본값)의 판 3 byte를 직접 만든다. CSQ와 정점
// 수를 따로 받아 "길이는 맞지만 CSQ만 허용 밖"인 입력을 만들 수 있다.
bool CraftEmptyEditData(int32 componentSizeQuads, usize vertexCount, Array<uint8>& out) noexcept {
    constexpr uint8 Magic[] = {'T', 'N', 'E', 'D'};
    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(Magic));
    writer.WriteU16LE(3);
    writer.WriteU16LE(0);
    writer.WriteU32LE(static_cast<uint32>(componentSizeQuads));
    writer.WriteU32LE(0);
    for (usize index = 0; index < vertexCount; ++index) {
        writer.WriteU16LE(TerrainHeightCodec::DefaultHeight);
    }

    for (usize index = 0; index < 2 * vertexCount; ++index) {
        writer.WriteU8(TerrainHeightCodec::DefaultNormal);
    }

    writer.WriteU32LE(0);
    writer.WriteU8(0);
    return static_cast<bool>(writer.Status());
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
        // 줄이 없는 방향에는 소스 지형도 없다. 줄이 있는데 소스를 모르는 것은 된다.
        TerrainComponentEditData data;
        REQUIRE(BuildFullEditData(SmallComponentQuads, data));
        data.neighborEdges.directions[1].terrainGuid = Guid{};
        CHECK(data.Validate());
        data.neighborEdges.directions[3].terrainGuid = MakeGuid(20, 4);
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
        data.neighborEdges.directions[3].Clear();
        CHECK(data.Validate());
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

// 판 8의 byte 배치: 헤더, 빈 layer 목록, 병합 평면, 칠 layer 수, 이웃 마커, grass map 마커, 패치
// 수, brush 결과 수.
TEST(Terrain_EditDataFormatLayout) {
    SystemAllocator allocator;
    auto created = TerrainComponentEditData::TryCreate(SmallComponentQuads);
    REQUIRE(created);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytes(created.Value(), bytes));
    constexpr usize MergedSize = 2 * SmallVertexCount + SmallVertexCount + SmallVertexCount;
    REQUIRE(bytes.Size() == HeaderSize + 4 + MergedSize + 4 + 1 + 1 + 4 + 4);
    CHECK(bytes[0] == 'T' && bytes[1] == 'N' && bytes[2] == 'E' && bytes[3] == 'D');
    CHECK(bytes[VersionOffset] == 8 && bytes[VersionOffset + 1] == 0);
    CHECK(bytes[PendingOffset] == 0 && bytes[PendingOffset + 1] == 0);
    CHECK(bytes[ComponentQuadsOffset] == SmallComponentQuads &&
          bytes[ComponentQuadsOffset + 1] == 0);
    // 병합 높이 32768 = 0x8000 little-endian.
    CHECK(bytes[FirstLayerOffset] == 0x00 && bytes[FirstLayerOffset + 1] == 0x80);
    // 이웃 마커, grass map 있음 마커, 패치 수, brush 결과 수다.
    CHECK(bytes[bytes.Size() - 10] == 0 && bytes[bytes.Size() - 9] == 0);
    CHECK(ReadU32At(bytes, bytes.Size() - 8) == 0);
    CHECK(ReadU32At(bytes, bytes.Size() - 4) == 0);

    // 이웃 마커는 있는 방향의 bit다.
    TerrainComponentEditData full;
    REQUIRE(BuildFullEditData(SmallComponentQuads, full));
    Array<uint8> fullBytes(allocator);
    REQUIRE(WriteBytes(full, fullBytes));
    REQUIRE(fullBytes.Size() > NeighborMaskOffset);
    CHECK(fullBytes[NeighborMaskOffset] == ((1u << 1) | (1u << 4) | (1u << 7)));
}

// 모든 구간의 byte 배치를 손으로 셈한 offset에 고정한다. 왕복 시험은 reader·writer가 같이 틀려도
// 지나므로 GUID high→low, 마커 뒤 평면, heights 뒤 heightAlpha, weights 뒤 alpha, normalX→normalY,
// 이웃 방향 순서를 여기서 따로 본다.
TEST(Terrain_EditDataFormatFullLayout) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytes(data, bytes));
    REQUIRE(bytes.Size() == FullSize);

    CHECK(ReadU32At(bytes, HeaderSize) == 2);
    CHECK(GuidAt(bytes, BaseLayerOffset, 1, 2));
    CHECK(bytes[BaseLayerOffset + GuidSize] == 0);
    CHECK(Plane16At(bytes, BaseLayerOffset + GuidSize + 1, SmallVertexCount, 11));
    CHECK(ReadU32At(bytes, BaseWeightCountOffset) == 2);
    CHECK(GuidAt(bytes, GrassOffset, 10, 1));
    CHECK(bytes[GrassOffset + GuidSize] == 0);
    CHECK(Plane8At(bytes, GrassOffset + GuidSize + 1, SmallVertexCount, 3));
    CHECK(GuidAt(bytes, RockOffset, 10, 2));
    CHECK(bytes[RockOffset + GuidSize] == 1);
    CHECK(Plane8At(bytes, RockOffset + GuidSize + 1, SmallVertexCount, 5));
    CHECK(Plane16At(bytes, RockOffset + GuidSize + 1 + Plane8Size, SmallVertexCount, 7));

    CHECK(GuidAt(bytes, TopLayerOffset, 3, 4));
    CHECK(bytes[TopLayerOffset + GuidSize] == 1);
    CHECK(Plane16At(bytes, TopLayerOffset + GuidSize + 1, SmallVertexCount, 13));
    CHECK(Plane16At(bytes, TopLayerOffset + GuidSize + 1 + Plane16Size, SmallVertexCount, 17));
    CHECK(ReadU32At(bytes, TopWeightCountOffset) == 1);
    CHECK(GuidAt(bytes, SandOffset, 10, 3));
    CHECK(bytes[SandOffset + GuidSize] == 0);
    CHECK(Plane8At(bytes, SandOffset + GuidSize + 1, SmallVertexCount, 19));

    CHECK(Plane16At(bytes, MergedOffset, SmallVertexCount, 23));
    CHECK(Plane8At(bytes, MergedOffset + Plane16Size, SmallVertexCount, 29));
    CHECK(Plane8At(bytes, MergedOffset + Plane16Size + Plane8Size, SmallVertexCount, 31));
    CHECK(ReadU32At(bytes, MergedWeightCountOffset) == 2);
    CHECK(GuidAt(bytes, MergedFirstOffset, 10, 1));
    CHECK(Plane8At(bytes, MergedFirstOffset + GuidSize, SmallVertexCount, 38));
    CHECK(GuidAt(bytes, MergedSecondOffset, 10, 2));
    CHECK(Plane8At(bytes, MergedSecondOffset + GuidSize, SmallVertexCount, 39));

    CHECK(bytes[NeighborMaskOffset] == ((1u << 1) | (1u << 4) | (1u << 7)));
    CHECK(GuidAt(bytes, FirstEdgeOffset, 20, 1));
    CHECK(Plane16At(bytes, FirstEdgeOffset + GuidSize, SmallComponentQuads + 1, 41));
    CHECK(GuidAt(bytes, SecondEdgeOffset, 20, 2));
    CHECK(Plane16At(bytes, SecondEdgeOffset + GuidSize, SmallComponentQuads + 1, 43));
    CHECK(GuidAt(bytes, CornerEdgeOffset, 20, 3));
    CHECK(Plane16At(bytes, CornerEdgeOffset + GuidSize, 1, 47));
    CHECK(bytes[GrassFlagOffset] == 0);
    CHECK(ReadU32At(bytes, PatchCountOffset) == 0);
    CHECK(ReadU32At(bytes, StageCountOffset) == 0);
}

// 적용한 패치의 배치와 왕복이다. 판 4에는 없으므로 빈 목록으로 읽는다.
TEST(Terrain_EditDataFormatPatches) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    REQUIRE(AddAppliedPatches(data));
    auto cloned = data.TryClone();
    REQUIRE(cloned && SameEditData(data, cloned.Value()));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytes(data, bytes));
    REQUIRE(bytes.Size() == FirstPatchOffset + 2 * PatchRowSize + 4);
    CHECK(ReadU32At(bytes, PatchCountOffset) == 2);
    const usize second = FirstPatchOffset + PatchRowSize;
    CHECK(GuidAt(bytes, second, 30, 2));
    CHECK(GuidAt(bytes, second + GuidSize, 31, 2));
    CHECK(GuidAt(bytes, second + 2 * GuidSize, 32, 1));
    CHECK(GuidAt(bytes, second + 3 * GuidSize, 33, 1));
    const usize flags = second + 4 * GuidSize;
    CHECK(bytes[flags] == 1 && bytes[flags - PatchRowSize] == 0);
    CHECK(bytes[flags + 1] == 0 && bytes[flags + 1 + ContentHash::Bytes] == 53);
    auto read = TerrainEditDataFormat::TryRead(bytes.View());
    REQUIRE(read);
    CHECK(SameEditData(data, read.Value()));

    const auto errorAfter = [&](usize offset, uint8 value) noexcept {
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(bytes.View())) {
            return ErrorCode::OutOfMemory;
        }

        copy[offset] = value;
        return ReadError(copy);
    };
    CHECK(errorAfter(flags, 2) == ErrorCode::CorruptData);
    // 빈 행: 빠진 행에서 마커와 상태를 모두 지운다.
    TerrainComponentEditData broken;
    REQUIRE(BuildFullEditData(SmallComponentQuads, broken));
    REQUIRE(AddAppliedPatches(broken));
    broken.merged.patches[1].missing = false;
    CHECK(broken.Validate());
    broken.merged.patches[1].weightState = ContentHash{};
    CHECK(broken.Validate().Error() == ErrorCode::InvalidArgument);
    // 같은 행이 둘이거나 순서가 어긋난다.
    broken.merged.patches[1] = broken.merged.patches[0];
    CHECK(broken.Validate().Error() == ErrorCode::InvalidArgument);
    broken.merged.patches[1].key = MakeGuid(29, 1);
    CHECK(broken.Validate().Error() == ErrorCode::InvalidArgument);
    broken.merged.patches[1].key = MakeGuid(30, 1);
    broken.merged.patches[1].level = MakeAssetId(1, 1);
    CHECK(broken.Validate());
    broken.merged.patches[1].layer = Guid{};
    CHECK(broken.Validate().Error() == ErrorCode::InvalidArgument);

    for (usize length = PatchCountOffset; length < bytes.Size(); ++length) {
        auto cut = TerrainEditDataFormat::TryRead(Span<const uint8>(bytes.Data(), length));
        if (cut || cut.Error() != ErrorCode::CorruptData) {
            CHECK(false);
            break;
        }
    }

    Array<uint8> older(allocator);
    REQUIRE(MakeOlderTerrainEditData(Span<const uint8>(bytes.Data(), PatchCountOffset), 4, older));
    auto old = TerrainEditDataFormat::TryRead(older.View());
    REQUIRE(old);
    CHECK(old.Value().merged.patches.IsEmpty());
    data.merged.patches.Clear();
    CHECK(SameEditData(data, old.Value()));
}

// brush 결과의 배치와 왕복이다. 입력 평면은 저장하지 않고, 낡은 까닭은 따로 돌아온다. 판 7에는
// 없으므로 빈 목록으로 읽는다.
TEST(Terrain_EditDataFormatBrushStages) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    REQUIRE(AddBrushStages(data));
    data.merged.brushStages[0].staleInputs = TerrainMergeKind::Weightmap;
    REQUIRE(data.Validate());
    auto cloned = data.TryClone();
    REQUIRE(cloned && SameBrushStages(data, cloned.Value()));
    const TerrainBrushStageData& copy = cloned.Value().merged.brushStages[0];
    CHECK(SamePlane(copy.inputHeights, data.merged.brushStages[0].inputHeights));
    CHECK(SamePlane(copy.weights[0].inputWeights,
                    data.merged.brushStages[0].weights[0].inputWeights));
    CHECK(copy.staleInputs == TerrainMergeKind::Weightmap);
    CHECK(copy.staleStates == TerrainMergeKind::None);

    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytes(data, bytes));
    constexpr usize FirstPaint = FirstStageOffset + StageHeightsOffset + Plane16Size + 4;
    constexpr usize SecondPaint = FirstPaint + StagePaintSize + Plane8Size;
    constexpr usize SecondStage = SecondPaint + StagePaintSize;
    REQUIRE(bytes.Size() == SecondStage + StageHeightsOffset + 4);
    CHECK(ReadU32At(bytes, StageCountOffset) == 2);
    CHECK(GuidAt(bytes, FirstStageOffset, 40, 1));
    constexpr usize FirstFlags = FirstStageOffset + GuidSize;
    // 높이 평면이 있고 weight의 입력이 낡았다.
    CHECK(bytes[FirstFlags] == 6);
    CHECK(bytes[FirstFlags + 1] == 61);
    CHECK(bytes[FirstFlags + 1 + ContentHash::Bytes] == 62);
    CHECK(bytes[FirstFlags + 1 + 2 * ContentHash::Bytes] == 63);
    CHECK(Plane16At(bytes, FirstStageOffset + StageHeightsOffset, SmallVertexCount, 67));
    CHECK(ReadU32At(bytes, FirstPaint - 4) == 2);
    CHECK(GuidAt(bytes, FirstPaint, 10, 2));
    CHECK(bytes[FirstPaint + GuidSize] == 1 && bytes[FirstPaint + GuidSize + 1] == 64);
    CHECK(Plane8At(bytes, FirstPaint + StagePaintSize, SmallVertexCount, 73));
    CHECK(GuidAt(bytes, SecondPaint, 10, 1));
    CHECK(bytes[SecondPaint + GuidSize] == 0 && bytes[SecondPaint + GuidSize + 1] == 65);
    CHECK(GuidAt(bytes, SecondStage, 40, 2));
    CHECK(bytes[SecondStage + GuidSize] == 8);
    CHECK(ReadU32At(bytes, SecondStage + StageHeightsOffset) == 0);

    auto read = TerrainEditDataFormat::TryRead(bytes.View());
    REQUIRE(read);
    CHECK(SameEditData(data, read.Value()));
    REQUIRE(SameBrushStages(data, read.Value()));
    const Array<TerrainBrushStageData>& stages = read.Value().merged.brushStages;
    CHECK(stages[0].inputHeights.IsEmpty() && stages[0].weights[0].inputWeights.IsEmpty());
    CHECK(stages[0].staleInputs == TerrainMergeKind::Weightmap);
    CHECK(stages[0].staleStates == TerrainMergeKind::None);
    CHECK(stages[1].staleInputs == TerrainMergeKind::None);
    CHECK(stages[1].staleStates == TerrainMergeKind::Heightmap);
    Array<uint8> again(allocator);
    REQUIRE(WriteBytes(read.Value(), again));
    CHECK(SamePlane(bytes, again));

    const auto errorAfter = [&](usize offset, uint8 value) noexcept {
        Array<uint8> changed(allocator);
        if (!changed.TryAppend(bytes.View())) {
            return ErrorCode::OutOfMemory;
        }

        changed[offset] = value;
        return ReadError(changed);
    };
    CHECK(errorAfter(FirstFlags, 31) == ErrorCode::None);
    CHECK(errorAfter(FirstFlags, 38) == ErrorCode::CorruptData);
    CHECK(errorAfter(FirstPaint + GuidSize, 3) == ErrorCode::CorruptData);
    // 둘째 행이 비었다, 두 행의 layer가 같다, 칠 layer가 겹친다. GUID의 낮은 쪽이 다르다.
    CHECK(errorAfter(SecondStage + GuidSize, 0) == ErrorCode::CorruptData);
    CHECK(errorAfter(SecondStage + 8, 1) == ErrorCode::CorruptData);
    CHECK(errorAfter(SecondPaint + 8, 2) == ErrorCode::CorruptData);
    CHECK(errorAfter(SecondPaint + 8, 7) == ErrorCode::None);

    for (usize length = StageCountOffset; length < bytes.Size(); ++length) {
        auto cut = TerrainEditDataFormat::TryRead(Span<const uint8>(bytes.Data(), length));
        if (cut || cut.Error() != ErrorCode::CorruptData) {
            CHECK(false);
            break;
        }
    }

    // 판 7은 brush 결과의 수까지 없다.
    Array<uint8> older(allocator);
    REQUIRE(older.TryAppend(Span<const uint8>(bytes.Data(), StageCountOffset)));
    older[VersionOffset] = 7;
    auto old = TerrainEditDataFormat::TryRead(older.View());
    REQUIRE(old);
    CHECK(SameEditData(data, old.Value()));
    CHECK(old.Value().merged.brushStages.IsEmpty());
}

// 어긋난 brush 결과는 쓰지 않는다.
TEST(Terrain_EditDataBrushStageRules) {
    const auto errorAfter = [](auto&& change) noexcept {
        TerrainComponentEditData data;
        if (!BuildFullEditData(SmallComponentQuads, data) || !AddBrushStages(data)) {
            return ErrorCode::OutOfMemory;
        }

        change(data.merged.brushStages[0], data.merged.brushStages[1]);
        auto valid = data.Validate();
        return valid ? ErrorCode::None : valid.Error();
    };
    using Row = TerrainBrushStageData;
    CHECK(errorAfter([](Row&, Row&) noexcept {}) == ErrorCode::None);
    CHECK(errorAfter([](Row& done, Row&) noexcept { done.layer = Guid{}; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row& waiting) noexcept { waiting.layer = done.layer; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row&) noexcept { done.layer = MakeGuid(41, 1); }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row&, Row& waiting) noexcept {
              waiting.staleStates = TerrainMergeKind::None;
          }) == ErrorCode::InvalidArgument);
    // 충돌은 brush의 결과가 아니다.
    CHECK(errorAfter([](Row&, Row& waiting) noexcept {
              waiting.staleInputs = TerrainMergeKind::Collision;
          }) == ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row&) noexcept { (void)done.heights.TryResize(3); }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row&) noexcept { (void)done.inputHeights.TryResize(3); }) ==
          ErrorCode::InvalidArgument);
    // 평면이 빈 것은 입력과 같은 결과다.
    CHECK(errorAfter([](Row& done, Row&) noexcept { done.heights.Clear(); }) == ErrorCode::None);
    // 상태가 없으면 결과도 없다.
    CHECK(errorAfter([](Row& done, Row&) noexcept { done.heightState = ContentHash{}; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row&) noexcept { done.weightState = ContentHash{}; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row&) noexcept { done.weights[0].layerInfo = AssetId{}; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row&) noexcept {
              done.weights[0].layerInfo = done.weights[1].layerInfo;
          }) == ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row&) noexcept {
              (void)done.weights[0].weights.TryResize(3);
          }) == ErrorCode::InvalidArgument);
    CHECK(errorAfter([](Row& done, Row&) noexcept {
              (void)done.weights[0].inputWeights.TryResize(3);
          }) == ErrorCode::InvalidArgument);
}

// 판 2에는 줄의 소스 지형이 없다. 줄은 읽고 소스는 모름(null)으로 둔다.
TEST(Terrain_EditDataFormatReadsVersion2Edges) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBytes(data, bytes));
    REQUIRE(bytes.Size() == FullSize);

    Array<uint8> cut(allocator);
    REQUIRE(cut.TryAppend(Span<const uint8>(bytes.Data(), FirstEdgeOffset)));
    REQUIRE(cut.TryAppend(Span<const uint8>(bytes.Data() + FirstEdgeOffset + GuidSize, EdgeSize)));
    REQUIRE(cut.TryAppend(Span<const uint8>(bytes.Data() + SecondEdgeOffset + GuidSize, EdgeSize)));
    REQUIRE(cut.TryAppend(Span<const uint8>(bytes.Data() + CornerEdgeOffset + GuidSize, 2)));
    // 이웃의 GUID를 남긴 byte는 길이가 맞지 않는다.
    Array<uint8> older(allocator);
    REQUIRE(MakeOlderTerrainEditData(Span<const uint8>(bytes.Data(), GrassFlagOffset), 2, older));
    CHECK(ReadError(older) == ErrorCode::CorruptData);
    REQUIRE(MakeOlderTerrainEditData(cut.View(), 2, older));
    auto read = TerrainEditDataFormat::TryRead(older.View());
    REQUIRE(read);
    CHECK(!SameEditData(data, read.Value()));
    for (TerrainNeighborEdge& edge : data.neighborEdges.directions) {
        edge.terrainGuid = Guid{};
    }

    CHECK(SameEditData(data, read.Value()));
}

// 주인은 앞에 있고 앞부분만으로 읽는다. 편집 소스의 값에는 들지 않는다.
TEST(Terrain_EditDataFormatOwner) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    TerrainEditDataOwner owner;
    owner.terrainGuid = MakeGuid(61, 62);
    owner.sectionBase = IntVec2(-14, 7);
    Array<uint8> bytes(allocator);
    REQUIRE(TerrainEditDataFormat::TryWrite(data, bytes, TerrainMergeKind::Heightmap, owner));
    REQUIRE(bytes.Size() == FullSize);
    CHECK(GuidAt(bytes, OwnerOffset, 61, 62));
    CHECK(ReadU32At(bytes, OwnerOffset + GuidSize) == static_cast<uint32>(-14));
    CHECK(ReadU32At(bytes, OwnerOffset + GuidSize + 4) == 7);

    auto read = TerrainEditDataFormat::TryReadHeader(Span<const uint8>(bytes.Data(), HeaderSize));
    REQUIRE(read);
    CHECK(read.Value().owner == owner);
    CHECK(read.Value().componentSizeQuads == data.componentSizeQuads);
    auto whole = TerrainEditDataFormat::TryRead(bytes.View());
    REQUIRE(whole);
    CHECK(SameEditData(data, whole.Value()));

    // 주인을 주지 않은 byte는 앞의 주인만 다르다.
    Array<uint8> unowned(allocator);
    REQUIRE(TerrainEditDataFormat::TryWrite(data, unowned, TerrainMergeKind::Heightmap));
    REQUIRE(unowned.Size() == bytes.Size());
    auto none = TerrainEditDataFormat::TryReadHeader(unowned.View());
    REQUIRE(none);
    CHECK(none.Value().owner == TerrainEditDataOwner{});
    bool isSameBody = true;
    for (usize index = 0; index < bytes.Size(); ++index) {
        const bool isOwner = index >= OwnerOffset && index < HeaderSize;
        isSameBody = isSameBody && (isOwner || bytes[index] == unowned[index]);
    }

    CHECK(isSameBody);

    // 앞선 판에는 주인이 없다. 뒤는 보지 않는다.
    Array<uint8> older(allocator);
    REQUIRE(MakeOlderTerrainEditData(Span<const uint8>(bytes.Data(), HeaderSize), 6, older));
    auto unknown = TerrainEditDataFormat::TryReadHeader(older.View());
    REQUIRE(unknown);
    CHECK(unknown.Value().owner == TerrainEditDataOwner{});
    CHECK(unknown.Value().componentSizeQuads == data.componentSizeQuads);
    REQUIRE(MakeOlderTerrainEditData(Span<const uint8>(bytes.Data(), StageCountOffset), 6, older));
    auto olderRead = TerrainEditDataFormat::TryRead(older.View());
    REQUIRE(olderRead);
    CHECK(SameEditData(data, olderRead.Value()));
    CHECK(olderRead.Value().merged.pending == TerrainMergeKind::Heightmap);

    const auto headerError = [&](usize length) noexcept {
        auto result = TerrainEditDataFormat::TryReadHeader(Span<const uint8>(bytes.Data(), length));
        return result ? ErrorCode::None : result.Error();
    };
    for (usize length = 0; length < HeaderSize; ++length) {
        CHECK(headerError(length) == ErrorCode::CorruptData);
    }

    bytes[VersionOffset] = static_cast<uint8>(TerrainEditDataFormat::Version + 1);
    CHECK(headerError(HeaderSize) == ErrorCode::Unsupported);
    bytes[VersionOffset] = static_cast<uint8>(TerrainEditDataFormat::Version);
    bytes[0] = 'X';
    CHECK(headerError(HeaderSize) == ErrorCode::CorruptData);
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
        if (!copy.TryAppend(original.View())) {
            return ErrorCode::OutOfMemory;
        }

        copy[offset] = value;
        return ReadError(copy);
    };

    CHECK(mutated(0, 'X') == ErrorCode::CorruptData);
    CHECK(mutated(3, 'd') == ErrorCode::CorruptData);
    CHECK(mutated(VersionOffset, 0) == ErrorCode::CorruptData);
    CHECK(mutated(VersionOffset, static_cast<uint8>(TerrainEditDataFormat::Version + 1)) ==
          ErrorCode::Unsupported);
    CHECK(mutated(PendingOffset, 8) == ErrorCode::CorruptData);
    CHECK(mutated(PendingOffset + 1, 1) == ErrorCode::CorruptData);
    CHECK(mutated(ComponentQuadsOffset + 3, 0x80) == ErrorCode::CorruptData);
    // 첫 layer의 마커 byte, 칠 layer(grass)의 마커 byte에 알 수 없는 bit.
    CHECK(mutated(FirstLayerOffset + GuidSize, 0x02) == ErrorCode::CorruptData);
    CHECK(mutated(GrassOffset + GuidSize, 0x02) == ErrorCode::CorruptData);
    CHECK(mutated(GrassFlagOffset, 2) == ErrorCode::CorruptData);
}

// 남은 병합은 값과 인자를 합쳐 적고 그대로 읽는다. 모르는 마커는 쓰기도 거부한다.
TEST(Terrain_EditDataFormatPending) {
    SystemAllocator allocator;
    auto created = TerrainComponentEditData::TryCreate(SmallComponentQuads);
    REQUIRE(created);
    TerrainComponentEditData& data = created.Value();
    CHECK(data.merged.pending == TerrainMergeKind::None);
    data.merged.pending = TerrainMergeKind::Weightmap;
    Array<uint8> bytes(allocator);
    REQUIRE(TerrainEditDataFormat::TryWrite(data, bytes, TerrainMergeKind::Collision));
    CHECK(bytes[PendingOffset] == 6 && bytes[PendingOffset + 1] == 0);
    auto read = TerrainEditDataFormat::TryRead(bytes.View());
    REQUIRE(read);
    CHECK(read.Value().merged.pending ==
          (TerrainMergeKind::Weightmap | TerrainMergeKind::Collision));

    data.merged.pending = static_cast<TerrainMergeKind>(8);
    Array<uint8> refused(allocator);
    CHECK(TerrainEditDataFormat::TryWrite(data, refused).Error() == ErrorCode::InvalidArgument);
    CHECK(refused.IsEmpty());
}

// 길이가 정점 수와 맞아도 허용 밖 CSQ(8 — 정점 81개)면 CorruptData다. 같은 방식으로 만든 CSQ 7은
// 읽혀서 만든 byte 자체가 맞는다는 것을 보인다.
TEST(Terrain_EditDataFormatRejectsComponentSize) {
    SystemAllocator allocator;
    Array<uint8> valid(allocator);
    REQUIRE(CraftEmptyEditData(SmallComponentQuads, SmallVertexCount, valid));
    CHECK(ReadError(valid) == ErrorCode::None);

    constexpr int32 InvalidQuads = 8;
    constexpr usize InvalidVertexCount = 81;
    Array<uint8> invalid(allocator);
    REQUIRE(CraftEmptyEditData(InvalidQuads, InvalidVertexCount, invalid));
    CHECK(ReadError(invalid) == ErrorCode::CorruptData);
}

// layer 안·병합 결과 안 layerInfo의 null·겹침은 CorruptData, 다른 layer끼리 같은 layerInfo는 정상.
TEST(Terrain_EditDataFormatLayerInfoRules) {
    SystemAllocator allocator;
    TerrainComponentEditData data;
    REQUIRE(BuildFullEditData(SmallComponentQuads, data));
    Array<uint8> original(allocator);
    REQUIRE(WriteBytes(data, original));
    REQUIRE(ReadError(original) == ErrorCode::None);

    const auto copyGuid = [&](usize from, usize to) noexcept {
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(original.View())) {
            return ErrorCode::OutOfMemory;
        }

        for (usize index = 0; index < GuidSize; ++index) {
            copy[to + index] = original[from + index];
        }

        return ReadError(copy);
    };

    // 같은 layer 안 겹침: rock을 grass와 같게.
    CHECK(copyGuid(GrassOffset, RockOffset) == ErrorCode::CorruptData);
    // 병합 결과 안 겹침.
    CHECK(copyGuid(MergedFirstOffset, MergedSecondOffset) == ErrorCode::CorruptData);
    // 다른 layer끼리는 같아도 된다: 위 layer의 sand를 아래 layer의 grass와 같게.
    CHECK(copyGuid(GrassOffset, SandOffset) == ErrorCode::None);

    // null layerInfo(칠 layer·병합 칠 layer).
    for (const usize offset : {GrassOffset, MergedSecondOffset}) {
        Array<uint8> copy(allocator);
        REQUIRE(copy.TryAppend(original.View()));
        for (usize index = 0; index < GuidSize; ++index) {
            copy[offset + index] = 0;
        }

        CHECK(ReadError(copy) == ErrorCode::CorruptData);
    }
}

// 기본 생성 객체(CSQ 0)에는 layer를 더할 수 없다.
TEST(Terrain_EditDataAddLayerNeedsSize) {
    TerrainComponentEditData empty;
    auto added = empty.TryAddLayer(MakeGuid(1, 1));
    CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
    CHECK(empty.layers.IsEmpty());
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
