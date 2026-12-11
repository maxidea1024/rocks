#include <EditorBackend/AssetEditing/DuplicateNameSequence.h>

// 고유 이름 후보 차례다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.3절).
namespace rocks::editor {

namespace {

// 복제 이름 끝 숫자의 상한이다(넘는 자리는 이 값으로 본다 — 시도 상한을 더해도 넘치지 않는다).
constexpr uint64 MaxDuplicateSuffix = 1000000000000000000ull;
// uint64 10진 자릿수 상한이다.
constexpr usize MaxSuffixDigits = 20;

bool IsDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

} // namespace

DuplicateNameSequence::DuplicateNameSequence(StringView name) noexcept
    : name_(name), trimmed_(name) {
    const usize bytes = name.ByteCount();
    usize digits = 0;
    while (digits < bytes && IsDigit(name.Data()[bytes - 1 - digits])) {
        ++digits;
    }

    if (bytes != 0 && digits == bytes) {
        allDigits_ = true;
        suffix_ = 2;
        return;
    }

    if (digits != 0) {
        trimmed_ = name.SliceBytes(0, bytes - digits);
        width_ = digits;
        for (usize at = bytes - digits; at < bytes; ++at) {
            const uint64 digit = static_cast<uint64>(name.Data()[at] - '0');
            suffix_ = suffix_ > (MaxDuplicateSuffix - digit) / 10 ? MaxDuplicateSuffix
                                                                  : suffix_ * 10 + digit;
        }
    }
}

Result<void> DuplicateNameSequence::Next(String& out) noexcept {
    out.Clear();
    const uint64 suffix = suffix_++;
    if (suffix < 1) {
        return out.TryAssign(name_);
    }

    if (auto assigned = out.TryAssign(trimmed_); !assigned) {
        return assigned;
    }

    if (allDigits_) {
        if (auto underscore = out.TryAppend("_"); !underscore) {
            return underscore;
        }
    }

    char digits[MaxSuffixDigits] = {};
    usize count = 0;
    uint64 rest = suffix;
    do {
        digits[MaxSuffixDigits - 1 - count] = static_cast<char>('0' + rest % 10);
        rest /= 10;
        ++count;
    } while (rest != 0);

    for (usize pad = count; pad < width_; ++pad) {
        if (auto zero = out.TryAppend("0"); !zero) {
            return zero;
        }
    }

    return out.TryAppend(StringView(digits + MaxSuffixDigits - count, count));
}

} // namespace rocks::editor
