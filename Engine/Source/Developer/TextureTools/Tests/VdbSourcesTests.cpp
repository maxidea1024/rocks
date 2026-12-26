#include "../Private/VdbSources.h"
#include "VdbTestWriter.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// VDB 소스 이름과 속성 배정 시험이다(Docs/Design/Renderer 48.11절 5·9 SVT5c). 시험용 파일 쓰기도
// 여기서 읽어 확인한다.
using namespace rocks;
namespace vdb_sources_tests_file {

using graphics::PixelFormat;
using vdb_import::Assignment;
using vdb_import::NoSource;
using vdb_import::SlotCount;
using vdb_import::Source;
using vdb_writer_test::MakeVdb;
using vdb_writer_test::TestGrid;

namespace {

// 이름만 있는 소스들이다.
struct NamedSources {
    explicit NamedSources(Allocator& allocator) noexcept : list(allocator) {
    }

    NamedSources& Add(StringView name) noexcept {
        auto added = list.TryEmplaceBack(list.GetAllocator());
        CHECK(added && added.Value()->name.TryAssign(name));
        return *this;
    }

    // density와 다른 소스 others개다(density는 at번째).
    void Fill(usize others, usize at) noexcept {
        list.Clear();
        for (usize index = 0; index <= others; ++index) {
            StringBuilder<32> name(list.GetAllocator());
            CHECK(index == at ? name.TryAppend("Density") : name.TryAppendFormat("s{}", index));
            Add(name.View());
        }
    }

    Array<Source> list;
};

Assignment Assign(const NamedSources& sources,
                  const SparseVolumeTextureImportOptions* options = nullptr) noexcept {
    usize missing = 0;
    auto assigned = vdb_import::AssignSources(sources.list.View(), options, missing);
    CHECK(assigned && missing == NoSource);
    return assigned ? assigned.Value() : Assignment{};
}

// 칸이 expected(NoSource까지 채운 앞부분)와 같고 나머지가 비었는지다.
bool SameSlots(const Assignment& assignment, Span<const usize> expected) noexcept {
    for (usize slot = 0; slot < SlotCount; ++slot) {
        const usize want = slot < expected.Size() ? expected[slot] : NoSource;
        if (assignment.slots[slot] != want) {
            return false;
        }
    }

    return true;
}

bool SameFormats(const Assignment& assignment, PixelFormat a, PixelFormat b) noexcept {
    return assignment.formats[0] == a && assignment.formats[1] == b;
}

} // namespace

// 시험용 쓰기가 만든 파일을 읽으면 넣은 voxel·tile·배경·변환이 나온다.
TEST(VdbTestWriter_ReadBack) {
    SystemAllocator allocator;
    TestGrid scalar(allocator, "density");
    scalar.background[0] = 0.25f;
    scalar.transform = Mat4d::Translation(Vec3d(1.0, 2.0, 3.0));
    scalar.Voxel(IntVec3(5000, 1, 2), 3.0f)
        .Voxel(IntVec3(-1, -9, 130), 1.0f)
        .Voxel(IntVec3(-1, -9, 131), 2.0f)
        .Tile(IntVec3(8, 16, 24), 8, 4.0f)
        .Tile(IntVec3(128, 0, 256), 128, 5.0f)
        .Tile(IntVec3(4096, 4096, 0), 4096, 6.0f);
    TestGrid vector(allocator, "velocity", 3);
    vector.Voxel(IntVec3(7, 7, 7), 1.0f, 2.0f, 3.0f);
    TestGrid empty(allocator, "none");
    const TestGrid* grids[] = {&scalar, &vector, &empty};
    const Array<uint8> bytes = MakeVdb(allocator, grids);
    auto opened = VdbFile::Open(allocator, bytes.View());
    REQUIRE(opened && opened.Value().Grids().Size() == 3);
    const VdbFile& file = opened.Value();
    CHECK(file.Grids()[0].supported && file.Grids()[0].background[0] == 0.25f &&
          file.Grids()[0].transform == scalar.transform);

    VdbGrid read(allocator);
    REQUIRE(file.ReadGrid(0, read));
    usize found = 0;
    for (const VdbLeaf& leaf : read.leaves) {
        const float* value = read.values.Data() + leaf.firstValue;
        for (uint32 voxel = 0; voxel < VdbLeafVoxels; ++voxel) {
            if (!leaf.IsActive(voxel)) {
                continue;
            }

            for (const vdb_writer_test::TestVoxel& wrote : scalar.voxels) {
                found += wrote.at == leaf.VoxelPosition(voxel) && wrote.value[0] == *value ? 1 : 0;
            }

            ++value;
        }
    }

    CHECK(found == 3 && read.values.Size() == 3);
    REQUIRE(read.tiles.Size() == 3);
    for (const VdbTile& tile : read.tiles) {
        bool same = false;
        for (const vdb_writer_test::TestTile& wrote : scalar.tiles) {
            same = same || (wrote.origin == tile.origin && wrote.size == tile.size &&
                            wrote.value[0] == tile.value[0]);
        }

        CHECK(same);
    }

    REQUIRE(file.ReadGrid(1, read));
    REQUIRE(read.values.Size() == 3);
    CHECK(read.values[0] == 1.0f && read.values[1] == 2.0f && read.values[2] == 3.0f);
    auto bounds = file.ReadBounds(2);
    CHECK(bounds && bounds.Value().IsEmpty());
}

// density가 있고 나머지가 0·1·2·4개면 density는 A.x Unorm8, 나머지는 B Float16이다.
TEST(VdbSources_AutomaticWithDensity) {
    SystemAllocator allocator;
    NamedSources sources(allocator);
    constexpr PixelFormat ByCount[] = {PixelFormat::Unknown, PixelFormat::R16Float,
                                       PixelFormat::RG16Float, PixelFormat::Unknown,
                                       PixelFormat::RGBA16Float};
    for (const usize others : {usize{0}, usize{1}, usize{2}, usize{4}}) {
        for (usize at = 0; at <= others; ++at) {
            sources.Fill(others, at);
            usize expected[SlotCount] = {at, NoSource, NoSource, NoSource};
            for (usize index = 0; index < 4; ++index) {
                const usize source = index < at ? index : index + 1;
                expected[4 + index] = index < others ? source : NoSource;
            }

            const Assignment assignment = Assign(sources);
            CHECK(SameSlots(assignment, expected) && assignment.ignored == 0);
            CHECK(SameFormats(assignment, PixelFormat::R8Unorm, ByCount[others]));
        }
    }
}

// density가 없거나 나머지가 3개·5개 이상이면 파일 순서로 채우고 여덟을 넘는 소스를 버린다.
TEST(VdbSources_AutomaticInOrder) {
    SystemAllocator allocator;
    NamedSources sources(allocator);
    const usize order[] = {0, 1, 2, 3, 4, 5, 6, 7};
    sources.Add("temperature");
    CHECK(SameSlots(Assign(sources), Span<const usize>(order, 1)) &&
          SameFormats(Assign(sources), PixelFormat::R16Float, PixelFormat::Unknown));
    sources.Add("fuel").Add("flame");
    CHECK(SameSlots(Assign(sources), Span<const usize>(order, 3)) &&
          SameFormats(Assign(sources), PixelFormat::RGBA16Float, PixelFormat::Unknown));

    sources.Fill(3, 1);
    CHECK(SameSlots(Assign(sources), Span<const usize>(order, 4)) &&
          SameFormats(Assign(sources), PixelFormat::RGBA16Float, PixelFormat::Unknown));
    sources.Fill(5, 5);
    CHECK(SameSlots(Assign(sources), Span<const usize>(order, 6)) &&
          SameFormats(Assign(sources), PixelFormat::RGBA16Float, PixelFormat::RG16Float) &&
          Assign(sources).ignored == 0);
    sources.Fill(9, 0);
    CHECK(SameSlots(Assign(sources), order) &&
          SameFormats(Assign(sources), PixelFormat::RGBA16Float, PixelFormat::RGBA16Float) &&
          Assign(sources).ignored == 2);
}

// 빈 옵션은 자동이고, 이름을 하나라도 주면 그 칸만 채운다. 형식은 마지막으로 채운 칸이 정한다.
TEST(VdbSources_Options) {
    SystemAllocator allocator;
    NamedSources sources(allocator);
    sources.Add("density").Add("heat").Add("vel.X");
    SparseVolumeTextureImportOptions options(allocator);
    options.attributesA.format = SparseVolumeImportFormat::Float32;
    CHECK(SameFormats(Assign(sources, &options), PixelFormat::R8Unorm, PixelFormat::RG16Float));

    REQUIRE(options.attributesB.y.TryAssign("vel.X") && options.attributesB.x.TryAssign("vel.X"));
    const usize onlyB[] = {NoSource, NoSource, NoSource, NoSource, 2, 2};
    CHECK(SameSlots(Assign(sources, &options), onlyB) &&
          SameFormats(Assign(sources, &options), PixelFormat::Unknown, PixelFormat::RG16Float));

    // 앞 칸이 비어도 채운 마지막 칸까지가 성분 수다. 셋은 넷으로 올린다.
    REQUIRE(options.attributesA.z.TryAssign("heat"));
    const usize both[] = {NoSource, NoSource, 1, NoSource, 2, 2};
    CHECK(SameSlots(Assign(sources, &options), both) &&
          SameFormats(Assign(sources, &options), PixelFormat::RGBA32Float, PixelFormat::RG16Float));

    // 대소문자가 다르면 없는 이름이다.
    usize missing = NoSource;
    REQUIRE(options.attributesB.y.TryAssign("Vel.X"));
    CHECK(vdb_import::AssignSources(sources.list.View(), &options, missing).Error() ==
              ErrorCode::NotFound &&
          missing == 5);
}

// 형식 표 전체다.
TEST(VdbSources_Formats) {
    SystemAllocator allocator;
    NamedSources sources(allocator);
    sources.Add("s");
    constexpr PixelFormat Expected[3][4] = {{PixelFormat::R8Unorm, PixelFormat::RG8Unorm,
                                             PixelFormat::RGBA8Unorm, PixelFormat::RGBA8Unorm},
                                            {PixelFormat::R16Float, PixelFormat::RG16Float,
                                             PixelFormat::RGBA16Float, PixelFormat::RGBA16Float},
                                            {PixelFormat::R32Float, PixelFormat::RG32Float,
                                             PixelFormat::RGBA32Float, PixelFormat::RGBA32Float}};
    for (usize format = 0; format < 3; ++format) {
        for (usize last = 0; last < 4; ++last) {
            SparseVolumeTextureImportOptions options(allocator);
            options.attributesA.format = static_cast<SparseVolumeImportFormat>(format);
            String* slots[] = {&options.attributesA.x, &options.attributesA.y,
                               &options.attributesA.z, &options.attributesA.w};
            REQUIRE(slots[last]->TryAssign("s"));
            CHECK(SameFormats(Assign(sources, &options), Expected[format][last],
                              PixelFormat::Unknown));
        }
    }
}

// 소스 이름 규칙이다: 벡터 성분, 이름 없음, UTF-8 아님, 겹침, 읽지 못하는 grid.
TEST(VdbSources_Names) {
    SystemAllocator allocator;
    TestGrid scalarX(allocator, "vel.X");
    TestGrid vector(allocator, "vel", 3);
    TestGrid unnamed(allocator, "");
    TestGrid broken(allocator, "\xff\xfe");
    TestGrid integer(allocator, "ids");
    integer.typeName = "Tree_int32_5_4_3";
    TestGrid again(allocator, "vel.X");
    TestGrid taken(allocator, "vel.X[2]");
    TestGrid last(allocator, "vel.X");
    TestGrid four(allocator, "color", 4);
    const TestGrid* grids[] = {&scalarX, &vector, &unnamed, &broken, &integer,
                               &again,   &taken,  &last,    &four};
    const Array<uint8> bytes = MakeVdb(allocator, grids);
    test::NFailAllocator failing(allocator);
    auto opened = VdbFile::Open(allocator, bytes.View());
    REQUIRE(opened);
    Array<Source> sources(failing);
    uint32 attempts = 0;
    bool listed = false;
    while (!listed && attempts < 200) {
        failing.FailOnAttempt(++attempts);
        auto tried = vdb_import::ListSources(opened.Value(), sources);
        failing.DisableFailure();
        listed = static_cast<bool>(tried);
        CHECK(listed || tried.Error() == ErrorCode::OutOfMemory);
    }

    REQUIRE(listed && attempts > 1);
    struct Expected {
        StringView name;
        usize grid;
        uint32 component;
    };

    const Expected expected[] = {{"vel.X", 0, 0},    {"vel.X[1]", 1, 0},    {"vel.Y", 1, 1},
                                 {"vel.Z", 1, 2},    {"[2]", 2, 0},         {"[3]", 3, 0},
                                 {"vel.X[2]", 5, 0}, {"vel.X[2][1]", 6, 0}, {"vel.X[3]", 7, 0},
                                 {"color.X", 8, 0},  {"color.Y", 8, 1},     {"color.Z", 8, 2},
                                 {"color.W", 8, 3}};
    REQUIRE(sources.Size() == sizeof(expected) / sizeof(expected[0]));
    for (usize index = 0; index < sources.Size(); ++index) {
        CHECK(sources[index].name.View() == expected[index].name &&
              sources[index].grid == expected[index].grid &&
              sources[index].component == expected[index].component);
        CHECK(vdb_import::FindSource(sources.View(), expected[index].name) == index);
    }

    CHECK(vdb_import::FindSource(sources.View(), "ids") == NoSource);
}

} // namespace vdb_sources_tests_file
