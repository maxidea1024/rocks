#include "VdbTestFiles.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 공식 OpenVDB 13.0.0이 쓴 파일을 읽어 그 라이브러리가 읽은 값과
// 대조한다(Docs/Design/Renderer 48.11절 9 SVT5a). 자료는 Tools/VdbGolden이 만든다. 값·범위·변환은
// bit까지 같아야 한다.
using namespace rocks;
namespace vdb_golden_tests_file {

namespace {

// 좌표와 값 하나다. tile이면 size가 변 길이, voxel이면 1이다.
struct ActiveValue {
    IntVec3 position;
    int32 size = 1;
    float value[VdbMaxComponents] = {};

    friend bool operator==(const ActiveValue&, const ActiveValue&) noexcept = default;
};

bool ComesBefore(const ActiveValue& left, const ActiveValue& right) noexcept {
    if (left.position.x != right.position.x) {
        return left.position.x < right.position.x;
    }

    return left.position.y != right.position.y ? left.position.y < right.position.y
                                               : left.position.z < right.position.z;
}

IntVec3 ReadPosition(ByteReader& reader) noexcept {
    IntVec3 position;
    position.x = reader.ReadLittleEndian<int32>();
    position.y = reader.ReadLittleEndian<int32>();
    position.z = reader.ReadLittleEndian<int32>();
    return position;
}

bool ReadGoldenValues(ByteReader& reader, uint32 count, uint32 components, bool tiles,
                      Array<ActiveValue>& out) noexcept {
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        ActiveValue item;
        item.position = ReadPosition(reader);
        item.size = tiles ? reader.ReadLittleEndian<int32>() : 1;
        for (uint32 component = 0; component < components; ++component) {
            item.value[component] = reader.ReadF32LE();
        }

        if (!out.TryPushBack(item)) {
            return false;
        }
    }

    algo::Sort(out.View(), &ComesBefore);
    return !reader.Failed();
}

bool CollectVoxels(const VdbGrid& grid, uint32 components, Array<ActiveValue>& out) noexcept {
    usize expected = 0;
    for (const VdbLeaf& leaf : grid.leaves) {
        if (leaf.firstValue != expected) {
            return false;
        }

        const float* value = grid.values.Data() + leaf.firstValue;
        for (uint32 voxel = 0; voxel < VdbLeafVoxels; ++voxel) {
            if (!leaf.IsActive(voxel)) {
                continue;
            }

            ActiveValue item;
            item.position = leaf.VoxelPosition(voxel);
            for (uint32 component = 0; component < components; ++component) {
                item.value[component] = value[component];
            }

            value += components;
            expected += components;
            if (!out.TryPushBack(item)) {
                return false;
            }
        }
    }

    algo::Sort(out.View(), &ComesBefore);
    return expected == grid.values.Size();
}

bool CollectTiles(const VdbGrid& grid, Array<ActiveValue>& out) noexcept {
    for (const VdbTile& tile : grid.tiles) {
        ActiveValue item;
        item.position = tile.origin;
        item.size = tile.size;
        for (uint32 component = 0; component < VdbMaxComponents; ++component) {
            item.value[component] = tile.value[component];
        }

        if (!out.TryPushBack(item)) {
            return false;
        }
    }

    algo::Sort(out.View(), &ComesBefore);
    return true;
}

bool SameValues(const Array<ActiveValue>& left, const Array<ActiveValue>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// 파일의 grid를 golden과 대조한다. readable보다 뒤의 grid는 읽을 수 없어야 한다(스트림 파일).
void CompareWithGolden(StringView fileName, StringView goldenName,
                       usize readable = NumericLimits<usize>::Max()) noexcept {
    SystemAllocator allocator;
    {
        Array<uint8> bytes(allocator);
        Array<uint8> golden(allocator);
        REQUIRE(vdb_test::LoadFixture(fileName, bytes));
        REQUIRE(vdb_test::LoadFixture(goldenName, golden));
        auto opened = VdbFile::Open(allocator, bytes.View());
        REQUIRE(opened);
        const VdbFile& file = opened.Value();
        CHECK(!file.IsNewerVersion());

        ByteReader reader(golden.View());
        REQUIRE(reader.ReadU32LE() == file.Grids().Size());
        VdbGrid grid(allocator);
        for (usize index = 0; index < file.Grids().Size(); ++index) {
            const VdbGridInfo& info = file.Grids()[index];
            const uint32 components = reader.ReadU32LE();
            if (components == 0) {
                CHECK(!info.supported && !file.ReadGrid(index, grid) && !file.ReadBounds(index));
                continue;
            }

            float background[VdbMaxComponents];
            for (float& value : background) {
                value = reader.ReadF32LE();
            }

            Mat4d transform;
            for (double& element : transform.m) {
                element = reader.ReadF64LE();
            }

            VdbBounds bounds;
            bounds.minimum = ReadPosition(reader);
            bounds.maximum = ReadPosition(reader);
            const uint32 voxelCount = reader.ReadU32LE();
            const uint32 tileCount = reader.ReadU32LE();
            Array<ActiveValue> expectedVoxels(allocator);
            Array<ActiveValue> expectedTiles(allocator);
            REQUIRE(ReadGoldenValues(reader, voxelCount, components, false, expectedVoxels));
            REQUIRE(ReadGoldenValues(reader, tileCount, components, true, expectedTiles));

            // 절두체 변환과 스트림에서 닿지 못하는 grid다.
            if (!info.supported) {
                CHECK(index >= readable || info.name == "frustum");
                CHECK(file.ReadGrid(index, grid).Error() == ErrorCode::Unsupported);
                continue;
            }

            CHECK(index < readable && info.componentCount == components);
            for (uint32 component = 0; component < VdbMaxComponents; ++component) {
                CHECK(info.background[component] == background[component]);
            }

            for (uint32 element = 0; element < 16; ++element) {
                CHECK(info.transform.m[element] == transform.m[element]);
            }

            auto onlyBounds = file.ReadBounds(index);
            REQUIRE(onlyBounds);
            CHECK(onlyBounds.Value() == bounds);
            REQUIRE(file.ReadGrid(index, grid));
            CHECK(grid.bounds == bounds && grid.bounds.IsEmpty() == (voxelCount + tileCount == 0));

            Array<ActiveValue> voxels(allocator);
            Array<ActiveValue> tiles(allocator);
            CHECK(CollectVoxels(grid, components, voxels) && SameValues(voxels, expectedVoxels));
            CHECK(CollectTiles(grid, tiles) && SameValues(tiles, expectedTiles));
        }

        CHECK(reader.AtEnd());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

void CheckNames(StringView fileName, Span<const StringView> names) noexcept {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(vdb_test::LoadFixture(fileName, bytes));
    auto opened = VdbFile::Open(allocator, bytes.View());
    REQUIRE(opened);
    const Span<const VdbGridInfo> grids = opened.Value().Grids();
    REQUIRE(grids.Size() == names.Size());
    for (usize index = 0; index < names.Size(); ++index) {
        CHECK(grids[index].name == names[index]);
    }
}

} // namespace

// 값 타입 아홉(half·float·double, 1–4성분)과 압축 여섯(없음·ZIP·Blosc × mask 압축)이다.
TEST(Vdb_ValueTypesAndCompression) {
    for (const StringView name :
         {StringView("TypesNone.vdb"), StringView("TypesZip.vdb"), StringView("TypesBlosc.vdb"),
          StringView("TypesNoneMask.vdb"), StringView("TypesZipMask.vdb"),
          StringView("TypesBloscMask.vdb")}) {
        CompareWithGolden(name, "Types.golden");
    }
}

// half로 저장한 파일이다. 자료의 값이 half로 정확히 담기므로 golden이 같다.
TEST(Vdb_SavedAsHalf) {
    for (const StringView name :
         {StringView("HalfSavedNone.vdb"), StringView("HalfSavedZipMask.vdb"),
          StringView("HalfSavedBloscMask.vdb")}) {
        CompareWithGolden(name, "Types.golden");
    }
}

// 비활성 값을 저장하는 방법 일곱이 leaf마다 하나씩 나온다.
TEST(Vdb_InactiveValueStorage) {
    CompareWithGolden("Inactive.vdb", "Inactive.golden");
    CompareWithGolden("InactiveRaw.vdb", "Inactive.golden");
}

// 저장 폭이 다른 grid(double·벡터, 각각 그대로와 half로 저장)의 비활성 값과 tile이다. 비활성
// 값·배경값·root tile은 half로 저장해도 전체 폭이고, mask 압축이 없으면 tile 값은 자리마다 있다.
// 스트림은 앞 grid를 모두 훑어야 뒤 grid의 위치를 안다.
TEST(Vdb_StorageWidths) {
    for (const StringView name :
         {StringView("WidthsNone.vdb"), StringView("WidthsZip.vdb"),
          StringView("WidthsNoneMask.vdb"), StringView("WidthsBloscMask.vdb"),
          StringView("WidthsStream.vdb")}) {
        CompareWithGolden(name, "Widths.golden");
    }
}

// 변 8·128·4096의 active tile과 active가 아닌 tile이다.
TEST(Vdb_Tiles) {
    CompareWithGolden("Tiles.vdb", "Tiles.golden");
}

TEST(Vdb_Instances) {
    const StringView names[] = {"smoke", "smoke", "smoke", ""};
    CompareWithGolden("Instances.vdb", "Instances.golden");
    CompareWithGolden("InstancesStream.vdb", "Instances.golden");
    CheckNames("Instances.vdb", names);
    CheckNames("InstancesStream.vdb", names);
}

TEST(Vdb_Transforms) {
    CompareWithGolden("Transforms.vdb", "Transforms.golden");
}

// 읽지 않는 타입이 섞인 파일이다. 위치가 적힌 파일은 건너뛰고, 스트림은 그 앞까지만 읽는다.
TEST(Vdb_UnsupportedGrids) {
    const StringView names[] = {"first", "flags", "ids", "last", "empty"};
    CompareWithGolden("Mixed.vdb", "Mixed.golden");
    CheckNames("Mixed.vdb", names);

    const StringView streamNames[] = {"first", "flags", "", "", ""};
    CompareWithGolden("MixedStream.vdb", "Mixed.golden", 1);
    CheckNames("MixedStream.vdb", streamNames);
    CheckNames("NoGrids.vdb", {});
}

} // namespace vdb_golden_tests_file
