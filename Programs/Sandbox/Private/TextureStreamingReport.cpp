#include "TextureStreamingReport.h"

#include <Platform/File.h>

namespace sandbox {

using namespace rocks;

namespace TextureStreamingReport_cpp {

namespace {

// text의 앞에서 separator 전까지를 떼어 낸다. separator가 없으면 모두 떼어 낸다.
StringView TakeUntil(StringView& text, char separator) noexcept {
    usize count = 0;
    while (count < text.ByteCount() && text.Data()[count] != separator) {
        ++count;
    }

    const StringView taken(text.Data(), count);
    const usize skipped = count < text.ByteCount() ? count + 1 : count;
    text = StringView(text.Data() + skipped, text.ByteCount() - skipped);
    return taken;
}

bool TakeNumber(StringView& line, uint64& value) noexcept {
    const StringView digits = TakeUntil(line, ' ');
    value = 0;
    for (usize index = 0; index < digits.ByteCount(); ++index) {
        const char digit = digits.Data()[index];
        if (digit < '0' || digit > '9') {
            return false;
        }

        value = value * 10 + static_cast<uint64>(digit - '0');
    }

    return digits.ByteCount() != 0;
}

} // namespace

} // namespace TextureStreamingReport_cpp

void TextureStreamingReport::Clear() noexcept {
    rows_.Clear();
    foundTotals_ = 0;
    for (uint64& total : totals_) {
        total = 0;
    }
}

Result<void> TextureStreamingReport::Read(const char* path) noexcept {
    using namespace TextureStreamingReport_cpp;
    Clear();
    text_.Clear();
    platform::File file;
    uint64 bytes = 0;
    if (!file.Open(path, platform::FileOpenMode::ReadExisting) || !file.Size(bytes)) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    if (auto sized = text_.TryResize(static_cast<usize>(bytes)); !sized) {
        return sized;
    }

    if (!file.ReadExact(text_.Data(), text_.Size()).status) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> read = Result<void>::Success();
    StringView rest(text_.Data(), text_.Size());
    while (read && rest.ByteCount() != 0) {
        read = ReadLine(TakeUntil(rest, '\n'));
    }

    // 빠진 합계를 0으로 읽으면 "0이어야 한다"는 검사가 헛되이 통과한다.
    constexpr uint32 AllTotals = (1u << TextureStreamingTotalCount) - 1;
    if (read && foundTotals_ != AllTotals) {
        read = Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!read) {
        Clear();
    }

    return read;
}

Result<void> TextureStreamingReport::ReadLine(StringView line) noexcept {
    using namespace TextureStreamingReport_cpp;
    const StringView name = TakeUntil(line, ' ');
    if (name != StringView("texture")) {
        usize index = 0;
        while (index < TextureStreamingTotalCount &&
               name != StringView(
                           TextureStreamingTotalName(static_cast<TextureStreamingTotal>(index)))) {
            ++index;
        }

        const uint32 bit = 1u << index;
        if (index == TextureStreamingTotalCount || (foundTotals_ & bit) != 0 ||
            !TakeNumber(line, totals_[index]) || line.ByteCount() != 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        foundTotals_ |= bit;
        return Result<void>::Success();
    }

    Row row;
    row.asset = TakeUntil(line, ' ');
    const bool complete = TakeNumber(line, row.mipCount) && TakeNumber(line, row.residentMips) &&
                          TakeNumber(line, row.fixedMips) && TakeNumber(line, row.idealMips) &&
                          TakeNumber(line, row.budgetedMips) &&
                          TakeNumber(line, row.residentBytes) && line.ByteCount() == 0;
    return complete ? rows_.TryPushBack(row) : Result<void>::Failure(ErrorCode::CorruptData);
}

const TextureStreamingReport::Row* TextureStreamingReport::Find(StringView asset) const noexcept {
    for (const Row& row : rows_) {
        if (row.asset == asset) {
            return &row;
        }
    }

    return nullptr;
}

} // namespace sandbox
