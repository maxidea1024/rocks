// VDB 고정 자료를 만든다(공식 OpenVDB 13.0.0 — Docs/Design/Renderer 48.11절). 저장소 빌드에
// 들어가지 않는다: make_golden.py가 빌드해 돌린다. 인자는 출력 폴더다.
#include <openvdb/openvdb.h>
#include <openvdb/io/Stream.h>

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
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
void FillLeaf(FloatGrid& grid, int x, const std::vector<float>& inactive) {
    auto access = grid.getAccessor();
    for (int i = 0; i < 512; ++i) {
        const Coord c(x + i / 64, (i / 8) % 8, i % 8);
        if (i % 3 == 0) {
            access.setValueOn(c, Value(i + x));
        } else {
            access.setValueOff(c, inactive[size_t(i) % inactive.size()]);
        }
    }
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

} // namespace

int main(int argc, char** argv) {
    gOut = argc > 1 ? argv[1] : ".";
    initialize();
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
        for (const auto& [suffix, flags] : kinds) {
            WriteFile(std::string("Types") + suffix + ".vdb", grids, flags);
        }
        WriteGolden("TypesBloscMask.vdb", "Types.golden");

        GridPtrVec halves;
        for (const auto& grid : grids) {
            GridBase::Ptr copy = grid->deepCopyGrid();
            copy->setSaveFloatAsHalf(true);
            halves.push_back(copy);
        }
        WriteFile("HalfSavedZipMask.vdb", halves, io::COMPRESS_ZIP | io::COMPRESS_ACTIVE_MASK);
        WriteFile("HalfSavedBloscMask.vdb", halves, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteFile("HalfSavedNone.vdb", halves, io::COMPRESS_NONE);
    }

    // mask 압축 메타데이터 일곱(leaf마다 하나).
    {
        const float bg = 2.0f;
        auto grid = FloatGrid::create(bg);
        grid->setName("inactive");
        FillLeaf(*grid, 0, {bg});
        FillLeaf(*grid, 8, {-bg});
        FillLeaf(*grid, 16, {5.0f});
        FillLeaf(*grid, 24, {bg, -bg});
        FillLeaf(*grid, 32, {bg, 6.0f});
        FillLeaf(*grid, 40, {7.0f, 8.0f});
        FillLeaf(*grid, 48, {9.0f, 10.0f, 11.0f, 12.0f});
        WriteFile("Inactive.vdb", {grid}, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
        WriteFile("InactiveRaw.vdb", {grid}, io::COMPRESS_ACTIVE_MASK);
        WriteGolden("Inactive.vdb", "Inactive.golden");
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
        WriteGolden("Instances.vdb", "Instances.golden");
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
        WriteGolden("Mixed.vdb", "Mixed.golden");
        WriteFile("NoGrids.vdb", {}, io::COMPRESS_BLOSC | io::COMPRESS_ACTIVE_MASK);
    }

    return 0;
}
