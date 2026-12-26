#pragma once

#include <Compression/Compression.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/IntVector.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/RepositoryFile.h>
#include <VdbCodec/VdbFile.h>

// VdbCodec 시험이 함께 쓰는 도구다: 고정 자료 읽기와, 규칙을 하나씩 어긴 작은 파일 만들기.
namespace rocks::vdb_test {

inline constexpr StringView FixtureFolder = "/Engine/Source/Developer/VdbCodec/Tests/Fixtures/";
inline constexpr uint64 MaxPackedBytes = uint64{1} << 20;
inline constexpr usize MaxFixtureBytes = usize{32} << 20;
inline constexpr usize MaxFixturePath = 256;

// Fixtures/<name>.gz를 풀어 file에 담는다.
inline bool LoadFixture(StringView name, Array<uint8>& file) noexcept {
    char pathText[MaxFixturePath];
    FixedStringBuilder path{Span<char>(pathText)};
    Array<uint8> packed(file.GetAllocator());
    file.Clear();
    return path.TryAppendFormat("{}{}.gz", FixtureFolder, name) &&
           test::LoadRepositoryFile(path.View(), MaxPackedBytes, packed) &&
           TryDecompressAppend(CompressionFormat::Gzip, packed.View(), MaxFixtureBytes, file);
}

// 32³ 노드 하나, 16³ 노드 하나, leaf 하나인 float grid를 쓴다. 값마다 한 규칙씩 어길 수 있다.
struct SmallFile {
    uint32 version = 225;
    uint32 gridCount = 1;
    // 실제로 쓰는 grid 수다(gridCount는 파일에 적는 수). 둘째부터는 규칙을 어기지 않은 grid다.
    uint32 writtenGrids = 1;
    // 참이면 스트림 파일처럼 grid 위치를 적지 않는다.
    bool stream = false;
    // 비지 않으면 이 고유 이름의 grid를 부모로 가진 인스턴스라고 적는다.
    StringView parentName;
    // 변환 종류의 이름이다.
    StringView mapName = "UniformScaleMap";
    uint32 bufferCount = 1;
    uint32 compression = 0;
    int64 endOffsetDelta = 0;
    // root child의 원점이다(둘째는 secondChild가 참일 때).
    IntVec3 firstOrigin = IntVec3(0, 0, 0);
    bool secondChild = false;
    IntVec3 secondOrigin = IntVec3(4096, 0, 0);
    // root tile이다.
    uint32 tileCount = 0;
    IntVec3 tileOrigins[2];
    // root에 적는 tile·child 개수에 더한다(없는 것을 있다고 적는다).
    uint32 extraTiles = 0;
    uint32 extraChildren = 0;
    // 32³ 노드의 첫 자리(child가 있는 자리)를 active로도 적는다.
    bool activeUnderChild = false;
    uint8 nodeMetadata = 6;
    // 값 부분에 다시 적는 leaf value mask의 첫 word다.
    uint64 leafMask = 0x8000000000000003u;
    uint64 repeatedLeafMask = 0x8000000000000003u;
    // compression이 0이 아닐 때 압축하지 않은 덩어리 크기에 더한다.
    int64 chunkSizeDelta = 0;
};

inline constexpr usize SmallUpperSlots = 32768;
inline constexpr usize SmallLowerSlots = 4096;

inline void WriteText(ByteWriter& writer, StringView text) noexcept {
    writer.WriteU32LE(static_cast<uint32>(text.ByteCount()));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

inline void WriteOrigin(ByteWriter& writer, const IntVec3& origin) noexcept {
    writer.WriteLittleEndian<int32>(origin.x);
    writer.WriteLittleEndian<int32>(origin.y);
    writer.WriteLittleEndian<int32>(origin.z);
}

// 노드의 값 덩어리를 쓴다. leaf는 voxel 번호, 나머지는 0이다.
inline void WriteValues(ByteWriter& writer, const SmallFile& file, usize count,
                        bool ordinals) noexcept {
    writer.WriteU8(file.nodeMetadata);
    if (file.compression != 0) {
        writer.WriteLittleEndian<int64>(-static_cast<int64>(count * sizeof(float)) +
                                        file.chunkSizeDelta);
    }

    for (usize index = 0; index < count; ++index) {
        writer.WriteF32LE(ordinals ? static_cast<float>(index) : 0.0f);
    }
}

// slot 0에 child가 있는 안쪽 노드의 mask 둘과 값이다.
inline void WriteNode(ByteWriter& writer, const SmallFile& file, usize slots,
                      bool activeUnderChild) noexcept {
    for (uint32 mask = 0; mask < 2; ++mask) {
        for (usize word = 0; word < slots / 64; ++word) {
            const bool first = word == 0 && (mask == 0 || activeUnderChild);
            writer.WriteU64LE(first ? 1u : 0u);
        }
    }

    WriteValues(writer, file, slots, false);
}

inline void WriteLeafMask(ByteWriter& writer, uint64 first) noexcept {
    for (uint32 word = 0; word < VdbLeafVoxels / 64; ++word) {
        writer.WriteU64LE(word == 0 ? first : 0u);
    }
}

// grid 하나의 서술과 트리다.
inline void WriteGrid(ByteWriter& writer, const SmallFile& file) noexcept {
    constexpr usize ScaleVectors = 5;

    WriteText(writer, "smoke");
    WriteText(writer, "Tree_float_5_4_3");
    WriteText(writer, file.parentName);
    const usize offsets = writer.Size();
    for (uint32 index = 0; index < 3; ++index) {
        writer.WriteU64LE(0);
    }

    if (!file.stream) {
        writer.PatchLittleEndian<uint64>(offsets, writer.Size());
    }

    writer.WriteU32LE(file.compression);
    writer.WriteU32LE(0); // grid 메타데이터
    WriteText(writer, file.mapName);
    for (usize index = 0; index < 3 * ScaleVectors; ++index) {
        writer.WriteF64LE(1.0);
    }

    writer.WriteU32LE(file.bufferCount);
    writer.WriteF32LE(0.5f);
    writer.WriteU32LE(file.tileCount + file.extraTiles);
    writer.WriteU32LE((file.secondChild ? 2 : 1) + file.extraChildren);
    for (uint32 index = 0; index < file.tileCount; ++index) {
        WriteOrigin(writer, file.tileOrigins[index]);
        writer.WriteF32LE(2.0f);
        writer.WriteU8(1);
    }

    const uint32 children = file.secondChild ? 2 : 1;
    for (uint32 child = 0; child < children; ++child) {
        WriteOrigin(writer, child == 0 ? file.firstOrigin : file.secondOrigin);
        WriteNode(writer, file, SmallUpperSlots, file.activeUnderChild);
        WriteNode(writer, file, SmallLowerSlots, false);
        WriteLeafMask(writer, file.leafMask);
    }

    for (uint32 child = 0; child < children; ++child) {
        WriteLeafMask(writer, file.repeatedLeafMask);
        WriteValues(writer, file, VdbLeafVoxels, true);
    }

    if (!file.stream) {
        writer.PatchLittleEndian<uint64>(
            offsets + 2 * sizeof(uint64),
            static_cast<uint64>(static_cast<int64>(writer.Size()) + file.endOffsetDelta));
    }
}

inline Result<void> MakeSmallFile(const SmallFile& file, Array<uint8>& bytes) noexcept {
    constexpr uint64 Magic = 0x56444220u;
    constexpr usize UuidBytes = 36;

    bytes.Clear();
    ByteWriter writer(bytes);
    writer.WriteU64LE(Magic);
    writer.WriteU32LE(file.version);
    writer.WriteU32LE(13);
    writer.WriteU32LE(0);
    writer.WriteU8(file.stream ? 0 : 1);
    for (usize index = 0; index < UuidBytes; ++index) {
        writer.WriteU8('0');
    }

    writer.WriteU32LE(0); // 파일 메타데이터
    writer.WriteU32LE(file.gridCount);
    SmallFile plain;
    plain.stream = file.stream;
    for (uint32 index = 0; index < file.writtenGrids; ++index) {
        WriteGrid(writer, index == 0 ? file : plain);
    }

    return writer.Status();
}

} // namespace rocks::vdb_test
