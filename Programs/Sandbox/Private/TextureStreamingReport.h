#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

#include "TextureStreamingTotal.h"

namespace sandbox {

// TextureStreamingCapture::WriteReport가 쓴 보고를 읽은
// 것이다(Docs/Design/TextureStreaming 5.9.2절).
//
//   TextureStreamingReport report(allocator);
//   if (auto read = report.Read("states.txt"); read) {
//       const TextureStreamingReport::Row* row = report.Find(assetIdText);
//       const rocks::uint64 grown = report.Total(TextureStreamingTotal::Grown);
//   }
//
// 스레드 안전하지 않다. Find가 준 포인터는 다음 Read까지 유효하다.
class TextureStreamingReport {
public:
    // 텍스처 하나의 mip 수다. 뜻은 StreamedTextureState와 같다.
    struct Row {
        rocks::StringView asset;
        rocks::uint64 mipCount = 0;
        rocks::uint64 residentMips = 0;
        rocks::uint64 fixedMips = 0;
        rocks::uint64 idealMips = 0;
        rocks::uint64 budgetedMips = 0;
        rocks::uint64 residentBytes = 0;
    };

    explicit TextureStreamingReport(rocks::Allocator& allocator) noexcept
        : text_(allocator), rows_(allocator) {
    }

    // 앞 내용을 지우고 path를 읽는다. 오류: 파일 IO 실패 IoError, 형식이 다르거나 합계 줄이
    // 빠지거나 겹치거나 모르는 이름이면 CorruptData, 할당 실패. 실패하면 빈 보고다.
    rocks::Result<void> Read(const char* path) noexcept;

    rocks::Span<const Row> Rows() const noexcept {
        return rows_.View();
    }

    // 스트리머에 등록되지 않은 텍스처면 null이다.
    const Row* Find(rocks::StringView asset) const noexcept;

    // 합계 줄의 값이다. total은 Count가 아니어야 한다. 읽지 않은 보고는 0이다.
    rocks::uint64 Total(TextureStreamingTotal total) const noexcept {
        return totals_[static_cast<rocks::usize>(total)];
    }

private:
    void Clear() noexcept;
    rocks::Result<void> ReadLine(rocks::StringView line) noexcept;

    // 줄들이 가리키는 파일 내용이다.
    rocks::Array<char> text_;
    rocks::Array<Row> rows_;
    rocks::uint64 totals_[TextureStreamingTotalCount] = {};
    // 읽은 합계마다 비트 하나다.
    rocks::uint32 foundTotals_ = 0;
};

} // namespace sandbox
