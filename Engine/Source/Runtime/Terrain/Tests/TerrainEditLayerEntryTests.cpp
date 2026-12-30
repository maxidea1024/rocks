// component 편집 원천의 edit layer 항목 빼기·자리 넣기·깊은 복사 시험이다(Docs/Design/Terrain 5.5절
// TN2d2 — layer 항목 기록과 멱등 되돌림의 바탕): 뺀 항목은 같은 자리로 돌아가 byte가 같다, 없는
// 항목·잘못된 자리·평면 길이·겹친 GUID는 아무것도 바꾸지 않고 거부, 복사본은 원본과 저장소를
// 나눠 쓰지 않는다.
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Edit/TerrainComponentEditData.h>
#endif

namespace rocks::test::terrain_edit_layer_entry_tests_file {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr int32 EntryComponentQuads = 7;
constexpr uint16 EntryHeight = 40000;
constexpr uint16 EntryAlpha = 0x8001;
constexpr uint8 EntryWeight = 200;
constexpr usize EntryLayerCount = 3;

Guid EntryGuid(uint64 low) noexcept {
    Guid value;
    value.high = 0x454e;
    value.low = low;
    return value;
}

AssetId EntryInfo() noexcept {
    return AssetId{EntryGuid(0x1f0)};
}

// layer 셋(1·2·3)을 두고 가운데 layer에 alpha·weight 평면을 채운다.
Result<TerrainComponentEditData> EntryMakeData() noexcept {
    auto created = TerrainComponentEditData::TryCreate(EntryComponentQuads);
    if (!created) {
        return created;
    }

    TerrainComponentEditData& data = created.Value();
    for (usize index = 0; index < EntryLayerCount; ++index) {
        if (auto added = data.TryAddLayer(EntryGuid(index + 1)); !added) {
            return Result<TerrainComponentEditData>::Failure(added.Error());
        }
    }

    TerrainEditLayerData& middle = data.layers[1];
    middle.heights[0] = EntryHeight;
    if (auto resized = middle.heightAlpha.TryResize(data.VertexCount()); !resized) {
        return Result<TerrainComponentEditData>::Failure(resized.Error());
    }

    middle.heightAlpha[1] = EntryAlpha;
    auto weights = middle.TryAddWeights(EntryInfo(), data.VertexCount());
    if (!weights) {
        return Result<TerrainComponentEditData>::Failure(weights.Error());
    }

    weights.Value()->weights[2] = EntryWeight;
    return created;
}

bool EntrySameLayer(const TerrainEditLayerData& left, const TerrainEditLayerData& right) noexcept {
    if (left.layerGuid != right.layerGuid || left.heights.Size() != right.heights.Size() ||
        left.heightAlpha.Size() != right.heightAlpha.Size() ||
        left.weights.Size() != right.weights.Size()) {
        return false;
    }

    for (usize index = 0; index < left.heights.Size(); ++index) {
        if (left.heights[index] != right.heights[index]) {
            return false;
        }
    }

    for (usize index = 0; index < left.heightAlpha.Size(); ++index) {
        if (left.heightAlpha[index] != right.heightAlpha[index]) {
            return false;
        }
    }

    for (usize entry = 0; entry < left.weights.Size(); ++entry) {
        const TerrainEditLayerWeights& a = left.weights[entry];
        const TerrainEditLayerWeights& b = right.weights[entry];
        if (a.layerInfo != b.layerInfo || a.weights.Size() != b.weights.Size() ||
            a.alpha.Size() != b.alpha.Size()) {
            return false;
        }

        for (usize index = 0; index < a.weights.Size(); ++index) {
            if (a.weights[index] != b.weights[index]) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

// 가운데 항목을 빼면 뒤가 당겨지고, 같은 자리에 넣으면 순서와 byte가 처음과 같다.
TEST(Terrain_EditLayerEntryRemoveAndRestore) {
    auto created = EntryMakeData();
    REQUIRE(created);
    TerrainComponentEditData& data = created.Value();
    auto original = data.layers[1].TryClone();
    REQUIRE(original);

    auto position = data.FindLayerIndex(EntryGuid(2));
    REQUIRE(position);
    CHECK(position.Value() == 1);
    auto removed = data.TryRemoveLayer(EntryGuid(2));
    REQUIRE(removed);
    CHECK(EntrySameLayer(removed.Value(), original.Value()));
    REQUIRE(data.layers.Size() == EntryLayerCount - 1);
    CHECK(data.layers[0].layerGuid == EntryGuid(1) && data.layers[1].layerGuid == EntryGuid(3));
    CHECK(data.FindLayer(EntryGuid(2)) == nullptr);
    CHECK(data.FindLayerIndex(EntryGuid(2)).Error() == ErrorCode::NotFound);

    auto restored = data.TryInsertLayer(position.Value(), Move(removed.Value()));
    REQUIRE(restored);
    CHECK(restored.Value() == &data.layers[1]);
    REQUIRE(data.layers.Size() == EntryLayerCount);
    for (usize index = 0; index < EntryLayerCount; ++index) {
        CHECK(data.layers[index].layerGuid == EntryGuid(index + 1));
    }

    CHECK(EntrySameLayer(data.layers[1], original.Value()));
    CHECK(data.Validate());

    // 끝 자리(layers 수)에도 넣는다.
    auto last = data.TryRemoveLayer(EntryGuid(3));
    REQUIRE(last);
    REQUIRE(data.TryInsertLayer(data.layers.Size(), Move(last.Value())));
    CHECK(data.layers[EntryLayerCount - 1].layerGuid == EntryGuid(3));
}

// 거부는 아무것도 바꾸지 않는다: 없는 항목 NotFound, 자리 넘침·null GUID·평면 길이는
// InvalidArgument, 같은 GUID는 AlreadyExists.
TEST(Terrain_EditLayerEntryRejects) {
    auto created = EntryMakeData();
    REQUIRE(created);
    TerrainComponentEditData& data = created.Value();
    CHECK(data.TryRemoveLayer(EntryGuid(9)).Error() == ErrorCode::NotFound);
    CHECK(data.layers.Size() == EntryLayerCount);

    auto spare = data.layers[0].TryClone();
    REQUIRE(spare);
    spare.Value().layerGuid = EntryGuid(9);
    auto beyond = spare.Value().TryClone();
    REQUIRE(beyond);
    CHECK(data.TryInsertLayer(EntryLayerCount + 1, Move(beyond.Value())).Error() ==
          ErrorCode::InvalidArgument);

    auto nullGuid = spare.Value().TryClone();
    REQUIRE(nullGuid);
    nullGuid.Value().layerGuid = Guid{};
    CHECK(data.TryInsertLayer(0, Move(nullGuid.Value())).Error() == ErrorCode::InvalidArgument);

    auto shortPlane = spare.Value().TryClone();
    REQUIRE(shortPlane);
    REQUIRE(shortPlane.Value().heights.TryResize(data.VertexCount() - 1));
    CHECK(data.TryInsertLayer(0, Move(shortPlane.Value())).Error() == ErrorCode::InvalidArgument);

    auto shortAlpha = spare.Value().TryClone();
    REQUIRE(shortAlpha);
    REQUIRE(shortAlpha.Value().heightAlpha.TryResize(1));
    CHECK(data.TryInsertLayer(0, Move(shortAlpha.Value())).Error() == ErrorCode::InvalidArgument);

    auto shortWeights = data.layers[1].TryClone();
    REQUIRE(shortWeights);
    shortWeights.Value().layerGuid = EntryGuid(9);
    REQUIRE(shortWeights.Value().weights[0].weights.TryResize(1));
    CHECK(data.TryInsertLayer(0, Move(shortWeights.Value())).Error() == ErrorCode::InvalidArgument);

    auto duplicate = data.layers[2].TryClone();
    REQUIRE(duplicate);
    CHECK(data.TryInsertLayer(0, Move(duplicate.Value())).Error() == ErrorCode::AlreadyExists);
    REQUIRE(data.layers.Size() == EntryLayerCount);
    for (usize index = 0; index < EntryLayerCount; ++index) {
        CHECK(data.layers[index].layerGuid == EntryGuid(index + 1));
    }

    CHECK(data.Validate());
}

// 복사본은 원본과 저장소를 나눠 쓰지 않는다(복사본을 고쳐도 원본은 그대로).
TEST(Terrain_EditLayerDataClone) {
    auto created = EntryMakeData();
    REQUIRE(created);
    const TerrainEditLayerData& source = created.Value().layers[1];
    auto copy = source.TryClone();
    REQUIRE(copy);
    CHECK(EntrySameLayer(copy.Value(), source));
    CHECK(copy.Value().heights.Data() != source.heights.Data());
    CHECK(copy.Value().weights[0].weights.Data() != source.weights[0].weights.Data());
    copy.Value().heights[0] = 0;
    copy.Value().weights[0].weights[2] = 0;
    CHECK(source.heights[0] == EntryHeight);
    CHECK(source.weights[0].weights[2] == EntryWeight);
    CHECK(source.heightAlpha[1] == EntryAlpha && copy.Value().heightAlpha[1] == EntryAlpha);
}
#endif

} // namespace rocks::test::terrain_edit_layer_entry_tests_file
