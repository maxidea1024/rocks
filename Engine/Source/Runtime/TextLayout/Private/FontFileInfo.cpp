#include <TextLayout/FontFileInfo.h>

#include <Base/InitializerList.h>

// 글꼴 파일의 머리를 읽는다(OpenType 1.9 "Organization of an OpenType font"). 수는 big endian이다.
namespace rocks::text {

namespace {

constexpr uint64 TagBytes = 4;
// sfnt 머리(버전, 테이블 수, 찾기용 값 셋)와 테이블 목록의 한 줄(태그, checksum, 자리, 크기)이다.
constexpr uint64 SfntHeaderBytes = 12;
constexpr uint64 TableRecordBytes = 16;
constexpr uint64 TableCountOffset = 4;
constexpr uint64 TableOffsetOffset = 8;
constexpr uint64 TableLengthOffset = 12;
// collection 머리(태그, 버전, 하위 face 수)다. 뒤에 하위 face의 자리가 4 byte씩 이어진다.
constexpr uint64 CollectionHeaderBytes = 12;
constexpr uint64 CollectionVersionOffset = 4;
constexpr uint64 CollectionCountOffset = 8;
constexpr uint64 CollectionEntryBytes = 4;

constexpr uint32 MakeTag(char a, char b, char c, char d) noexcept {
    return static_cast<uint32>(static_cast<uint8>(a)) << 24 |
           static_cast<uint32>(static_cast<uint8>(b)) << 16 |
           static_cast<uint32>(static_cast<uint8>(c)) << 8 |
           static_cast<uint32>(static_cast<uint8>(d));
}

constexpr uint32 TrueTypeVersion = 0x00010000;
constexpr uint32 AppleTrueTypeTag = MakeTag('t', 'r', 'u', 'e');
constexpr uint32 OpenTypeTag = MakeTag('O', 'T', 'T', 'O');
constexpr uint32 CollectionTag = MakeTag('t', 't', 'c', 'f');

// offset + size는 부르는 쪽이 파일 안으로 확인한다.
uint32 ReadBig32(Span<const uint8> bytes, uint64 offset) noexcept {
    const uint8* at = bytes.Data() + offset;
    return static_cast<uint32>(at[0]) << 24 | static_cast<uint32>(at[1]) << 16 |
           static_cast<uint32>(at[2]) << 8 | static_cast<uint32>(at[3]);
}

uint32 ReadBig16(Span<const uint8> bytes, uint64 offset) noexcept {
    const uint8* at = bytes.Data() + offset;
    return static_cast<uint32>(at[0]) << 8 | static_cast<uint32>(at[1]);
}

// [offset, offset + size)가 파일 안인지다. 두 값 모두 uint32 범위에서 와 더해도 넘치지 않는다.
bool IsInside(Span<const uint8> bytes, uint64 offset, uint64 size) noexcept {
    return offset + size <= bytes.Size();
}

// 하위 face의 자리를 다른 목록에 적는 collection(1.1과 2.1)인지다. FreeType은 그 목록을 읽으므로
// 앞의 목록만 보면 하위 face의 수와 자리가 달라진다.
bool HasExtendedFaceList(uint32 version) noexcept {
    const uint32 major = version >> 16;
    return (major == 1 || major == 2) && (version & 0xFFFFu) != 0;
}

// 글자의 윤곽이나 그림을 찾는 데 쓰는 테이블인지다. 대문자는 65535개를 넘는 글리프의 확장이다.
bool IsTextTable(uint32 tag) noexcept {
    for (const uint32 needed :
         {MakeTag('c', 'm', 'a', 'p'), MakeTag('g', 'l', 'y', 'f'), MakeTag('l', 'o', 'c', 'a'),
          MakeTag('h', 'e', 'a', 'd'), MakeTag('h', 'h', 'e', 'a'), MakeTag('m', 'a', 'x', 'p'),
          MakeTag('C', 'F', 'F', ' '), MakeTag('C', 'F', 'F', '2'), MakeTag('C', 'B', 'D', 'T'),
          MakeTag('C', 'B', 'L', 'C'), MakeTag('E', 'B', 'D', 'T'), MakeTag('E', 'B', 'L', 'C'),
          MakeTag('s', 'b', 'i', 'x'), MakeTag('G', 'L', 'Y', 'F'), MakeTag('L', 'O', 'C', 'A'),
          MakeTag('H', 'H', 'E', 'A'), MakeTag('M', 'A', 'X', 'P'), MakeTag('V', 'A', 'R', 'C'),
          MakeTag('h', 'v', 'g', 'l')}) {
        if (tag == needed) {
            return true;
        }
    }

    return false;
}

// offset의 하위 face 하나를 보고 CFF 윤곽인지 돌려준다.
Result<bool> ReadFace(Span<const uint8> bytes, uint64 offset) noexcept {
    using Read = Result<bool>;
    if (!IsInside(bytes, offset, TagBytes)) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    const uint32 tag = ReadBig32(bytes, offset);
    if (tag != TrueTypeVersion && tag != AppleTrueTypeTag && tag != OpenTypeTag) {
        return Read::Failure(ErrorCode::Unsupported);
    }

    if (!IsInside(bytes, offset, SfntHeaderBytes)) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    const uint32 tableCount = ReadBig16(bytes, offset + TableCountOffset);
    const uint64 records = offset + SfntHeaderBytes;
    if (tableCount == 0 || !IsInside(bytes, records, tableCount * TableRecordBytes)) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    for (uint32 index = 0; index < tableCount; ++index) {
        const uint64 record = records + index * TableRecordBytes;
        if (IsTextTable(ReadBig32(bytes, record)) &&
            !IsInside(bytes, ReadBig32(bytes, record + TableOffsetOffset),
                      ReadBig32(bytes, record + TableLengthOffset))) {
            return Read::Failure(ErrorCode::CorruptData);
        }
    }

    return Read::Success(tag == OpenTypeTag);
}

} // namespace

Result<FontFileInfo> ReadFontFileInfo(Span<const uint8> bytes) noexcept {
    using Info = Result<FontFileInfo>;
    if (!IsInside(bytes, 0, TagBytes)) {
        return Info::Failure(ErrorCode::CorruptData);
    }

    if (ReadBig32(bytes, 0) != CollectionTag) {
        auto openType = ReadFace(bytes, 0);
        if (!openType) {
            return Info::Failure(openType.Error());
        }

        return Info::Success(
            {openType.Value() ? FontFileKind::OpenType : FontFileKind::TrueType, 1});
    }

    if (!IsInside(bytes, 0, CollectionHeaderBytes)) {
        return Info::Failure(ErrorCode::CorruptData);
    }

    if (HasExtendedFaceList(ReadBig32(bytes, CollectionVersionOffset))) {
        return Info::Failure(ErrorCode::Unsupported);
    }

    const uint32 faceCount = ReadBig32(bytes, CollectionCountOffset);
    if (faceCount == 0 || faceCount > MaxFontSubFaces ||
        !IsInside(bytes, CollectionHeaderBytes, faceCount * CollectionEntryBytes)) {
        return Info::Failure(ErrorCode::CorruptData);
    }

    bool firstOpenType = false;
    for (uint32 index = 0; index < faceCount; ++index) {
        const uint32 offset =
            ReadBig32(bytes, CollectionHeaderBytes + index * CollectionEntryBytes);
        auto openType = ReadFace(bytes, offset);
        if (!openType) {
            // collection 안의 모르는 하위 face는 다른 형식의 파일이 아니라 손상이다.
            return Info::Failure(ErrorCode::CorruptData);
        }

        firstOpenType = index == 0 ? openType.Value() : firstOpenType;
    }

    return Info::Success(
        {firstOpenType ? FontFileKind::OpenTypeCollection : FontFileKind::TrueTypeCollection,
         faceCount});
}

} // namespace rocks::text
