#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <TextLayout/FontFileInfo.h>

using namespace rocks;
namespace font_file_info_tests_file {

// 글꼴 파일의 머리를 읽는 규칙의 시험이다(Docs/Design/Font 14.4절). 테이블 목록만 든 작은 파일을
// 만들어 본다. 실제 글꼴 파일은 TextLayoutBackend의 시험이 본다.

namespace {

constexpr uint32 TrueTypeVersion = 0x00010000;
constexpr uint32 HeaderBytes = 12;
constexpr uint32 RecordBytes = 16;

// big endian으로 이어 쓰는 작은 파일이다.
struct FileWriter {
    uint8 bytes[4096] = {};
    usize size = 0;

    void Put16(uint32 value) noexcept {
        bytes[size++] = static_cast<uint8>(value >> 8);
        bytes[size++] = static_cast<uint8>(value);
    }

    void Put32(uint32 value) noexcept {
        Put16(value >> 16);
        Put16(value & 0xFFFF);
    }

    void PutTag(const char (&tag)[5]) noexcept {
        for (usize index = 0; index < 4; ++index) {
            bytes[size++] = static_cast<uint8>(tag[index]);
        }
    }

    // 테이블 목록의 머리다. 태그는 먼저 쓴다.
    void PutTableCount(uint32 count) noexcept {
        Put16(count);
        Put16(0);
        Put32(0);
    }

    void PutTable(const char (&tag)[5], uint32 offset, uint32 length) noexcept {
        PutTag(tag);
        Put32(0);
        Put32(offset);
        Put32(length);
    }

    Span<const uint8> View() const noexcept {
        return Span<const uint8>(bytes, size);
    }
};

bool Is(const FileWriter& file, text::FontFileKind kind, uint32 faceCount) noexcept {
    auto info = text::ReadFontFileInfo(file.View());
    return info && info.Value().kind == kind && info.Value().faceCount == faceCount;
}

bool Fails(Span<const uint8> bytes, ErrorCode error) noexcept {
    auto info = text::ReadFontFileInfo(bytes);
    return !info && info.Error() == error;
}

} // namespace

TEST(FontFileInfo_SingleFaces) {
    FileWriter trueType;
    trueType.Put32(TrueTypeVersion);
    trueType.PutTableCount(1);
    trueType.PutTable("head", HeaderBytes, RecordBytes);
    CHECK(Is(trueType, text::FontFileKind::TrueType, 1));
    CHECK(!text::IsFontCollection(text::FontFileKind::TrueType));

    FileWriter apple;
    apple.PutTag("true");
    apple.PutTableCount(1);
    apple.PutTable("name", 0, 0);
    CHECK(Is(apple, text::FontFileKind::TrueType, 1));

    FileWriter openType;
    openType.PutTag("OTTO");
    openType.PutTableCount(1);
    openType.PutTable("CFF ", HeaderBytes, RecordBytes);
    CHECK(Is(openType, text::FontFileKind::OpenType, 1));

    // 머리와 테이블 목록은 어디서 잘려도 손상이다.
    for (usize size = 0; size < openType.size; ++size) {
        CHECK(Fails(openType.View().Slice(0, size), ErrorCode::CorruptData));
    }

    FileWriter noTables;
    noTables.PutTag("OTTO");
    noTables.PutTableCount(0);
    CHECK(Fails(noTables.View(), ErrorCode::CorruptData));
}

TEST(FontFileInfo_OtherFormatsAreUnsupported) {
    for (const char* tag : {"wOFF", "wOF2", "typ1", "%!PS", "\x89PNG", "\0\0\0\0"}) {
        CHECK(Fails(Span<const uint8>(reinterpret_cast<const uint8*>(tag), 4),
                    ErrorCode::Unsupported));
    }
}

// 글자에 쓰는 테이블만 파일 끝을 넘으면 손상이다. 더한 값이 uint32를 넘어도 마찬가지다.
TEST(FontFileInfo_TextTablesStayInsideTheFile) {
    const auto accepts = [](const char (&tag)[5], uint32 offset, uint32 length) noexcept {
        FileWriter file;
        file.Put32(TrueTypeVersion);
        file.PutTableCount(1);
        file.PutTable(tag, offset, length);
        return static_cast<bool>(text::ReadFontFileInfo(file.View()));
    };
    constexpr uint32 FileBytes = HeaderBytes + RecordBytes;
    CHECK(accepts("glyf", 0, FileBytes) && accepts("glyf", FileBytes, 0));
    CHECK(!accepts("glyf", 1, FileBytes) && !accepts("glyf", FileBytes, 1));
    CHECK(!accepts("glyf", 0xFFFFFFFF, 1) && !accepts("glyf", 1, 0xFFFFFFFF));
    CHECK(!accepts("cmap", 0, FileBytes + 1) && !accepts("loca", 0, FileBytes + 1));
    CHECK(!accepts("head", 0, FileBytes + 1) && !accepts("hhea", 0, FileBytes + 1));
    CHECK(!accepts("maxp", 0, FileBytes + 1) && !accepts("CFF ", 0, FileBytes + 1));
    CHECK(!accepts("CFF2", 0, FileBytes + 1) && !accepts("CBDT", 0, FileBytes + 1));
    CHECK(!accepts("CBLC", 0, FileBytes + 1) && !accepts("EBDT", 0, FileBytes + 1));
    CHECK(!accepts("EBLC", 0, FileBytes + 1) && !accepts("sbix", 0, FileBytes + 1));
    CHECK(!accepts("GLYF", 0, FileBytes + 1) && !accepts("LOCA", 0, FileBytes + 1));
    CHECK(!accepts("HHEA", 0, FileBytes + 1) && !accepts("MAXP", 0, FileBytes + 1));
    CHECK(!accepts("VARC", 0, FileBytes + 1) && !accepts("hvgl", 0, FileBytes + 1));
    // FreeType도 봐주는 것이다.
    CHECK(accepts("hmtx", 0, FileBytes + 1) && accepts("DSIG", 0xFFFFFFFF, 0xFFFFFFFF));
}

TEST(FontFileInfo_Collections) {
    // 하위 face 둘이 한 테이블 목록을 함께 쓴다.
    const auto collection = [](uint32 faceCount, uint32 offset, const char (&tag)[5],
                               FileWriter& file) noexcept {
        file.PutTag("ttcf");
        file.Put32(TrueTypeVersion);
        file.Put32(faceCount);
        for (uint32 index = 0; index < faceCount && index < text::MaxFontSubFaces + 1; ++index) {
            file.Put32(offset);
        }

        file.PutTag(tag);
        file.PutTableCount(1);
        file.PutTable("name", 0, 0);
    };
    constexpr uint32 FaceAt = 12;
    {
        FileWriter file;
        collection(2, FaceAt + 8, "true", file);
        CHECK(Is(file, text::FontFileKind::TrueTypeCollection, 2));
        for (usize size = 0; size < file.size; ++size) {
            CHECK(Fails(file.View().Slice(0, size), ErrorCode::CorruptData));
        }
    }
    {
        FileWriter file;
        collection(1, FaceAt + 4, "OTTO", file);
        CHECK(Is(file, text::FontFileKind::OpenTypeCollection, 1));
        CHECK(text::IsFontCollection(text::FontFileKind::OpenTypeCollection));
    }
    {
        FileWriter file;
        collection(text::MaxFontSubFaces, FaceAt + 4 * text::MaxFontSubFaces, "OTTO", file);
        CHECK(Is(file, text::FontFileKind::OpenTypeCollection, text::MaxFontSubFaces));
    }
    {
        FileWriter file;
        collection(text::MaxFontSubFaces + 1, FaceAt + 4 * (text::MaxFontSubFaces + 1), "OTTO",
                   file);
        CHECK(Fails(file.View(), ErrorCode::CorruptData));
    }
    {
        FileWriter file;
        collection(0, 0, "OTTO", file);
        CHECK(Fails(file.View(), ErrorCode::CorruptData));
    }

    // 2.0은 서명 칸이 더 있을 뿐이고, 1.1과 2.1은 하위 face를 다른 목록에 적는다.
    struct VersionRow {
        uint32 version;
        ErrorCode error;
    };
    for (const VersionRow& row :
         {VersionRow{0x00020000, ErrorCode::None}, VersionRow{0x00010001, ErrorCode::Unsupported},
          VersionRow{0x00020001, ErrorCode::Unsupported}}) {
        FileWriter file;
        collection(1, FaceAt + 4, "OTTO", file);
        file.bytes[5] = static_cast<uint8>(row.version >> 16);
        file.bytes[7] = static_cast<uint8>(row.version);
        CHECK(row.error == ErrorCode::None ? Is(file, text::FontFileKind::OpenTypeCollection, 1)
                                           : Fails(file.View(), row.error));
    }

    // 하위 face가 파일 밖에 있거나 글꼴이 아니면 다른 형식이 아니라 손상이다.
    for (const uint32 offset : {0xFFFFFFFFu, 0xFFFFFFF0u, 1u}) {
        FileWriter file;
        collection(1, offset, "OTTO", file);
        CHECK(Fails(file.View(), ErrorCode::CorruptData));
    }
    {
        FileWriter file;
        collection(1, FaceAt + 4, "wOFF", file);
        CHECK(Fails(file.View(), ErrorCode::CorruptData));
    }
}

} // namespace font_file_info_tests_file
