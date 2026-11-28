#pragma once

#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>

// 텍스처 보정 golden 파일을 읽는 시험 도구다(Docs/Design/AssetSystem 12.18 TP-D4 — probe가 쓴
// little endian 파일). ProcessingGoldenImages.h와 달리 Rocks 헤더를 쓴다(시험에서만 include).
namespace rocks::test::processing_golden {

inline constexpr usize PathCapacity = 4096;
inline constexpr uint64 MaxGoldenBytes = uint64{16} << 20;

inline bool IsSeparator(char value) noexcept {
    return value == '/' || value == '\\';
}

// 실행 파일 위치에서 위로 올라가며 저장소 뿌리의 golden을 찾는다.
inline bool FindGolden(StringView relative, FixedStringBuilder& out) noexcept {
    char executable[PathCapacity];
    usize length = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), length)) {
        return false;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    while (length != 0) {
        usize cut = length;
        while (cut != 0 && !IsSeparator(executable[cut - 1])) {
            --cut;
        }

        if (cut == 0) {
            return false;
        }

        length = cut - 1;
        out.Clear();
        if (!out.TryAppendFormat("{}{}", StringView(executable, length), relative)) {
            return false;
        }

        platform::FileInfo info;
        if (files.Stat(out.View().Data(), out.View().ByteCount(), info) &&
            info.type == platform::FileType::File) {
            return true;
        }
    }

    return false;
}

inline bool LoadGolden(StringView relative, ::rocks::Array<uint8>& file) noexcept {
    char pathText[PathCapacity];
    FixedStringBuilder path{Span<char>(pathText)};
    bool existed = false;
    return FindGolden(relative, path) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxGoldenBytes, file,
                         existed) &&
           existed;
}

struct Reader {
    Span<const uint8> bytes;
    usize at = 0;
    bool ok = true;

    bool Has(usize count) noexcept {
        ok = ok && at <= bytes.Size() && bytes.Size() - at >= count;
        return ok;
    }

    uint32 U32() noexcept {
        if (!Has(4)) {
            return 0;
        }

        uint32 value = 0;
        for (uint32 i = 0; i < 4; ++i) {
            value |= uint32{bytes[at + i]} << (8 * i);
        }

        at += 4;
        return value;
    }

    uint64 U64() noexcept {
        const uint64 low = U32();
        const uint64 high = U32();
        return low | (high << 32);
    }

    float F32() noexcept {
        return platform::BitCast<float>(U32());
    }

    Span<const uint8> Take(usize count) noexcept {
        if (!Has(count)) {
            return {};
        }

        const Span<const uint8> taken = bytes.Slice(at, count);
        at += count;
        return taken;
    }
};

inline bool SameBits(float a, float b) noexcept {
    return platform::BitCast<uint32>(a) == platform::BitCast<uint32>(b);
}

} // namespace rocks::test::processing_golden
