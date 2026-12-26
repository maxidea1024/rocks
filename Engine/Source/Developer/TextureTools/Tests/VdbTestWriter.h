#pragma once

#include <Core/Containers/Array.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>
#include <VdbCodec/VdbFile.h>

// 시험용 VDB 파일 쓰기다: 고른 voxel과 tile만 active인 float grid 여럿을 압축 없이 쓴다. 형식은
// Docs/Design/Renderer 48.11절 3이고, 이 코드가 쓴 파일을 VdbCodec이 읽은 값은
// VdbTestWriter_ReadBack이 확인한다.
namespace rocks::vdb_writer_test {

inline constexpr int32 RootChildSize = 4096;
inline constexpr int32 UpperChildSize = 128;
inline constexpr usize UpperSlots = 32768;
inline constexpr usize LowerSlots = 4096;

struct TestVoxel {
    IntVec3 at;
    float value[VdbMaxComponents] = {};
};

// 한 변이 8·128·4096이고 원점이 그 배수인 active tile이다.
struct TestTile {
    IntVec3 origin;
    int32 size = VdbLeafSize;
    float value[VdbMaxComponents] = {};
};

struct TestGrid {
    explicit TestGrid(Allocator& allocator, StringView gridName = "density",
                      uint32 components = 1) noexcept
        : name(gridName), componentCount(components), transform(Mat4d::Identity()),
          voxels(allocator), tiles(allocator) {
    }

    TestGrid& Voxel(const IntVec3& at, float x, float y = 0.0f, float z = 0.0f,
                    float w = 0.0f) noexcept {
        CHECK(voxels.TryPushBack(TestVoxel{at, {x, y, z, w}}));
        return *this;
    }

    TestGrid& Tile(const IntVec3& origin, int32 size, float x) noexcept {
        CHECK(tiles.TryPushBack(TestTile{origin, size, {x, x, x, x}}));
        return *this;
    }

    StringView name;
    uint32 componentCount = 1;
    float background[VdbMaxComponents] = {};
    Mat4d transform;
    // 비지 않으면 성분 수 대신 이 트리 타입을 적는다(읽지 못하는 grid).
    StringView typeName;
    Array<TestVoxel> voxels;
    Array<TestTile> tiles;
};

namespace writer_detail {

inline int32 Down(int32 value, int32 size) noexcept {
    return value & ~(size - 1);
}

inline IntVec3 Down(const IntVec3& at, int32 size) noexcept {
    return IntVec3(Down(at.x, size), Down(at.y, size), Down(at.z, size));
}

// 한 변이 count인 노드에서 자식(한 변 size) 번호다(z가 가장 빠르다).
inline usize SlotOf(const IntVec3& at, int32 size, int32 count) noexcept {
    const auto part = [size, count](int32 value) noexcept {
        return static_cast<usize>((value & (size * count - 1)) / size);
    };
    return (part(at.x) * static_cast<usize>(count) + part(at.y)) * static_cast<usize>(count) +
           part(at.z);
}

inline IntVec3 OriginOf(const IntVec3& node, usize slot, int32 size, int32 count) noexcept {
    const int32 index = static_cast<int32>(slot);
    return IntVec3(node.x + index / (count * count) * size, node.y + index / count % count * size,
                   node.z + index % count * size);
}

inline bool Before(const IntVec3& a, const IntVec3& b) noexcept {
    return a.x != b.x ? a.x < b.x : (a.y != b.y ? a.y < b.y : a.z < b.z);
}

class TreeWriter {
public:
    TreeWriter(Allocator& allocator, ByteWriter& writer, const TestGrid& grid) noexcept
        : writer_(writer), grid_(grid), children_(allocator), leaves_(allocator),
          allocator_(allocator) {
    }

    void Write() noexcept {
        uint32 rootTiles = 0;
        for (const TestVoxel& voxel : grid_.voxels) {
            AddChild(voxel.at);
        }

        for (const TestTile& tile : grid_.tiles) {
            CHECK(Down(tile.origin, tile.size) == tile.origin);
            if (tile.size == RootChildSize) {
                ++rootTiles;
            } else {
                AddChild(tile.origin);
            }
        }

        Values(grid_.background);
        writer_.WriteU32LE(rootTiles);
        writer_.WriteU32LE(static_cast<uint32>(children_.Size()));
        for (const TestTile& tile : grid_.tiles) {
            if (tile.size == RootChildSize) {
                Origin(tile.origin);
                Values(tile.value);
                writer_.WriteU8(1);
            }
        }

        for (const IntVec3& child : children_) {
            Origin(child);
            Node(child, UpperSlots, UpperChildSize, RootChildSize / UpperChildSize);
        }

        for (const IntVec3& leaf : leaves_) {
            LeafMask(leaf);
            writer_.WriteU8(AllValues);
            for (uint32 index = 0; index < VdbLeafVoxels; ++index) {
                const TestVoxel* voxel =
                    Find(OriginOf(leaf, index, 1, VdbLeafSize), 1, grid_.voxels);
                Values(voxel != nullptr ? voxel->value : Unused);
            }
        }
    }

private:
    // 노드 metadata: 값이 모두 이어진다.
    static constexpr uint8 AllValues = 6;
    // 비활성 voxel에 적는 값이다(읽는 쪽이 이 값을 쓰면 시험이 틀린다).
    static constexpr float Unused[VdbMaxComponents] = {-77.0f, -77.0f, -77.0f, -77.0f};

    void AddChild(const IntVec3& at) noexcept {
        const IntVec3 origin = Down(at, RootChildSize);
        usize index = 0;
        while (index < children_.Size() && Before(children_[index], origin)) {
            ++index;
        }

        if (index == children_.Size() || !(children_[index] == origin)) {
            CHECK(children_.TryInsert(origin, index));
        }
    }

    void Origin(const IntVec3& origin) noexcept {
        writer_.WriteLittleEndian<int32>(origin.x);
        writer_.WriteLittleEndian<int32>(origin.y);
        writer_.WriteLittleEndian<int32>(origin.z);
    }

    void Values(const float* values) noexcept {
        for (uint32 component = 0; component < grid_.componentCount; ++component) {
            writer_.WriteF32LE(values[component]);
        }
    }

    static const IntVec3& PlaceOf(const TestVoxel& voxel) noexcept {
        return voxel.at;
    }

    static const IntVec3& PlaceOf(const TestTile& tile) noexcept {
        return tile.origin;
    }

    // origin에서 한 변이 size인 상자에 든 첫 원소다.
    template <typename Item>
    static const Item* Find(const IntVec3& origin, int32 size, const Array<Item>& items) noexcept {
        for (const Item& item : items) {
            if (Down(PlaceOf(item), size) == origin) {
                return &item;
            }
        }

        return nullptr;
    }

    const TestTile* FindTile(const IntVec3& origin, int32 size) const noexcept {
        for (const TestTile& tile : grid_.tiles) {
            if (tile.size == size && tile.origin == origin) {
                return &tile;
            }
        }

        return nullptr;
    }

    // origin의 노드 아래에 더 작은 노드가 있는지다.
    bool HasChild(const IntVec3& origin, int32 size) const noexcept {
        for (const TestTile& tile : grid_.tiles) {
            if (tile.size < size && Down(tile.origin, size) == origin) {
                return true;
            }
        }

        return Find(origin, size, grid_.voxels) != nullptr;
    }

    void Mask(const Array<uint8>& bits) noexcept {
        for (usize word = 0; word < bits.Size() / 64; ++word) {
            uint64 value = 0;
            for (usize bit = 0; bit < 64; ++bit) {
                value |= static_cast<uint64>(bits[word * 64 + bit]) << bit;
            }

            writer_.WriteU64LE(value);
        }
    }

    void LeafMask(const IntVec3& leaf) noexcept {
        Array<uint8> bits(allocator_);
        REQUIRE(bits.TryResize(VdbLeafVoxels));
        for (const TestVoxel& voxel : grid_.voxels) {
            if (Down(voxel.at, VdbLeafSize) == leaf) {
                bits[SlotOf(voxel.at, 1, VdbLeafSize)] = 1;
            }
        }

        Mask(bits);
    }

    // 한 변이 childSize인 자식 count³개를 가진 안쪽 노드와 그 아래 노드들의 모양이다.
    void Node(const IntVec3& origin, usize slots, int32 childSize, int32 count) noexcept {
        Array<uint8> child(allocator_);
        Array<uint8> active(allocator_);
        REQUIRE(child.TryResize(slots) && active.TryResize(slots));
        const int32 nodeSize = childSize * count;
        for (const TestVoxel& voxel : grid_.voxels) {
            if (Down(voxel.at, nodeSize) == origin) {
                child[SlotOf(voxel.at, childSize, count)] = 1;
            }
        }

        for (const TestTile& tile : grid_.tiles) {
            if (tile.size >= nodeSize || !(Down(tile.origin, nodeSize) == origin)) {
                continue;
            }

            Array<uint8>& mask = tile.size == childSize ? active : child;
            mask[SlotOf(tile.origin, childSize, count)] = 1;
        }

        Mask(child);
        Mask(active);
        writer_.WriteU8(AllValues);
        for (usize slot = 0; slot < slots; ++slot) {
            const TestTile* tile =
                active[slot] != 0 ? FindTile(OriginOf(origin, slot, childSize, count), childSize)
                                  : nullptr;
            Values(tile != nullptr ? tile->value : Unused);
        }

        for (usize slot = 0; slot < slots; ++slot) {
            if (child[slot] == 0) {
                continue;
            }

            const IntVec3 below = OriginOf(origin, slot, childSize, count);
            if (childSize == UpperChildSize) {
                Node(below, LowerSlots, VdbLeafSize, UpperChildSize / VdbLeafSize);
            } else {
                LeafMask(below);
                CHECK(leaves_.TryPushBack(below));
            }
        }
    }

    ByteWriter& writer_;
    const TestGrid& grid_;
    Array<IntVec3> children_;
    // 값을 쓸 leaf다(모양을 쓴 순서).
    Array<IntVec3> leaves_;
    Allocator& allocator_;
};

inline void Text(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

} // namespace writer_detail

// grid들을 이 순서로 담은 파일이다. version은 파일에 적는 판이다.
inline Array<uint8> MakeVdb(Allocator& allocator, Span<const TestGrid* const> grids,
                            uint32 version = 225) noexcept {
    constexpr uint64 Magic = 0x56444220u;
    constexpr uint32 LibraryMajor = 13;
    constexpr usize UuidBytes = 36;
    constexpr usize OffsetCount = 3;
    constexpr StringView TypeNames[VdbMaxComponents] = {"Tree_float_5_4_3", "Tree_vec2s_5_4_3",
                                                        "Tree_vec3s_5_4_3", "Tree_vec4s_5_4_3"};

    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    writer.WriteU64LE(Magic);
    writer.WriteU32LE(version);
    writer.WriteU32LE(LibraryMajor);
    writer.WriteU32LE(0);
    writer.WriteU8(1); // grid 위치를 적는다
    for (usize index = 0; index < UuidBytes; ++index) {
        writer.WriteU8('0');
    }

    writer.WriteU32LE(0); // 파일 메타데이터
    writer.WriteU32LE(static_cast<uint32>(grids.Size()));
    for (const TestGrid* grid : grids) {
        writer_detail::Text(writer, grid->name);
        writer_detail::Text(writer, grid->typeName.IsEmpty() ? TypeNames[grid->componentCount - 1]
                                                             : grid->typeName);
        writer_detail::Text(writer, {});
        const usize offsets = writer.Size();
        for (usize index = 0; index < OffsetCount; ++index) {
            writer.WriteU64LE(0);
        }

        writer.PatchLittleEndian<uint64>(offsets, writer.Size());
        writer.WriteU32LE(0); // 압축 없음
        writer.WriteU32LE(0); // grid 메타데이터
        writer_detail::Text(writer, "AffineMap");
        for (const double element : grid->transform.m) {
            writer.WriteF64LE(element);
        }

        writer.WriteU32LE(1); // 버퍼 수
        writer_detail::TreeWriter(allocator, writer, *grid).Write();
        writer.PatchLittleEndian<uint64>(offsets + 2 * sizeof(uint64), writer.Size());
    }

    CHECK(writer.Status());
    return bytes;
}

} // namespace rocks::vdb_writer_test
