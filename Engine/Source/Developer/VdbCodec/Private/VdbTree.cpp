#include "VdbInternal.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <Platform/Memory.h>

namespace rocks::vdb::detail {
namespace {

// 5-4-3 트리의 노드 한 변이다: root 아래 32³ 노드, 그 아래 16³ 노드, 그 아래 8³ leaf.
constexpr uint32 UpperLog2 = 5;
constexpr uint32 LowerLog2 = 4;
constexpr int32 LowerNodeSize = VdbLeafSize << LowerLog2;
constexpr int32 UpperNodeSize = LowerNodeSize << UpperLog2;
constexpr uint32 LeafWords = VdbLeafVoxels / 64;
// leaf의 값 부분(value mask와 압축 메타데이터)이 적어도 차지하는 byte 수다.
constexpr usize MinLeafValueBytes = VdbLeafVoxels / 8 + 1;
constexpr usize Vec3iBytes = 3 * sizeof(int32);

// 값 덩어리 앞에 오는 mask 압축 메타데이터다(io/Compression.h). 비활성 값을 어떻게 저장했는지를
// 말하고, 여기서는 건너뛸 byte 수를 정하는 데만 쓴다.
enum class InactiveStorage : uint8 {
    Background,
    NegativeBackground,
    OneValue,
    MaskOfSigns,
    MaskOfBackgroundAndValue,
    MaskOfTwoValues,
    AllValues
};

uint32 CountActive(Span<const uint64> mask) noexcept {
    uint32 count = 0;
    for (const uint64 word : mask) {
        count += platform::PlatformMath::PopCount64(word);
    }

    return count;
}

// 푼 값 덩어리다. compact이면 active 값만 이어져 있고 아니면 노드의 모든 자리가 있다.
struct StoredValues {
    const uint8* data = nullptr;
    bool compact = false;
};

class TreeReader {
public:
    TreeReader(Allocator& allocator, ByteReader& reader, const ValueLayout& layout,
               uint32 compression, TreePass pass, VdbGrid& out) noexcept
        : allocator_(allocator), reader_(reader), layout_(layout), compression_(compression),
          pass_(pass), out_(out), decoded_(allocator), bloscScratch_(allocator) {
    }

    Result<void> Read() noexcept {
        if (auto read = ReadRoot(); !read) {
            return read;
        }

        if (pass_ != TreePass::Skip && minimum_.x < maximum_.x) {
            out_.bounds = VdbBounds{minimum_, maximum_};
        }

        return pass_ == TreePass::Bounds ? Result<void>::Success() : ReadLeafValues();
    }

private:
    bool ReadMask(Span<uint64> mask) noexcept {
        for (uint64& word : mask) {
            word = reader_.ReadU64LE();
        }

        return !reader_.Failed();
    }

    void LoadValue(const uint8* data, uint32 componentBytes, float* value) const noexcept {
        for (uint32 component = 0; component < layout_.components; ++component) {
            value[component] =
                LoadComponent(data + usize{component} * componentBytes, componentBytes);
        }
    }

    void Include(const IntVec3& low, const IntVec3& high) noexcept {
        minimum_ = IntVec3(math::Min(minimum_.x, low.x), math::Min(minimum_.y, low.y),
                           math::Min(minimum_.z, low.z));
        maximum_ = IntVec3(math::Max(maximum_.x, high.x), math::Max(maximum_.y, high.y),
                           math::Max(maximum_.z, high.z));
    }

    void IncludeTile(const IntVec3& origin, int32 size) noexcept {
        Include(origin, IntVec3(origin.x + size, origin.y + size, origin.z + size));
    }

    // word 하나가 x 단면이고 그 안의 byte가 y, bit가 z다.
    void IncludeLeaf(const VdbLeaf& leaf) noexcept {
        uint64 merged = 0;
        int32 firstX = VdbLeafSize;
        int32 lastX = -1;
        for (int32 x = 0; x < VdbLeafSize; ++x) {
            if (leaf.active[x] != 0) {
                firstX = math::Min(firstX, x);
                lastX = x;
                merged |= leaf.active[x];
            }
        }

        if (merged == 0) {
            return;
        }

        int32 firstY = VdbLeafSize;
        int32 lastY = -1;
        uint32 rows = 0;
        for (int32 y = 0; y < VdbLeafSize; ++y) {
            const uint32 row = static_cast<uint32>(merged >> (y * VdbLeafSize)) & 0xFFu;
            if (row != 0) {
                firstY = math::Min(firstY, y);
                lastY = y;
                rows |= row;
            }
        }

        const int32 firstZ = static_cast<int32>(platform::PlatformMath::CountTrailingZeros32(rows));
        const int32 lastZ =
            31 - static_cast<int32>(platform::PlatformMath::CountLeadingZeros32(rows));
        const IntVec3& origin = leaf.origin;
        Include(IntVec3(origin.x + firstX, origin.y + firstY, origin.z + firstZ),
                IntVec3(origin.x + lastX + 1, origin.y + lastY + 1, origin.z + lastZ + 1));
    }

    // 값 덩어리의 byte를 Skip하거나(wanted가 거짓) 풀어서 stored로 준다. stored는 다음
    // ReadValues까지 유효하다.
    Result<void> ReadValues(uint32 capacity, uint32 activeCount, bool wanted,
                            StoredValues& stored) noexcept {
        const uint8 metadata = reader_.ReadU8();
        if (reader_.Failed() || metadata > static_cast<uint8>(InactiveStorage::AllValues)) {
            return Corrupt();
        }

        const InactiveStorage inactive = static_cast<InactiveStorage>(metadata);
        usize inactiveValues = 0;
        if (inactive == InactiveStorage::OneValue ||
            inactive == InactiveStorage::MaskOfBackgroundAndValue) {
            inactiveValues = 1;
        } else if (inactive == InactiveStorage::MaskOfTwoValues) {
            inactiveValues = 2;
        }

        const bool hasSelectionMask = inactive == InactiveStorage::MaskOfSigns ||
                                      inactive == InactiveStorage::MaskOfBackgroundAndValue ||
                                      inactive == InactiveStorage::MaskOfTwoValues;
        reader_.Skip(inactiveValues * layout_.FullSize() + (hasSelectionMask ? capacity / 8 : 0));

        stored.compact =
            (compression_ & CompressActiveMask) != 0 && inactive != InactiveStorage::AllValues;
        const uint32 count = stored.compact ? activeCount : capacity;
        const usize bytes = count * layout_.StoredSize();
        if (count != 0 || !layout_.skipsEmptyChunk) {
            if (auto read = ReadChunk(bytes, wanted, stored.data); !read) {
                return read;
            }
        }

        return reader_.Failed() ? Corrupt() : Result<void>::Success();
    }

    Result<void> ReadChunk(usize bytes, bool wanted, const uint8*& data) noexcept {
        if ((compression_ & (CompressBlosc | CompressZip)) != 0) {
            const int64 size = reader_.ReadLittleEndian<int64>();
            if (reader_.Failed()) {
                return Corrupt();
            }

            // 0 이하는 압축하지 않은 덩어리의 크기를 뒤집은 값이다.
            if (size > 0) {
                const Span<const uint8> packed = reader_.Take(static_cast<usize>(size));
                if (reader_.Failed()) {
                    return Corrupt();
                }

                return wanted ? Decode(packed, bytes, data) : Result<void>::Success();
            }

            if (uint64{0} - static_cast<uint64>(size) != bytes) {
                return Corrupt();
            }
        }

        data = reader_.Take(bytes).Data();
        return reader_.Failed() ? Corrupt() : Result<void>::Success();
    }

    Result<void> Decode(Span<const uint8> packed, usize bytes, const uint8*& data) noexcept {
        decoded_.Clear();
        auto grown = decoded_.TryAppendUninitialized(bytes);
        if (!grown) {
            return Result<void>::Failure(grown.Error());
        }

        data = decoded_.Data();
        const bool blosc = (compression_ & CompressBlosc) != 0;
        if (!decompressor_.HasValue()) {
            auto created = Decompressor::TryCreate(
                blosc ? CompressionFormat::Lz4 : CompressionFormat::Zlib, allocator_);
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            decompressor_.Emplace(Move(created.Value()));
        }

        if (blosc) {
            return DecodeBlosc(packed, grown.Value(), decompressor_.Value(), bloscScratch_);
        }

        auto written = decompressor_.Value().TryDecompress(packed, grown.Value());
        if (!written && written.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(written.Error());
        }

        return written && written.Value() == bytes ? Result<void>::Success() : Corrupt();
    }

    Result<void> ReadRoot() noexcept {
        reader_.Skip(layout_.FullSize()); // 배경값
        const usize tileCount = reader_.ReadU32LE();
        const usize childCount = reader_.ReadU32LE();
        const usize tileBytes = Vec3iBytes + layout_.FullSize() + 1;
        if (reader_.Failed() || tileCount > reader_.Remaining() / tileBytes ||
            childCount > reader_.Remaining() / Vec3iBytes) {
            return Corrupt();
        }

        // 같은 자리를 두 번 채운 파일을 찾으려고 tile과 child의 원점을 모두 모은다.
        Array<IntVec3> origins(allocator_);
        for (usize index = 0; index < tileCount; ++index) {
            VdbTile tile;
            tile.size = UpperNodeSize;
            if (auto read = ReadRootOrigin(tile.origin); !read) {
                return read;
            }

            if (auto pushed = origins.TryPushBack(tile.origin); !pushed) {
                return pushed;
            }

            const Span<const uint8> value = reader_.Take(layout_.FullSize());
            const bool active = reader_.ReadU8() != 0;
            if (reader_.Failed()) {
                return Corrupt();
            }

            if (!active || pass_ == TreePass::Skip) {
                continue;
            }

            IncludeTile(tile.origin, tile.size);
            if (pass_ == TreePass::Values) {
                LoadValue(value.Data(), layout_.fullBytes, tile.value);
                if (auto pushed = out_.tiles.TryPushBack(tile); !pushed) {
                    return pushed;
                }
            }
        }

        // 라이브러리는 언제나 원점 순서로 쓰고, topology는 파일 순서로, 값은 원점 순서로 읽는다.
        // 다른 순서의 파일은 값이 어느 순서인지 알 수 없어 받지 않는다.
        for (usize index = 0; index < childCount; ++index) {
            IntVec3 origin;
            if (auto read = ReadRootOrigin(origin); !read) {
                return read;
            }

            if (index != 0 && !Precedes(origins.Last(), origin)) {
                return Corrupt();
            }

            if (auto pushed = origins.TryPushBack(origin); !pushed) {
                return pushed;
            }

            if (auto read = ReadNode<UpperLog2>(origin, LowerNodeSize); !read) {
                return read;
            }
        }

        algo::Sort(origins.View(), &Precedes);
        for (usize index = 1; index < origins.Size(); ++index) {
            if (origins[index - 1] == origins[index]) {
                return Corrupt();
            }
        }

        return Result<void>::Success();
    }

    static bool Precedes(const IntVec3& left, const IntVec3& right) noexcept {
        if (left.x != right.x) {
            return left.x < right.x;
        }

        return left.y != right.y ? left.y < right.y : left.z < right.z;
    }

    Result<void> ReadRootOrigin(IntVec3& origin) noexcept {
        int32 parts[3];
        for (int32& part : parts) {
            part = reader_.ReadLittleEndian<int32>();
        }

        if (reader_.Failed()) {
            return Corrupt();
        }

        for (const int32 part : parts) {
            if (part % UpperNodeSize != 0) {
                return Corrupt();
            }

            // 상자의 끝(제외)이 int32를 넘는 자리다.
            if (part > NumericLimits<int32>::Max() - UpperNodeSize) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }
        }

        origin = IntVec3(parts[0], parts[1], parts[2]);
        return Result<void>::Success();
    }

    // 안쪽 노드 하나와 그 아래 topology다. childSize는 자리 하나의 voxel 변 길이다.
    template <uint32 Log2>
    Result<void> ReadNode(const IntVec3& origin, int32 childSize) noexcept {
        constexpr uint32 SlotCount = 1u << (3 * Log2);
        constexpr uint32 WordCount = SlotCount / 64;
        constexpr uint32 AxisMask = (1u << Log2) - 1;

        uint64 children[WordCount];
        uint64 active[WordCount];
        if (!ReadMask(Span<uint64>(children, WordCount)) ||
            !ReadMask(Span<uint64>(active, WordCount))) {
            return Corrupt();
        }

        for (uint32 word = 0; word < WordCount; ++word) {
            if ((children[word] & active[word]) != 0) {
                return Corrupt();
            }
        }

        const auto slotOrigin = [&](uint32 slot) noexcept {
            return IntVec3(origin.x + static_cast<int32>(slot >> (2 * Log2)) * childSize,
                           origin.y + static_cast<int32>((slot >> Log2) & AxisMask) * childSize,
                           origin.z + static_cast<int32>(slot & AxisMask) * childSize);
        };

        const uint32 activeCount = CountActive(Span<const uint64>(active, WordCount));
        const bool wantsValues = pass_ == TreePass::Values && activeCount != 0;
        StoredValues stored;
        if (auto read = ReadValues(SlotCount, activeCount, wantsValues, stored); !read) {
            return read;
        }

        uint32 ordinal = 0;
        for (uint32 word = 0; word < WordCount && pass_ != TreePass::Skip; ++word) {
            for (uint64 bits = active[word]; bits != 0; bits &= bits - 1) {
                const uint32 slot = word * 64 + platform::PlatformMath::CountTrailingZeros64(bits);
                VdbTile tile;
                tile.origin = slotOrigin(slot);
                tile.size = childSize;
                IncludeTile(tile.origin, tile.size);
                if (wantsValues) {
                    const usize position = stored.compact ? ordinal : slot;
                    LoadValue(stored.data + position * layout_.StoredSize(), layout_.storedBytes,
                              tile.value);
                    if (auto pushed = out_.tiles.TryPushBack(tile); !pushed) {
                        return pushed;
                    }
                }

                ++ordinal;
            }
        }

        for (uint32 word = 0; word < WordCount; ++word) {
            for (uint64 bits = children[word]; bits != 0; bits &= bits - 1) {
                const IntVec3 child =
                    slotOrigin(word * 64 + platform::PlatformMath::CountTrailingZeros64(bits));
                Result<void> read = Result<void>::Success();
                if constexpr (Log2 == UpperLog2) {
                    read = ReadNode<LowerLog2>(child, VdbLeafSize);
                } else {
                    read = ReadLeafMask(child);
                }

                if (!read) {
                    return read;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadLeafMask(const IntVec3& origin) noexcept {
        VdbLeaf leaf;
        leaf.origin = origin;
        if (!ReadMask(Span<uint64>(leaf.active, LeafWords))) {
            return Corrupt();
        }

        ++leafCount_;
        if (pass_ == TreePass::Skip) {
            return Result<void>::Success();
        }

        IncludeLeaf(leaf);
        if (pass_ == TreePass::Bounds) {
            return Result<void>::Success();
        }

        activeVoxels_ += CountActive(Span<const uint64>(leaf.active, LeafWords));
        return out_.leaves.TryPushBack(leaf);
    }

    // topology 뒤에 leaf의 값이 같은 순서로 놓인다.
    Result<void> ReadLeafValues() noexcept {
        if (leafCount_ > reader_.Remaining() / MinLeafValueBytes) {
            return Corrupt();
        }

        if (auto reserved = out_.values.TryReserve(activeVoxels_ * layout_.components); !reserved) {
            return reserved;
        }

        usize kept = 0;
        for (usize index = 0; index < leafCount_; ++index) {
            uint64 active[LeafWords];
            if (!ReadMask(Span<uint64>(active, LeafWords))) {
                return Corrupt();
            }

            const uint32 activeCount = CountActive(Span<const uint64>(active, LeafWords));
            const bool wantsValues = pass_ == TreePass::Values && activeCount != 0;
            StoredValues stored;
            if (pass_ == TreePass::Values &&
                platform::MemoryCompare(active, out_.leaves[index].active, sizeof(active)) != 0) {
                return Corrupt();
            }

            if (auto read = ReadValues(VdbLeafVoxels, activeCount, wantsValues, stored); !read) {
                return read;
            }

            if (!wantsValues) {
                continue;
            }

            // active voxel이 없는 leaf는 뺀다.
            VdbLeaf leaf = out_.leaves[index];
            leaf.firstValue = out_.values.Size();
            out_.leaves[kept] = leaf;
            ++kept;
            if (auto appended = AppendLeafValues(leaf, activeCount, stored); !appended) {
                return appended;
            }
        }

        return pass_ == TreePass::Values ? out_.leaves.TryResize(kept) : Result<void>::Success();
    }

    Result<void> AppendLeafValues(const VdbLeaf& leaf, uint32 activeCount,
                                  const StoredValues& stored) noexcept {
        auto target = out_.values.TryAppendUninitialized(usize{activeCount} * layout_.components);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        float* value = target.Value().Data();
        uint32 ordinal = 0;
        for (uint32 word = 0; word < LeafWords; ++word) {
            for (uint64 bits = leaf.active[word]; bits != 0; bits &= bits - 1) {
                const uint32 voxel = word * 64 + platform::PlatformMath::CountTrailingZeros64(bits);
                const usize position = stored.compact ? ordinal : voxel;
                LoadValue(stored.data + position * layout_.StoredSize(), layout_.storedBytes,
                          value);
                value += layout_.components;
                ++ordinal;
            }
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    ByteReader& reader_;
    const ValueLayout& layout_;
    uint32 compression_;
    TreePass pass_;
    VdbGrid& out_;
    Array<uint8> decoded_;
    Array<uint8> bloscScratch_;
    Optional<Decompressor> decompressor_;
    usize leafCount_ = 0;
    usize activeVoxels_ = 0;
    IntVec3 minimum_ = IntVec3(NumericLimits<int32>::Max(), NumericLimits<int32>::Max(),
                               NumericLimits<int32>::Max());
    IntVec3 maximum_ = IntVec3(NumericLimits<int32>::Min(), NumericLimits<int32>::Min(),
                               NumericLimits<int32>::Min());
};

} // namespace

ValueLayout MakeValueLayout(const VdbGridInfo& info, bool savedAsHalf) noexcept {
    ValueLayout layout;
    layout.components = info.componentCount;
    layout.fullBytes = info.valueType == VdbValueType::Double  ? 8
                       : info.valueType == VdbValueType::Float ? 4
                                                               : 2;
    // 라이브러리의 half 저장은 float·double의 스칼라와 2·3성분 벡터에만 있다(RealToHalf). 나머지는
    // 표시가 붙어 있어도 원래 타입으로 저장한다.
    const bool converted = savedAsHalf && info.valueType != VdbValueType::Half &&
                           info.componentCount < VdbMaxComponents;
    layout.storedBytes = converted ? 2 : layout.fullBytes;
    layout.skipsEmptyChunk = converted;
    return layout;
}

float LoadComponent(const uint8* data, uint32 componentBytes) noexcept {
    if (componentBytes == 2) {
        return Float16::FromBits(LoadLittleEndian<uint16>(data)).ToFloat();
    }

    ByteReader reader(Span<const uint8>(data, componentBytes));
    return componentBytes == 4 ? reader.ReadF32LE() : static_cast<float>(reader.ReadF64LE());
}

Result<void> ReadTree(Allocator& allocator, ByteReader& reader, const ValueLayout& layout,
                      uint32 compression, TreePass pass, VdbGrid& out) noexcept {
    return TreeReader(allocator, reader, layout, compression, pass, out).Read();
}

} // namespace rocks::vdb::detail
