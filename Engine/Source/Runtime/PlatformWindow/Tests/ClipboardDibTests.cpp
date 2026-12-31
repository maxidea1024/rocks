#include "../Private/Common/ClipboardDib.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace {

constexpr usize HeaderBytes = 40;
constexpr usize FileHeaderBytes = 14;

struct Dib {
    Dib() noexcept : bytes(allocator) {
    }

    // 머리 뒤에 extra byte를 둔다.
    bool Make(uint32 headerBytes, uint8 bits, uint8 compression, uint8 colorsUsed,
              usize extra) noexcept {
        if (!bytes.TryResize(headerBytes + extra)) {
            return false;
        }

        for (uint8& byte : bytes) {
            byte = 0;
        }

        bytes[0] = static_cast<uint8>(headerBytes);
        bytes[14] = bits;
        bytes[16] = compression;
        bytes[32] = colorsUsed;
        return true;
    }

    uint32 PixelsAt() noexcept {
        Array<uint8> file(allocator);
        if (!platform::MakeBmpFromDib(bytes.View(), file) ||
            file.Size() != bytes.Size() + FileHeaderBytes || file[0] != 'B' || file[1] != 'M' ||
            (file[2] | uint32{file[3]} << 8) != file.Size() || file[14] != bytes[0]) {
            return 0;
        }

        return file[10] | uint32{file[11]} << 8;
    }

    SystemAllocator allocator;
    Array<uint8> bytes;
};

} // namespace

// 화소의 자리는 머리, 채널 마스크, 팔레트 다음이다.
TEST(ClipboardDib_FindsPixels) {
    Dib dib;
    REQUIRE(dib.Make(HeaderBytes, 32, 0, 0, 16));
    CHECK(dib.PixelsAt() == FileHeaderBytes + HeaderBytes);
    REQUIRE(dib.Make(HeaderBytes, 32, 3, 0, 16));
    CHECK(dib.PixelsAt() == FileHeaderBytes + HeaderBytes + 12);
    REQUIRE(dib.Make(HeaderBytes, 32, 6, 0, 16));
    CHECK(dib.PixelsAt() == FileHeaderBytes + HeaderBytes + 16);
    // 긴 머리(V5)는 마스크를 머리 안에 둔다.
    REQUIRE(dib.Make(124, 32, 3, 0, 16));
    CHECK(dib.PixelsAt() == FileHeaderBytes + 124);
    // 8비트 이하는 색 수가 0이면 모든 색이다.
    REQUIRE(dib.Make(HeaderBytes, 4, 0, 0, 64));
    CHECK(dib.PixelsAt() == FileHeaderBytes + HeaderBytes + 64);
    REQUIRE(dib.Make(HeaderBytes, 4, 0, 3, 64));
    CHECK(dib.PixelsAt() == FileHeaderBytes + HeaderBytes + 12);
}

TEST(ClipboardDib_RejectsShortData) {
    Dib dib;
    Array<uint8> file(dib.allocator);
    CHECK(platform::MakeBmpFromDib({}, file).Error() == ErrorCode::CorruptData);
    REQUIRE(dib.Make(HeaderBytes, 8, 0, 0, 100));
    CHECK(platform::MakeBmpFromDib(dib.bytes.View(), file).Error() == ErrorCode::CorruptData);
    // 옛 머리(12 byte)는 받지 않는다. Windows는 CF_DIB에 넣지 않는다.
    dib.bytes[0] = 12;
    CHECK(platform::MakeBmpFromDib(dib.bytes.View(), file).Error() == ErrorCode::CorruptData);
}
