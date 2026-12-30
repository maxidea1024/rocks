#include <UnrealExchange/ExchangePaths.h>

#include <ContentHashing/ContentHasher.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/Unicode.h>
#include <Platform/Memory.h>
#include <UnrealExchange/UnrealExchangeFormat.h>

// UE 객체 경로 → Rocks 논리 경로 대응이다(Docs/Design/UnrealExchange 9.1절, 10.4절 7·13번).

namespace rocks {

namespace {

// 정리한 이름에 해시 접미를 붙일 때 남기는 이름 앞부분의 byte 상한이다(64 - '-' - 해시 8자).
constexpr usize UnrealPathKeptBytes = UnrealPathComponentMaxBytes - 1 - UnrealPathHashChars;

constexpr char UnrealPathSeparator = '/';
constexpr char UnrealObjectSeparator = '.';
constexpr StringView UnrealPathSeparatorText = "/";
constexpr StringView UnrealPathPrefix = "U";
// 대응 중 결과가 커질 수 있는 최대 byte 수다(상한 + 구분자 + 구성 요소 하나).
constexpr usize UnrealPathMappedCapacity = UnrealPathMaxBytes + 1 + UnrealPathComponentMaxBytes;
constexpr char UnrealPathHashSeparator = '-';
constexpr uint8 AsciiControlLast = 0x1f;
constexpr uint8 AsciiDelete = 0x7f;

// 구성 요소 하나를 정리해 out 뒤에 붙인다. original은 UE 구성 요소, prefix는 원래 경로의 그 구성
// 요소까지 접두(해시 입력)다. 정리 규칙으로 바뀌었으면 renamed를 참으로 둔다. 붙이는 결과는
// UnrealPathComponentMaxBytes 이하다.
Result<void> AppendCleanComponent(StringView original, StringView prefix, StringBuilderBase& out,
                                  bool& renamed) noexcept {
    // 1–3. 받지 않는 문자 '_', 첫 문자·Windows 예약 이름이면 'U' 접두, NFC(Core 이름 정리 —
    // Docs/Design/RocksStrata 23.3절에서 공용으로 옮김).
    StringBuilder<UnrealPathComponentMaxBytes> composed(out.GetAllocator());
    auto cleaned = AppendCleanNameComponent(original, UnrealPathPrefix, composed);
    if (!cleaned) {
        return Result<void>::Failure(cleaned.Error());
    }

    const bool changed = cleaned.Value();
    if (!changed && composed.ByteCount() <= UnrealPathComponentMaxBytes) {
        return out.Append(composed.View()).Status();
    }

    // 4. 잘라서 원래 경로 접두의 해시를 붙인다(남긴 앞부분 ≤ 55 byte + '-' + 8자 = 64 byte 이하).
    renamed = true;
    const ContentHash digest = ContentHasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(prefix.Data()), prefix.ByteCount()));
    char hex[ContentHash::HexBytes + 1];
    digest.ToHex(hex);
    const StringView head = composed.View().LeftBytesAtCodePoint(UnrealPathKeptBytes);
    char suffixed[UnrealPathComponentMaxBytes];
    platform::MemoryCopy(suffixed, head.Data(), head.ByteCount());
    usize length = head.ByteCount();
    suffixed[length++] = UnrealPathHashSeparator;
    platform::MemoryCopy(suffixed + length, hex, UnrealPathHashChars);
    length += UnrealPathHashChars;
    return TryNormalize(NormalizationForm::NFC, StringView(suffixed, length), out);
}

} // namespace

bool IsValidUnrealObjectPath(StringView objectPath) noexcept {
    const usize size = objectPath.ByteCount();
    if (size == 0 || size > UnrealObjectPathMaxBytes ||
        objectPath.Data()[0] != UnrealPathSeparator || !objectPath.IsValidUtf8()) {
        return false;
    }

    usize dot = size;
    usize components = 0;
    usize componentBytes = 0;
    for (usize at = 0; at < size; ++at) {
        const char character = objectPath.Data()[at];
        const uint8 byte = static_cast<uint8>(character);
        if (byte <= AsciiControlLast || byte == AsciiDelete || character == ':' ||
            character == '\\') {
            return false;
        }

        if (character == UnrealObjectSeparator) {
            // '.'은 하나뿐이고 비지 않은 패키지 구성 요소 뒤에 온다.
            if (dot != size || componentBytes == 0) {
                return false;
            }

            dot = at;
            continue;
        }

        if (character == UnrealPathSeparator) {
            // 객체 이름 안의 '/'·빈 구성 요소는 받지 않는다.
            if (dot != size || (at != 0 && componentBytes == 0)) {
                return false;
            }

            ++components;
            componentBytes = 0;
            continue;
        }

        if (dot == size) {
            ++componentBytes;
        }
    }

    return dot != size && dot + 1 < size && components >= 2;
}

StringView UnrealPackagePath(StringView objectPath) noexcept {
    if (!IsValidUnrealObjectPath(objectPath)) {
        return StringView();
    }

    usize dot = 0;
    while (objectPath.Data()[dot] != UnrealObjectSeparator) {
        ++dot;
    }

    return StringView(objectPath.Data(), dot);
}

Result<void> ValidateUnrealImportRoot(StringView root, Allocator& scratch) noexcept {
    const usize size = root.ByteCount();
    if (size < 2 || size > UnrealPathMaxBytes || root.Data()[0] != UnrealPathSeparator) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize start = 1;
    for (usize at = 1; at <= size; ++at) {
        if (at != size && root.Data()[at] != UnrealPathSeparator) {
            continue;
        }

        if (auto valid =
                ValidateNameComponent(StringView(root.Data() + start, at - start), scratch);
            !valid) {
            return valid;
        }

        start = at + 1;
    }

    return Result<void>::Success();
}

Result<void> MapUnrealObjectPath(StringView objectPath, StringView root, StringBuilderBase& out,
                                 ExchangePathOutcome& outcome) noexcept {
    outcome = ExchangePathOutcome{};
    const StringView package = UnrealPackagePath(objectPath);
    if (package.IsEmpty()) {
        outcome.failure = ExchangePathOutcome::Failure::InvalidObjectPath;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    if (auto valid = ValidateUnrealImportRoot(root, allocator); !valid) {
        outcome.failure = valid.Error() == ErrorCode::InvalidArgument
                              ? ExchangePathOutcome::Failure::InvalidRoot
                              : ExchangePathOutcome::Failure::None;
        return valid;
    }

    // 구성 요소를 붙일 때마다 길이를 보므로 결과는 상한 + 구성 요소 하나를 넘지 않는다. 그만큼 미리
    // 잡아 두면 root·구분자 붙이기는 실패하지 않는다.
    StringBuilder<UnrealPathMaxBytes> mapped(allocator);
    if (auto reserved = mapped.TryReserve(UnrealPathMappedCapacity); !reserved) {
        return reserved;
    }

    mapped.Append(root);
    bool renamed = false;
    usize start = 1;
    const usize size = package.ByteCount();
    for (usize at = 1; at <= size; ++at) {
        if (at != size && package.Data()[at] != UnrealPathSeparator) {
            continue;
        }

        mapped.Append(UnrealPathSeparatorText);
        if (auto added = AppendCleanComponent(StringView(package.Data() + start, at - start),
                                              StringView(package.Data(), at), mapped, renamed);
            !added) {
            return added;
        }

        if (mapped.ByteCount() > UnrealPathMaxBytes) {
            outcome.failure = ExchangePathOutcome::Failure::TooLong;
            outcome.renamed = renamed;
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        start = at + 1;
    }

    if (auto added = out.TryAppend(mapped.View()); !added) {
        return added;
    }

    outcome.renamed = renamed;
    return Result<void>::Success();
}

} // namespace rocks
