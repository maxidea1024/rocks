#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <stdio.h>

// UCD 18.0.0 원본 텍스트를 읽는 시험 도우미다. 원본은 저장소의
// Core/Source/ThirdParty/UnicodeData에서 읽는다(시험은 저장소 루트를 작업 디렉터리로 실행된다).
namespace rocks::test::ucd {

inline constexpr char UcdDirectory[] = "Core/Source/ThirdParty/UnicodeData/ucd-18.0.0/";
inline constexpr uint32 CodePointLimit = 0x110000;

inline bool ReadUcd(const char* name, Array<char>& out) noexcept {
    char path[256];
    snprintf(path, sizeof(path), "%s%s", UcdDirectory, name);
    platform::File file;
    if (!file.Open(platform::PhysicalFileSystem(), path, platform::CStringLength(path),
                   platform::FileOpenMode::ReadExisting)) {
        printf("cannot open %s (run tests from the repository root)\n", path);
        return false;
    }
    uint64 size = 0;
    if (!file.Size(size) || !out.TryResize(static_cast<usize>(size))) {
        return false;
    }
    const auto read = file.ReadExact(out.Data(), out.Size());
    return read.status && static_cast<bool>(file.Close());
}

// UCD 텍스트를 줄 단위로 넘긴다. 주석(#)과 앞뒤 공백을 뺀 내용이 빈 줄은 건너뛴다.
template <typename Visitor>
inline void ForEachLine(const Array<char>& text, Visitor&& visitor) noexcept {
    usize start = 0;
    const usize size = text.Size();
    while (start < size) {
        usize end = start;
        while (end < size && text[end] != '\n') {
            ++end;
        }
        usize stop = start;
        while (stop < end && text[stop] != '#') {
            ++stop;
        }
        while (stop > start && (text[stop - 1] == ' ' || text[stop - 1] == '\r')) {
            --stop;
        }
        if (stop > start) {
            visitor(StringView(text.Data() + start, stop - start),
                    StringView(text.Data() + start, end - start));
        }
        start = end + 1;
    }
}

// ';'로 나눈 field 번호 index를 앞뒤 공백 없이 반환한다.
inline StringView Field(StringView line, usize index) noexcept {
    usize field = 0;
    usize begin = 0;
    for (usize position = 0; position <= line.ByteCount(); ++position) {
        if (position == line.ByteCount() || line.Data()[position] == ';') {
            if (field == index) {
                usize from = begin;
                usize to = position;
                while (from < to && line.Data()[from] == ' ') {
                    ++from;
                }
                while (to > from && line.Data()[to - 1] == ' ') {
                    --to;
                }
                return StringView(line.Data() + from, to - from);
            }
            ++field;
            begin = position + 1;
        }
    }
    return StringView();
}

inline uint32 ParseHex(StringView text, usize& position) noexcept {
    uint32 value = 0;
    while (position < text.ByteCount() && text.Data()[position] == ' ') {
        ++position;
    }
    while (position < text.ByteCount()) {
        const char c = text.Data()[position];
        uint32 digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<uint32>(c - '0');
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<uint32>(c - 'A' + 10);
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<uint32>(c - 'a' + 10);
        } else {
            break;
        }
        value = value * 16 + digit;
        ++position;
    }
    return value;
}

// "XXXX..YYYY" 또는 "XXXX"를 읽는다.
inline void ParseRange(StringView text, uint32& first, uint32& last) noexcept {
    usize position = 0;
    first = ParseHex(text, position);
    last = first;
    if (position + 1 < text.ByteCount() && text.Data()[position] == '.') {
        position += 2;
        last = ParseHex(text, position);
    }
}

// 공백으로 나눈 16진 코드 포인트 열을 UTF-8로 붙인다.
inline bool AppendSequence(StringView text, StringBuilderBase& out) noexcept {
    usize position = 0;
    while (position < text.ByteCount()) {
        while (position < text.ByteCount() && text.Data()[position] == ' ') {
            ++position;
        }
        if (position == text.ByteCount()) {
            break;
        }
        if (!out.TryAppendCodePoint(ParseHex(text, position))) {
            return false;
        }
    }
    return true;
}

inline bool IsUnicodeScalar(uint32 point) noexcept {
    return point < CodePointLimit && (point < 0xD800 || point > 0xDFFF);
}

} // namespace rocks::test::ucd
