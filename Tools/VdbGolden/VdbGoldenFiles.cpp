// VDB 고정 자료를 만든다(공식 OpenVDB 13.0.0 — Docs/Design/Renderer 48.11절). 저장소 빌드에
// 들어가지 않는다: make_golden.py가 빌드해 돌린다. 인자는 출력 폴더다.
#include <openvdb/openvdb.h>
#include <openvdb/io/Stream.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <type_traits>
#include <vector>

using namespace openvdb;

namespace {

std::string gOut;

template <typename T>
using Grid543 = Grid<typename tree::Tree4<T, 5, 4, 3>::Type>;
using Vec2SGrid = Grid543<Vec2s>;
using Vec2DGrid = Grid543<Vec2d>;
using Vec4SGrid = Grid543<Vec4s>;
using Vec4DGrid = Grid543<Vec4d>;

// 결정적인 값이다(half로 정확히 담기는 1/64 눈금).
float Value(int seed) {
    return float((seed * 37) % 1021 - 400) / 64.0f;
}

template <typename T>
struct Make {
    static T Of(int seed) {
        return T(Value(seed));
    }
};
template <>
struct Make<Half> {
    static Half Of(int seed) {
        return Half(Value(seed));
    }
};
template <typename E>
struct Make<math::Vec2<E>> {
    static math::Vec2<E> Of(int s) {
        return {E(Value(s)), E(Value(s + 1))};
    }
};
template <typename E>
struct Make<math::Vec3<E>> {
    static math::Vec3<E> Of(int s) {
        return {E(Value(s)), E(Value(s + 1)), E(Value(s + 2))};
    }
};
template <typename E>
struct Make<math::Vec4<E>> {
    static math::Vec4<E> Of(int s) {
        return {E(Value(s)), E(Value(s + 1)), E(Value(s + 2)), E(Value(s + 3))};
    }
};

// 흩어진 voxel, 가득 찬 leaf, 음수 좌표, 다른 root child를 가진 grid다.
template <typename GridT>
typename GridT::Ptr Scattered(const char* name, int background, int seed) {
    using T = typename GridT::ValueType;
    auto grid = GridT::create(background == 0 ? zeroVal<T>() : Make<T>::Of(background));
    grid->setName(name);
    auto access = grid->getAccessor();
    for (int i = 0; i < 40; ++i) {
        const int n = i * 7919 + seed;
        access.setValue(Coord(n % 31 + 115, (n / 31) % 23 + 9, (n / 713) % 19 + 250),
                        Make<T>::Of(n + 3));
    }
    for (int i = 0; i < 512; ++i) {
        access.setValue(Coord(16 + i / 64, 8 + (i / 8) % 8, 24 + i % 8), Make<T>::Of(i / 5 + seed));
    }
    access.setValue(Coord(-4100, 5000, -130), Make<T>::Of(seed + 11));
    return grid;
}

template <typename T>
int Components() {
    if constexpr (VecTraits<T>::IsVec) {
        return VecTraits<T>::Size;
    } else {
        return 1;
    }
}

template <typename T>
float Component(const T& value, int index) {
    if constexpr (VecTraits<T>::IsVec) {
        return float(value[index]);
    } else {
        return float(value);
    }
}

void Put(std::ofstream& out, const void* data, size_t bytes) {
    out.write(static_cast<const char*>(data), std::streamsize(bytes));
}
void PutI32(std::ofstream& out, int32_t v) {
    Put(out, &v, 4);
}
void PutF32(std::ofstream& out, float v) {
    Put(out, &v, 4);
}

template <typename GridT>
bool Dump(std::ofstream& out, const GridBase& base) {
    if (!base.isType<GridT>()) {
        return false;
    }
    using T = typename GridT::ValueType;
    const auto& grid = static_cast<const GridT&>(base);
    const int components = Components<T>();
    PutI32(out, components);
    for (int c = 0; c < 4; ++c) {
        PutF32(out, c < components ? Component(grid.background(), c) : 0.0f);
    }
    const Mat4d matrix = grid.transform().baseMap()->getAffineMap()->getConstMat4();
    Put(out, matrix.asPointer(), 16 * 8);
    CoordBBox box = grid.evalActiveVoxelBoundingBox();
    const bool empty = grid.activeVoxelCount() == 0;
    for (int a = 0; a < 3; ++a) {
        PutI32(out, empty ? 0 : box.min()[a]);
    }
    for (int a = 0; a < 3; ++a) {
        PutI32(out, empty ? 0 : box.max()[a] + 1);
    }
    std::vector<typename GridT::ValueOnCIter> voxels, tiles;
    for (auto it = grid.cbeginValueOn(); it; ++it) {
        (it.isVoxelValue() ? voxels : tiles).push_back(it);
    }
    PutI32(out, int32_t(voxels.size()));
    PutI32(out, int32_t(tiles.size()));
    for (auto* list : {&voxels, &tiles}) {
        for (const auto& it : *list) {
            const Coord c = it.getCoord();
            PutI32(out, c.x());
            PutI32(out, c.y());
            PutI32(out, c.z());
            if (list == &tiles) {
                CoordBBox b;
                it.getBoundingBox(b);
                PutI32(out, b.dim().x());
            }
            for (int i = 0; i < components; ++i) {
                PutF32(out, Component(it.getValue(), i));
            }
        }
    }
    return true;
}

std::string ReadBack(const std::string& name) {
    std::ifstream in(gOut + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// 라이브러리가 읽은 값을 적는다: 지원하는 grid마다 (파일 순서로).
void WriteGolden(const std::string& vdb, const std::string& golden) {
    std::ifstream in(gOut + "/" + vdb, std::ios::binary);
    io::Stream stream(in, false);
    GridPtrVecPtr grids = stream.getGrids();
    std::ofstream out(gOut + "/" + golden, std::ios::binary);
    PutI32(out, int32_t(grids->size()));
    for (const auto& grid : *grids) {
        const bool known = Dump<HalfGrid>(out, *grid) || Dump<FloatGrid>(out, *grid) ||
                           Dump<DoubleGrid>(out, *grid) || Dump<Vec2SGrid>(out, *grid) ||
                           Dump<Vec2DGrid>(out, *grid) || Dump<Vec3SGrid>(out, *grid) ||
                           Dump<Vec3DGrid>(out, *grid) || Dump<Vec4SGrid>(out, *grid) ||
                           Dump<Vec4DGrid>(out, *grid);
        if (!known) {
            PutI32(out, 0);
        }
    }
    std::printf("%-26s grids %zu\n", vdb.c_str(), grids->size());
}

// 파일마다 라이브러리로 읽어 값이 모두 같은지 확인하고 하나만 남긴다. 다르면 자료를 만들지 않고
// 끝낸다.
void WriteSharedGolden(const std::vector<std::string>& files, const std::string& golden) {
    WriteGolden(files.front(), golden);
    const std::string expected = ReadBack(golden);
    for (const std::string& file : files) {
        const std::string scratch = golden + ".check";
        WriteGolden(file, scratch);
        if (ReadBack(scratch) != expected) {
            std::fprintf(stderr, "%s does not read back like %s\n", file.c_str(),
                         files.front().c_str());
            std::exit(1);
        }
    }
}

void WriteFile(const std::string& name, const GridPtrVec& grids, uint32_t compression) {
    io::File file(gOut + "/" + name);
    file.setCompression(compression);
    MetaMap meta;
    meta.insertMeta("creator", StringMetadata("Rocks fixtures"));
    meta.insertMeta("frame", Int32Metadata(7));
    file.write(grids, meta);
    file.close();
}

void WriteStream(const std::string& name, const GridPtrVec& grids, uint32_t compression) {
    std::ofstream out(gOut + "/" + name, std::ios::binary);
    io::Stream stream(out);
    stream.setCompression(compression);
    stream.write(grids);
}

// leaf 하나의 비활성 값으로 압축 메타데이터를 고른다.
template <typename GridT>
void FillLeaf(GridT& grid, int x, const std::vector<float>& inactive) {
    using T = typename GridT::ValueType;
    auto access = grid.getAccessor();
    for (int i = 0; i < 512; ++i) {
        const Coord c(x + i / 64, (i / 8) % 8, i % 8);
        if (i % 3 == 0) {
            access.setValueOn(c, Make<T>::Of(i + x));
        } else {
            access.setValueOff(c, T(inactive[size_t(i) % inactive.size()]));
        }
    }
}

// 압축 메타데이터 일곱이 leaf마다 하나씩 나오는 grid다.
template <typename GridT>
typename GridT::Ptr InactiveKinds(const char* name) {
    const float bg = 2.0f;
    auto grid = GridT::create(typename GridT::ValueType(bg));
    grid->setName(name);
    FillLeaf(*grid, 0, {bg});
    FillLeaf(*grid, 8, {-bg});
    FillLeaf(*grid, 16, {5.0f});
    FillLeaf(*grid, 24, {bg, -bg});
    FillLeaf(*grid, 32, {bg, 6.0f});
    FillLeaf(*grid, 40, {7.0f, 8.0f});
    FillLeaf(*grid, 48, {9.0f, 10.0f, 11.0f, 12.0f});
    return grid;
}

// 노드마다 active tile이 여럿이고(자리가 이어지지 않는다) active가 아닌 tile도 있는 grid다.
// root에도 tile이 있다.
template <typename GridT>
typename GridT::Ptr TileKinds(const char* name) {
    using T = typename GridT::ValueType;
    auto grid = GridT::create(Make<T>::Of(12));
    grid->setName(name);
    for (int i = 0; i < 9; ++i) {
        grid->tree().addTile(1, Coord(8 * (i * 5 % 16), 8 * (i * 3 % 16), 8 * i), Make<T>::Of(i),
                             i % 4 != 3);
        grid->tree().addTile(2, Coord(128 * (i + 4), 128 * (i * 7 % 32), 128 * (i * 3 % 32)),
                             Make<T>::Of(i + 100), i % 4 != 3);
    }
    grid->tree().addTile(3, Coord(-4096, 0, 4096), Make<T>::Of(300), true);
    grid->tree().addTile(3, Coord(4096, 4096, 0), Make<T>::Of(301), false);
    grid->tree().addTile(3, Coord(8192, 0, -4096), Make<T>::Of(302), true);
    return grid;
}

template <typename GridT>
typename GridT::Ptr One(const char* name, math::Transform::Ptr transform) {
    auto grid = GridT::create();
    grid->setName(name);
    grid->setTransform(transform);
    grid->getAccessor().setValue(Coord(3, -4, 5), Make<typename GridT::ValueType>::Of(9));
    return grid;
}

template <typename MapT, typename... A>
math::Transform::Ptr Map(A&&... args) {
    return math::Transform::Ptr(
        new math::Transform(math::MapBase::Ptr(new MapT(std::forward<A>(args)...))));
}

// SVT 장면 자체 시험의 원본 세 프레임이다(Docs/Design/MaterialSystem 6.14절 11항). 값은 half로
// 정확히 담기고 축마다 다르다. 프레임 1은 64³에서 page (x + y + z)가 짝수인 16³ 칸, 프레임 2는 빈
// grid, 프레임 3은 원점의 16³ 칸 하나다.
constexpr int ScenePageSize = 16;
constexpr int SceneFrameCount = 3;

bool HasScenePage(int frame, const Coord& page) {
    return frame == 0 ? (page.x() + page.y() + page.z()) % 2 == 0
                      : frame == SceneFrameCount - 1 && page == Coord(0, 0, 0);
}

void WriteSceneFiles() {
    constexpr int PagesPerAxis = 4;
    constexpr float Step = 1.0f / 64.0f;
    for (int frame = 0; frame < SceneFrameCount; ++frame) {
        auto density = FloatGrid::create(0.0f);
        density->setName("density");
        auto emission = Vec3SGrid::create(Vec3s(0.0f));
        emission->setName("emission");
        auto densities = density->getAccessor();
        auto emissions = emission->getAccessor();
        const CoordBBox pages(Coord(0, 0, 0), Coord(PagesPerAxis - 1));
        for (auto page = pages.begin(); page; ++page) {
            if (!HasScenePage(frame, *page)) {
                continue;
            }

            const Coord origin((*page).x() * ScenePageSize, (*page).y() * ScenePageSize,
                               (*page).z() * ScenePageSize);
            const CoordBBox voxels(origin, origin.offsetBy(ScenePageSize - 1));
            for (auto at = voxels.begin(); at; ++at) {
                const Coord voxel = *at;
                densities.setValue(voxel, 1.0f + float(voxel.x()) * Step);
                emissions.setValue(
                    voxel,
                    Vec3s(float(voxel.x() + 1), float(voxel.y() + 1), float(voxel.z() + 1)) * Step);
            }
        }

        WriteFile("SceneBlocks_000" + std::to_string(frame + 1) + ".vdb", {density, emission},
                  io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        std::printf("SceneBlocks frame %d: %llu active voxels\n", frame + 1,
                    static_cast<unsigned long long>(density->activeVoxelCount()));
    }
}

} // namespace

int main(int argc, char** argv) {
    gOut = argc > 1 ? argv[1] : ".";
    initialize();
    if (argc > 2 && std::string(argv[2]) == "scene") {
        WriteSceneFiles();
        return 0;
    }

    Vec2SGrid::registerGrid();
    Vec2DGrid::registerGrid();
    Vec4SGrid::registerGrid();
    Vec4DGrid::registerGrid();

    // 값 타입 전부 × 압축 여섯.
    {
        const GridPtrVec grids = {
            Scattered<FloatGrid>("density", 0, 1),   Scattered<HalfGrid>("heat", 20, 2),
            Scattered<DoubleGrid>("pressure", 0, 3), Scattered<Vec2SGrid>("uv", 30, 4),
            Scattered<Vec3SGrid>("vel", 40, 5),      Scattered<Vec3DGrid>("force", 0, 6),
            Scattered<Vec4SGrid>("color", 50, 7),    Scattered<Vec4DGrid>("extra", 60, 8),
            Scattered<Vec2DGrid>("pair", 0, 9)};
        const std::pair<const char*, uint32_t> kinds[] = {
            {"None", io::COMPRESS_NONE},
            {"Zip", io::COMPRESS_ZIP},
            {"Blosc", io::COMPRESS_BLOSC},
            {"NoneMask", io::COMPRESS_ACTIVE_MASK},
            {"ZipMask", io::COMPRESS_ZIP | io::COMPRESS_ACTIVE_MASK},
            {"BloscMask", io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK}};
        std::vector<std::string> files;
        for (const auto& [suffix, flags] : kinds) {
            files.push_back(std::string("Types") + suffix + ".vdb");
            WriteFile(files.back(), grids, flags);
        }

        GridPtrVec halves;
        for (const auto& grid : grids) {
            GridBase::Ptr copy = grid->deepCopyGrid();
            copy->setSaveFloatAsHalf(true);
            halves.push_back(copy);
        }
        WriteFile("HalfSavedZipMask.vdb", halves, io::COMPRESS_ZIP | io::COMPRESS_ACTIVE_MASK);
        WriteFile("HalfSavedBloscMask.vdb", halves, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteFile("HalfSavedNone.vdb", halves, io::COMPRESS_NONE);
        // 값이 half로 정확히 담기므로 half로 저장한 파일도 같은 값이다.
        files.insert(files.end(),
                     {"HalfSavedZipMask.vdb", "HalfSavedBloscMask.vdb", "HalfSavedNone.vdb"});
        WriteSharedGolden(files, "Types.golden");
    }

    // mask 압축 메타데이터 일곱(leaf마다 하나).
    {
        auto grid = InactiveKinds<FloatGrid>("inactive");
        WriteFile("Inactive.vdb", {grid}, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteFile("InactiveRaw.vdb", {grid}, io::COMPRESS_ACTIVE_MASK);
        WriteSharedGolden({"Inactive.vdb", "InactiveRaw.vdb"}, "Inactive.golden");
    }

    // 저장 폭이 다른 grid의 비활성 값과 tile이다: 비활성 값·배경값·root tile은 half로 저장해도 전체
    // 폭이고, voxel과 안쪽 노드 tile만 half다. mask 압축이 없으면 tile 값은 자리마다 있다.
    {
        GridPtrVec grids = {
            InactiveKinds<DoubleGrid>("inactive_double"), InactiveKinds<Vec3SGrid>("inactive_vec3"),
            TileKinds<FloatGrid>("tiles_float"), TileKinds<Vec3DGrid>("tiles_vec3")};
        const GridPtrVec whole = grids;
        for (const auto& grid : whole) {
            GridBase::Ptr copy = grid->deepCopyGrid();
            copy->setName(grid->getName() + "_half");
            copy->setSaveFloatAsHalf(true);
            grids.push_back(copy);
        }
        WriteFile("WidthsNone.vdb", grids, io::COMPRESS_NONE);
        WriteFile("WidthsZip.vdb", grids, io::COMPRESS_ZIP);
        WriteFile("WidthsNoneMask.vdb", grids, io::COMPRESS_ACTIVE_MASK);
        WriteFile("WidthsBloscMask.vdb", grids, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteStream("WidthsStream.vdb", grids, io::COMPRESS_ZIP | io::COMPRESS_ACTIVE_MASK);
        WriteSharedGolden({"WidthsNone.vdb", "WidthsZip.vdb", "WidthsNoneMask.vdb",
                           "WidthsBloscMask.vdb", "WidthsStream.vdb"},
                          "Widths.golden");
    }

    // active tile: 8³(16³ 노드 안), 128³(32³ 노드 안), 4096³(root).
    {
        auto grid = FloatGrid::create(0.5f);
        grid->setName("tiles");
        grid->tree().addTile(1, Coord(8, -16, 24), 3.0f, true);
        grid->tree().addTile(2, Coord(256, 0, -128), 4.0f, true);
        grid->tree().addTile(1, Coord(40, 40, 40), 6.0f, false);
        grid->getAccessor().setValue(Coord(1, 2, 3), 1.25f);
        auto root = FloatGrid::create(0.0f);
        root->setName("root");
        root->tree().addTile(3, Coord(-4096, 0, 4096), 5.0f, true);
        root->tree().addTile(3, Coord(0, 0, 0), 5.5f, false);
        WriteFile("Tiles.vdb", {grid, root}, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteGolden("Tiles.vdb", "Tiles.golden");
    }

    // 트리를 같이 쓰는 인스턴스, 같은 이름, 빈 이름.
    {
        auto parent = Scattered<FloatGrid>("smoke", 0, 21);
        parent->setTransform(math::Transform::createLinearTransform(0.5));
        auto instance = FloatGrid::create(parent->treePtr());
        instance->setName("smoke");
        instance->setTransform(math::Transform::createLinearTransform(0.25));
        auto third = One<FloatGrid>("smoke", math::Transform::createLinearTransform(2.0));
        auto unnamed = One<FloatGrid>("", math::Transform::createLinearTransform(3.0));
        const GridPtrVec grids = {parent, instance, third, unnamed};
        WriteFile("Instances.vdb", grids, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteStream("InstancesStream.vdb", grids, io::COMPRESS_ZIP | io::COMPRESS_ACTIVE_MASK);
        WriteSharedGolden({"Instances.vdb", "InstancesStream.vdb"}, "Instances.golden");
    }

    // 변환 종류마다.
    {
        Mat4d affine(0.0, 2.0, 0.0, 0.0, -2.0, 0.0, 0.0, 0.0, 0.0, 0.0, 2.0, 0.0, 10.0, 20.0, 30.0,
                     1.0);
        const GridPtrVec grids = {
            One<FloatGrid>("uniform", Map<math::UniformScaleMap>(0.25)),
            One<FloatGrid>("scale", Map<math::ScaleMap>(Vec3d(1, 2, -3))),
            One<FloatGrid>("translate", Map<math::TranslationMap>(Vec3d(4, 5, 6))),
            One<FloatGrid>("uniform_translate",
                           Map<math::UniformScaleTranslateMap>(0.5, Vec3d(7, 8, 9))),
            One<FloatGrid>("scale_translate",
                           Map<math::ScaleTranslateMap>(Vec3d(1, 2, 3), Vec3d(-1, -2, -3))),
            One<FloatGrid>("affine", Map<math::AffineMap>(affine)),
            One<FloatGrid>("unitary", Map<math::UnitaryMap>(Vec3d(0, 0, 1), 0.5)),
            One<FloatGrid>("frustum", Map<math::NonlinearFrustumMap>(
                                          BBoxd(Vec3d(0), Vec3d(100)), 0.5, 1.0,
                                          math::MapBase::Ptr(new math::UniformScaleMap(0.1)))),
            One<FloatGrid>("after", Map<math::UniformScaleMap>(1.0))};
        WriteFile("Transforms.vdb", grids, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteGolden("Transforms.vdb", "Transforms.golden");
    }

    // 지원하지 않는 값 타입이 섞인 파일과 빈 grid, grid 없는 파일.
    {
        auto flags = BoolGrid::create(false);
        flags->setName("flags");
        flags->getAccessor().setValue(Coord(1, 1, 1), true);
        auto ids = Int32Grid::create(0);
        ids->setName("ids");
        ids->getAccessor().setValue(Coord(2, 2, 2), 5);
        auto first = One<FloatGrid>("first", math::Transform::createLinearTransform(1.0));
        auto last = One<FloatGrid>("last", math::Transform::createLinearTransform(1.0));
        auto empty = FloatGrid::create(1.5f);
        empty->setName("empty");
        const GridPtrVec grids = {first, flags, ids, last, empty};
        WriteFile("Mixed.vdb", grids, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteStream("MixedStream.vdb", grids, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteSharedGolden({"Mixed.vdb", "MixedStream.vdb"}, "Mixed.golden");
        WriteFile("NoGrids.vdb", {}, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
    }

    return 0;
}
