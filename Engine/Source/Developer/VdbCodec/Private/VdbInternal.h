#pragma once

#include <Compression/Compression.h>
#include <Core/Containers/Array.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Optional.h>
#include <VdbCodec/VdbFile.h>

// VDB 트리와 압축의 내부 부분이다(Docs/Design/Renderer 48.11절 3). 배치의 근거는 OpenVDB 13.0.0의
// tree/·io/Compression.cc와 c-blosc 1.21의 blosc.c다.
namespace rocks::vdb::detail {

// grid 압축 bit다(OpenVDB io/Compression.h).
enum CompressionFlag : uint32 {
    CompressZip = 1,
    CompressActiveMask = 2,
    CompressBlosc = 4,
    CompressKnown = CompressZip | CompressActiveMask | CompressBlosc
};

inline Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 저장한 값 하나의 모양이다.
struct ValueLayout {
    uint32 components = 0;
    // 배경값·root tile·비활성 값의 성분 byte 수다.
    uint32 fullBytes = 0;
    // 값 덩어리의 성분 byte 수다(half로 저장하면 2).
    uint32 storedBytes = 0;
    // 값이 없는 덩어리를 통째로 생략하는 경로(OpenVDB HalfReader)인지다.
    bool skipsEmptyChunk = false;

    constexpr usize FullSize() const noexcept {
        return usize{components} * fullBytes;
    }

    constexpr usize StoredSize() const noexcept {
        return usize{components} * storedBytes;
    }
};

ValueLayout MakeValueLayout(const VdbGridInfo& info, bool savedAsHalf) noexcept;

// little-endian 실수 하나(componentBytes 2·4·8)를 float로 읽는다.
float LoadComponent(const uint8* data, uint32 componentBytes) noexcept;

// Blosc 1.x frame 하나를 output에 푼다. output 크기는 원본 크기와 같아야 한다. scratch는 shuffle을
// 되돌리는 작업 메모리다. LZ4가 아닌 codec·bit shuffle은 Unsupported다.
ROCKS_VDBCODEC_API Result<void> DecodeBlosc(Span<const uint8> frame, Span<uint8> output,
                                            Decompressor& lz4, Array<uint8>& scratch) noexcept;

// 트리를 훑는 방법이다.
enum class TreePass : uint8 {
    // 끝 위치만 찾는다(스트림 파일의 다음 grid).
    Skip,
    // active 범위만 구한다.
    Bounds,
    // 값까지 읽는다.
    Values
};

// 트리 하나(topology와 값)를 reader 위치부터 읽는다. reader는 배경값 바로 앞(버퍼 수 다음)에 있어야
// 하고, 성공하면 트리 끝에 있다(Bounds는 topology 끝에서 멈춘다). Values는 out의 모든 칸을,
// Bounds는 out.bounds만 채운다.
Result<void> ReadTree(Allocator& allocator, ByteReader& reader, const ValueLayout& layout,
                      uint32 compression, TreePass pass, VdbGrid& out) noexcept;

} // namespace rocks::vdb::detail
