#include <ContentHashing/ContentHasher.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

// 엔진 콘텐츠 해시 계산기 시험이다(Docs/Design/ContentHash.ko.md CH1·CH2):
// - ContentHasher는 BLAKE3-256(Blake3Hasher)과 byte가 같고, 공식 값(빈 입력·"abc")과 같다(CH1).
// - 조각 입력·Finish 뒤 재시작·Reset.
// - HashFileContent: 여러 조각 + 끝 조각·읽던 위치부터·빈 파일은 한 번에 구한 값·크기와 같고, 빈
//   buffer는 InvalidArgument다.
using namespace rocks;

namespace content_hasher_tests_file {

// 시험 입력 크기와 읽기 조각 크기다(조각 여럿 + 끝 조각).
constexpr usize InputBytes = 1000;
constexpr usize ChunkBytes = 7;
constexpr usize SkippedBytes = 100;

void FillInput(uint8 (&bytes)[InputBytes]) noexcept {
    for (usize index = 0; index < InputBytes; ++index) {
        bytes[index] = static_cast<uint8>(index * 13 + 5);
    }
}

// BLAKE3 공식 구현(b3sum)의 빈 입력과 "abc" 값이다.
constexpr StringView EmptyBlake3 =
    "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262";
constexpr StringView AbcBlake3 = "6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85";

bool HexIs(const ContentHash& hash, StringView expected) noexcept {
    char hex[ContentHash::HexBytes + 1];
    hash.ToHex(hex);
    return StringView(hex, ContentHash::HexBytes) == expected;
}

bool SameAsBlake3(const ContentHash& hash, Span<const uint8> data) noexcept {
    return hash == Blake3Hasher::Hash(data);
}

// 작업 디렉터리의 시험 파일이다(소멸 때 지운다).
struct ScratchFile {
    ScratchFile() noexcept {
        FixedStringBuilder text{Span<char>(path)};
        (void)text.TryAppendFormat("rocks-contenthash-{}.bin", platform::CurrentProcessId());
        length = text.ByteCount();
    }

    ~ScratchFile() noexcept {
        (void)platform::PhysicalFileSystem().Delete(path, length);
    }

    bool Write(Span<const uint8> bytes) noexcept {
        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path, length,
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const bool written = static_cast<bool>(file.WriteAll(bytes.Data(), bytes.Size()).status);
        return static_cast<bool>(file.Close()) && written;
    }

    bool OpenRead(platform::File& file) noexcept {
        return static_cast<bool>(file.Open(platform::PhysicalFileSystem(), path, length,
                                           platform::FileOpenMode::ReadExisting));
    }

    char path[96]{};
    usize length = 0;
};

// ContentHasher는 BLAKE3와 byte가 같고, 조각 입력·재시작·Reset이 한 번에 넣은 값과
// 같다.
TEST(ContentHashing_ContentHasherIsBlake3) {
    uint8 bytes[InputBytes];
    FillInput(bytes);
    const Span<const uint8> data(bytes, InputBytes);
    const ContentHash whole = ContentHasher::Hash(data);
    CHECK(SameAsBlake3(whole, data));
    CHECK(SameAsBlake3(ContentHasher::Hash(Span<const uint8>()), Span<const uint8>()));
    const uint8 abc[] = {'a', 'b', 'c'};
    CHECK(HexIs(ContentHasher::Hash(Span<const uint8>()), EmptyBlake3));
    CHECK(HexIs(ContentHasher::Hash(Span<const uint8>(abc)), AbcBlake3));

    ContentHasher hasher;
    for (usize offset = 0; offset < InputBytes; offset += ChunkBytes) {
        const usize left = InputBytes - offset;
        hasher.Update(data.Slice(offset, left < ChunkBytes ? left : ChunkBytes));
    }

    CHECK(hasher.Finish() == whole);
    hasher.Update(data);
    CHECK(hasher.Finish() == whole);
    hasher.Update(data.Left(SkippedBytes));
    hasher.Reset();
    CHECK(hasher.Finish() == ContentHasher::Hash(Span<const uint8>()));
}

// 여러 조각·읽던 위치·빈 파일: 한 번에 구한 값·크기와 같다.
TEST(ContentHashing_HashFileContentMatchesWholeHash) {
    uint8 bytes[InputBytes];
    FillInput(bytes);
    ScratchFile scratch;
    REQUIRE(scratch.Write(Span<const uint8>(bytes, InputBytes)));
    uint8 buffer[ChunkBytes];
    ContentHash hash;
    uint64 read = 0;
    {
        platform::File file;
        REQUIRE(scratch.OpenRead(file));
        REQUIRE(HashFileContent(file, Span<uint8>(buffer, ChunkBytes), hash, read));
        CHECK(read == InputBytes &&
              hash == ContentHasher::Hash(Span<const uint8>(bytes, InputBytes)));
        CHECK(file.Close());
    }

    {
        platform::File file;
        REQUIRE(scratch.OpenRead(file));
        uint8 skipped[SkippedBytes];
        REQUIRE(file.ReadExact(skipped, sizeof(skipped)).status);
        REQUIRE(HashFileContent(file, Span<uint8>(buffer, ChunkBytes), hash, read));
        CHECK(read == InputBytes - SkippedBytes &&
              hash == ContentHasher::Hash(
                          Span<const uint8>(bytes + SkippedBytes, InputBytes - SkippedBytes)));
        CHECK(file.Close());
    }

    REQUIRE(scratch.Write(Span<const uint8>()));
    {
        platform::File file;
        REQUIRE(scratch.OpenRead(file));
        REQUIRE(HashFileContent(file, Span<uint8>(buffer, ChunkBytes), hash, read));
        CHECK(read == 0 && hash == ContentHasher::Hash(Span<const uint8>()));
        CHECK(file.Close());
    }
}

// 빈 buffer는 InvalidArgument이고 hash를 바꾸지 않는다.
TEST(ContentHashing_HashFileContentRejectsEmptyBuffer) {
    ScratchFile scratch;
    const uint8 one[] = {1};
    REQUIRE(scratch.Write(Span<const uint8>(one, 1)));
    platform::File file;
    REQUIRE(scratch.OpenRead(file));
    ContentHash hash;
    hash.bytes[0] = 0x5A;
    uint64 read = 0;
    CHECK(HashFileContent(file, Span<uint8>(), hash, read).Error() == ErrorCode::InvalidArgument);
    CHECK(hash.bytes[0] == 0x5A);
    CHECK(file.Close());
}

} // namespace content_hasher_tests_file
