#include "SaveGameTestSupport.h"

#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Hash/Crc32.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace save_file_tests_file {

using namespace rocks::savegametest;

// 세이브 파일 형식 시험이다(Docs/Design/SaveGame.ko.md 4절).

// 헤더 안 필드의 위치다.
constexpr usize VersionAt = 4;
constexpr usize HeaderBytesAt = 6;
constexpr usize KindAt = 8;
constexpr usize FlagsAt = 12;
constexpr usize SavedAtAt = 16;
constexpr usize ContentBytesAt = 44;
constexpr usize StoredBytesAt = 52;
constexpr usize HashAt = 60;
constexpr usize NameBytesAt = 92;
constexpr usize NameAt = 93;

// 압축이 잘되는 내용이다.
bool FillRepeating(Array<uint8>& out, usize bytes) noexcept {
    if (!out.TryResize(bytes)) {
        return false;
    }

    for (usize index = 0; index < bytes; ++index) {
        out[index] = static_cast<uint8>(index % 7);
    }

    return true;
}

// 압축되지 않는 내용이다(고정 seed).
bool FillNoise(Array<uint8>& out, usize bytes) noexcept {
    if (!out.TryResize(bytes)) {
        return false;
    }

    uint64 state = 0x9e3779b97f4a7c15ull;
    for (usize index = 0; index < bytes; ++index) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        out[index] = static_cast<uint8>(state >> 32);
    }

    return true;
}

// 헤더를 고친 뒤 CRC를 다시 맞춘다. 그래야 CRC 뒤의 검사까지 간다.
void Reseal(Array<uint8>& file) noexcept {
    const usize headerBytes =
        ByteReader(Span<const uint8>(file.Data() + HeaderBytesAt, 2)).ReadU16LE();
    const uint32 crc = Crc32(Span<const uint8>(file.Data(), headerBytes - 4));
    ByteWriter(file).PatchLittleEndian<uint32>(headerBytes - 4, crc);
}

ErrorCode CheckError(Span<const uint8> file) noexcept {
    const auto checked = CheckSaveFile(file);
    return checked ? ErrorCode::None : checked.Error();
}

TEST(SaveGame_FileLayout) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    const StringView text = "hello";
    REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(), TextBytes(text), file));

    // 해시와 CRC를 뺀 모든 byte다. 형식을 바꾸면 버전을 올리고 이 표를 함께 고친다.
    const uint8 before[] = {
        'R',  'S',  'A',  'V',  0x01, 0x00, 0x65, 0x00, // magic, 버전 1, 헤더 101 byte
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // 객체, flags 없음
    };
    REQUIRE(file.Size() == 101 + text.ByteCount());
    CHECK(SameBytes(Span<const uint8>(file.Data(), sizeof(before)),
                    Span<const uint8>(before, sizeof(before))));
    ByteReader reader(file.View());
    REQUIRE(reader.Skip(SavedAtAt));
    // 2026-12-22 09:30 UTC다(0001-01-01부터 센 100 ns).
    const uint8 savedAt[] = {0x00, 0x1c, 0x67, 0x26, 0x0e, 0x60, 0xdf, 0x08};
    CHECK(SameBytes(reader.Take(8), Span<const uint8>(savedAt, sizeof(savedAt))));
    CHECK(reader.ReadU32LE() == 3);
    const uint8 classId[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
                             0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10};
    CHECK(SameBytes(reader.Take(16), Span<const uint8>(classId, sizeof(classId))));
    CHECK(reader.ReadU64LE() == 5);
    CHECK(reader.ReadU64LE() == 5);
    CHECK(reader.Position() == HashAt);
    const ContentHash hash = ContentHasher::Hash(TextBytes(text));
    CHECK(SameBytes(reader.Take(32), Span<const uint8>(hash.bytes, 32)));
    CHECK(reader.ReadU8() == 4);
    CHECK(SameBytes(reader.Take(4), TextBytes("Main")));
    CHECK(reader.ReadU32LE() == Crc32(Span<const uint8>(file.Data(), 97)));
    CHECK(SameBytes(reader.Take(5), TextBytes(text)));
    CHECK(reader.AtEnd());
}

// 압축한 파일의 헤더다. 압축 결과는 라이브러리 버전마다 다를 수 있어 크기와 해시로 확인한다.
TEST(SaveGame_CompressedFileLayout) {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    REQUIRE(FillRepeating(content, 5000));
    Array<uint8> file(allocator);
    REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), file));
    REQUIRE(file.Size() > 101);
    const Span<const uint8> stored(file.Data() + 101, file.Size() - 101);
    ByteReader reader(file.View());
    REQUIRE(reader.Skip(FlagsAt));
    CHECK(reader.ReadU32LE() == 1);
    REQUIRE(reader.Skip(ContentBytesAt - reader.Position()));
    CHECK(reader.ReadU64LE() == 5000);
    CHECK(reader.ReadU64LE() == stored.Size());
    CHECK(stored.Size() < 5000);
    const ContentHash hash = ContentHasher::Hash(stored);
    CHECK(SameBytes(reader.Take(32), Span<const uint8>(hash.bytes, 32)));
}

TEST(SaveGame_FileRoundTrip) {
    SystemAllocator allocator;
    const usize sizes[] = {0, 1, MinCompressedSaveBytes - 1, MinCompressedSaveBytes, 5000, 300000};
    for (const usize bytes : sizes) {
        for (const bool noise : {false, true}) {
            Array<uint8> content(allocator);
            REQUIRE(noise ? FillNoise(content, bytes) : FillRepeating(content, bytes));
            Array<uint8> file(allocator);
            SaveDescription description = MakeDescription(7);
            description.kind = SaveContentKind::WorldState;
            REQUIRE(EncodeSaveFile(MakeKey("Auto_Save-1", 4), description, content.View(), file));

            Array<uint8> restored(allocator);
            REQUIRE(restored.TryPushBack(uint8{9}));
            const auto header = DecodeSaveFile(file.View(), restored);
            REQUIRE(header);
            CHECK(SameBytes(restored.View(), content.View()));
            CHECK(header.Value().compressed == (bytes >= MinCompressedSaveBytes && !noise));
            CHECK(header.Value().contentBytes == bytes);
            CHECK(header.Value().SlotName() == "Auto_Save-1");
            CHECK(header.Value().description.kind == SaveContentKind::WorldState);
            CHECK(header.Value().description.savedAt.Ticks() == description.savedAt.Ticks());
            CHECK(header.Value().description.dataVersion == 7);
            CHECK(header.Value().description.classId == description.classId);
        }
    }
}

TEST(SaveGame_FileEncodesTheSameBytesEveryTime) {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    REQUIRE(FillRepeating(content, 5000));
    Array<uint8> first(allocator);
    Array<uint8> second(allocator);
    REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), first));
    REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), second));
    CHECK(SameBytes(first.View(), second.View()));
}

TEST(SaveGame_FileDetectsEveryCutAndFlip) {
    SystemAllocator allocator;
    for (const usize bytes : {usize{40}, usize{1500}}) {
        Array<uint8> content(allocator);
        REQUIRE(FillRepeating(content, bytes));
        Array<uint8> file(allocator);
        REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), file));

        Array<uint8> restored(allocator);
        for (usize cut = 0; cut < file.Size(); ++cut) {
            const auto decoded = DecodeSaveFile(Span<const uint8>(file.Data(), cut), restored);
            REQUIRE(!decoded);
            REQUIRE(decoded.Error() == ErrorCode::CorruptData);
            REQUIRE(restored.IsEmpty());
        }

        for (usize index = 0; index < file.Size(); ++index) {
            for (uint32 bit = 0; bit < 8; ++bit) {
                file[index] = static_cast<uint8>(file[index] ^ (1u << bit));
                const auto decoded = DecodeSaveFile(file.View(), restored);
                REQUIRE(!decoded);
                REQUIRE(decoded.Error() == ErrorCode::CorruptData);
                file[index] = static_cast<uint8>(file[index] ^ (1u << bit));
            }
        }

        REQUIRE(DecodeSaveFile(file.View(), restored));
        REQUIRE(file.TryPushBack(uint8{0}));
        CHECK(CheckError(file.View()) == ErrorCode::CorruptData);
    }
}

// CRC가 맞아도 뜻이 틀린 헤더를 거부한다.
TEST(SaveGame_FileRejectsForgedHeaders) {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    REQUIRE(FillRepeating(content, 40));
    Array<uint8> valid(allocator);
    REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), valid));

    struct Forgery {
        usize at;
        uint8 value;
        ErrorCode expected;
    };

    constexpr Forgery Forgeries[] = {
        {VersionAt, 0, ErrorCode::CorruptData},          // 버전 0은 없다
        {VersionAt, 2, ErrorCode::Unsupported},          // 새 엔진의 형식
        {KindAt, 0, ErrorCode::CorruptData},             // 모르는 종류
        {KindAt, 3, ErrorCode::CorruptData},             //
        {FlagsAt, 1, ErrorCode::CorruptData},            // 압축했는데 줄지 않았다
        {FlagsAt, 2, ErrorCode::CorruptData},            // 모르는 flag
        {SavedAtAt + 7, 0x80, ErrorCode::CorruptData},   // 음수 시각
        {SavedAtAt + 7, 0x7f, ErrorCode::CorruptData},   // 범위를 넘는 시각
        {ContentBytesAt, 41, ErrorCode::CorruptData},    // 크기가 서로 다름
        {ContentBytesAt + 7, 1, ErrorCode::CorruptData}, // 상한을 넘는 크기
        {StoredBytesAt, 39, ErrorCode::CorruptData},     // 파일 크기와 다름
        {HashAt, 0, ErrorCode::CorruptData},             // 다른 해시
        {NameBytesAt, 3, ErrorCode::CorruptData},        // 헤더에 남는 byte
        {NameBytesAt, 5, ErrorCode::CorruptData},        // 헤더를 넘는 이름
        {NameAt, '/', ErrorCode::CorruptData},           // 쓸 수 없는 이름
    };
    for (const Forgery& forgery : Forgeries) {
        Array<uint8> file(allocator);
        REQUIRE(file.TryAppend(valid.View()));
        REQUIRE(file[forgery.at] != forgery.value);
        file[forgery.at] = forgery.value;
        Reseal(file);
        CHECK(CheckError(file.View()) == forgery.expected);
    }

    // 헤더 크기가 앞부분보다 작거나 상한을 넘는다.
    for (const uint16 headerBytes : {uint16{0}, uint16{11}, uint16{1025}, uint16{0xffff}}) {
        Array<uint8> file(allocator);
        REQUIRE(file.TryAppend(valid.View()));
        REQUIRE(file.TryResize(3000));
        ByteWriter(file).PatchLittleEndian<uint16>(HeaderBytesAt, headerBytes);
        CHECK(CheckError(file.View()) == ErrorCode::CorruptData);
    }
}

// 해시까지 맞는 파일의 압축 내용이 헤더의 크기와 다르면 손상이다.
TEST(SaveGame_FileRejectsWrongCompressedSize) {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    REQUIRE(FillRepeating(content, 5000));
    Array<uint8> valid(allocator);
    REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), valid));
    for (const uint64 claimed : {uint64{4999}, uint64{5001}, uint64{MaxSaveContentBytes}}) {
        Array<uint8> file(allocator);
        REQUIRE(file.TryAppend(valid.View()));
        ByteWriter(file).PatchLittleEndian<uint64>(ContentBytesAt, claimed);
        Reseal(file);
        REQUIRE(CheckSaveFile(file.View()));
        Array<uint8> restored(allocator);
        const auto decoded = DecodeSaveFile(file.View(), restored);
        REQUIRE(!decoded);
        CHECK(decoded.Error() == ErrorCode::CorruptData);
        CHECK(restored.IsEmpty());
    }
}

// 새 버전은 헤더 모양이 달라도 버전만으로 알아본다.
TEST(SaveGame_FileRecognizesNewerHeaderShape) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(file.TryResize(MaxSaveFileHeaderBytes + 10));
    ByteWriter writer(file);
    const uint8 magic[] = {'R', 'S', 'A', 'V'};
    for (usize index = 0; index < sizeof(magic); ++index) {
        file[index] = magic[index];
    }

    writer.PatchLittleEndian<uint16>(VersionAt, 9);
    writer.PatchLittleEndian<uint16>(HeaderBytesAt, static_cast<uint16>(MaxSaveFileHeaderBytes));
    Reseal(file);
    CHECK(CheckError(file.View()) == ErrorCode::Unsupported);
    file[20] = 1;
    CHECK(CheckError(file.View()) == ErrorCode::CorruptData);
}

TEST(SaveGame_FileContentLimit) {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    REQUIRE(FillRepeating(content, MaxSaveContentBytes + 1));
    Array<uint8> file(allocator);
    REQUIRE(file.TryPushBack(uint8{1}));
    const auto over = EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), file);
    REQUIRE(!over);
    CHECK(over.Error() == ErrorCode::CapacityExceeded);
    CHECK(file.IsEmpty());

    REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(),
                           Span<const uint8>(content.Data(), MaxSaveContentBytes), file));
    CHECK(CheckSaveFile(file.View()));
}

TEST(SaveGame_FileAllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    for (const usize bytes : {usize{40}, usize{5000}}) {
        Array<uint8> content(system);
        REQUIRE(FillRepeating(content, bytes));
        Array<uint8> valid(system);
        REQUIRE(EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), valid));
        for (const bool encode : {true, false}) {
            bool succeeded = false;
            for (uint64 attempt = 1; !succeeded; ++attempt) {
                REQUIRE(attempt < 100);
                Array<uint8> out(allocator);
                allocator.FailOnAttempt(attempt);
                ErrorCode error = ErrorCode::None;
                if (encode) {
                    const auto encoded =
                        EncodeSaveFile(MakeKey("Main"), MakeDescription(), content.View(), out);
                    error = encoded ? ErrorCode::None : encoded.Error();
                } else {
                    const auto decoded = DecodeSaveFile(valid.View(), out);
                    error = decoded ? ErrorCode::None : decoded.Error();
                }

                const bool injected = allocator.Attempts() >= attempt;
                allocator.DisableFailure();
                succeeded = !injected;
                REQUIRE(error == (injected ? ErrorCode::OutOfMemory : ErrorCode::None));
                REQUIRE(injected ? out.IsEmpty()
                                 : SameBytes(out.View(), encode ? valid.View() : content.View()));
            }
        }
    }
}

} // namespace save_file_tests_file
