#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <TestSupport/RepositoryFile.h>

// 텍스처 보정 golden 파일을 읽는 시험 도구다(Docs/Design/AssetSystem 12.18 TP-D4 — probe가 쓴
// little endian 파일). ProcessingGoldenImages.h와 달리 Rocks 헤더를 쓴다(시험에서만 include).
namespace rocks::test::processing_golden {

inline constexpr uint64 MaxGoldenBytes = uint64{16} << 20;

inline bool LoadGolden(StringView relative, ::rocks::Array<uint8>& file) noexcept {
    return LoadRepositoryFile(relative, MaxGoldenBytes, file);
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
