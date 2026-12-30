#include <Localization/TextSort.h>

#include <Localization/CultureTag.h>

namespace rocks {
namespace {

// 앞부분이 같은 두 줄이 다음에 붙인 것과 섞이지 않게 끝을 적는다(짧은 쪽이 앞이다).
constexpr uint8 TextSortEnd = 0;
constexpr usize TextSortByteBits = 8;

// 문맥의 화면 언어다. 문맥의 태그는 이미 정규화된 것이라 읽지 못하는 것은 빈 문맥뿐이다(루트 순서).
TextCollator TextSortOrder(const TextContextSnapshot& context) noexcept {
    const auto culture = CultureTag::Parse(context.Culture());
    return culture ? TextCollator::Find(culture.Value()) : TextCollator::Root();
}

} // namespace

ShownTextKey::ShownTextKey(const TextContextSnapshot& context) noexcept
    : context_(context), order_(TextSortOrder(context)), bytes_(TextAllocator()) {
}

Result<void> ShownTextKey::Append(const Text& text) noexcept {
    auto shown = ResolveText(text, context_);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    return Append(shown.Value().value.View());
}

Result<void> ShownTextKey::Append(StringView shown) noexcept {
    // 보이는 글자가 다르면 순서가 정해지게 마지막 수준까지 넣는다.
    if (auto made = order_.TryMakeSortKey(shown, TextCompareLevel::Identical, bytes_); !made) {
        return made;
    }

    return bytes_.TryPushBack(TextSortEnd);
}

Result<void> ShownTextKey::AppendIdentifier(StringView identifier) noexcept {
    if (auto appended = bytes_.TryAppend(Span<const uint8>(
            reinterpret_cast<const uint8*>(identifier.Data()), identifier.ByteCount()));
        !appended) {
        return appended;
    }

    return bytes_.TryPushBack(TextSortEnd);
}

Result<void> ShownTextKey::AppendNumber(uint64 value) noexcept {
    // 큰 자리부터 적으면 byte 순이 수의 순서다.
    for (usize index = sizeof(value); index != 0; --index) {
        const auto byte = static_cast<uint8>(value >> (TextSortByteBits * (index - 1)));
        if (auto pushed = bytes_.TryPushBack(byte); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
