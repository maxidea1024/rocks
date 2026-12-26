#include "CollationElements.h"

#include <Core/Algorithms.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>
#include <Localization/TextCollator.h>
#include <Localization/TextMemory.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>

// 요소 만들기는 CollationElements.cpp, 표는 Rocks.ToolTests cldr-collation이 만든
// CollationTables.generated.h다(Docs/Design/Localization 5.11절).
namespace rocks {
namespace {

namespace collation = detail::collation;

constexpr usize CollatorInlineBytes = 256;
// Core 정규화의 입력 상한과 같다(Core/Text/Unicode.h). ASCII는 정규화를 거치지 않으므로 여기서
// 본다.
constexpr usize CollatorMaxBytes = usize{64} << 20;
constexpr uint16 CollatorCaseMask = 3u << collation::ElementCaseShift;
// 대소문자 값(소문자 0, 섞임 1, 대문자 2)의 최댓값이다.
constexpr uint32 CollatorMaxCase = 2;
// 키에서 수준을 나누는 값이다. 무게는 0이 아니므로 짧은 쪽이 앞이다.
constexpr uint16 CollatorLevelEnd = 0;

using CollatorNfdText = StringBuilder<CollatorInlineBytes>;

bool CollatorIsAscii(StringView text) noexcept {
    for (const char byte : text) {
        if (static_cast<uint8>(byte) >= 0x80) {
            return false;
        }
    }

    return true;
}

// 요소에서 한 수준의 무게를 뽑는다. 0이면 그 수준에서 없는 요소다.
struct CollatorSecondaryWeight {
    uint32 operator()(uint64 element) const noexcept {
        return collation::SecondaryOf(element);
    }
};

struct CollatorPrimaryWeight {
    uint32 operator()(uint64 element) const noexcept {
        return collation::PrimaryOf(element);
    }
};

// 대소문자만의 수준이다(caseLevel). 둘째 무게가 있는 요소만 자리를 가진다.
struct CollatorCaseWeight {
    bool upperFirst;

    uint32 operator()(uint64 element) const noexcept {
        if (collation::SecondaryOf(element) == 0) {
            return 0;
        }

        const uint32 letterCase = collation::TertiaryOf(element) >> collation::ElementCaseShift;
        // 무게 0은 없는 자리라 1부터 센다.
        return 1 + (upperFirst ? CollatorMaxCase - letterCase : letterCase);
    }
};

struct CollatorTertiaryWeight {
    // 대문자를 앞세우면 대소문자 bit를 뒤집어 셋째 무게의 앞에 둔다.
    bool upperFirst;

    uint32 operator()(uint64 element) const noexcept {
        const uint16 weight = collation::TertiaryOf(element);
        if (!upperFirst) {
            return weight & ~CollatorCaseMask;
        }

        // 둘째 무게가 없는 요소의 셋째 무게는 다른 요소의 것보다 커야 한다(UCA 정렬 요소의 조건).
        if (collation::SecondaryOf(element) == 0) {
            return weight == 0 ? 0 : weight | CollatorCaseMask;
        }

        return weight ^ CollatorCaseMask;
    }
};

// 두 요소 열을 한 수준에서 비교한다. 무게가 없는 요소는 건너뛴다.
template <typename Weight>
int CollatorCompareLevel(Span<const uint64> left, Span<const uint64> right, const Weight& weight,
                         bool backwards) noexcept {
    const auto next = [&](Span<const uint64> elements, usize& at) noexcept -> uint32 {
        while (at < elements.Size()) {
            const usize index = backwards ? elements.Size() - 1 - at : at;
            ++at;
            if (const uint32 value = weight(elements[index]); value != 0) {
                return value;
            }
        }

        return 0;
    };
    usize leftAt = 0;
    usize rightAt = 0;
    while (true) {
        const uint32 leftWeight = next(left, leftAt);
        const uint32 rightWeight = next(right, rightAt);
        if (leftWeight != rightWeight) {
            return leftWeight < rightWeight ? -1 : 1;
        }

        if (leftWeight == 0) {
            return 0;
        }
    }
}

// text의 NFD를 storage에 만든다(ASCII는 그대로가 NFD다). 돌려준 뷰는 text나 storage를 가리킨다.
Result<StringView> CollatorNfd(StringView text, CollatorNfdText& storage) noexcept {
    if (text.ByteCount() > CollatorMaxBytes) {
        return Result<StringView>::Failure(ErrorCode::Overflow);
    }

    if (CollatorIsAscii(text)) {
        return Result<StringView>::Success(text);
    }

    if (auto normalized = TryNormalize(NormalizationForm::NFD, text, storage); !normalized) {
        return Result<StringView>::Failure(normalized.Error());
    }

    return Result<StringView>::Success(storage.View());
}

// 비교할 글자 하나다.
struct CollatorText {
    explicit CollatorText(Allocator& allocator) noexcept : storage(allocator), elements(allocator) {
    }

    Result<void> TryRead(const collation::Language* language, StringView text) noexcept {
        auto made = CollatorNfd(text, storage);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        nfd = made.Value();
        return collation::TryAppendElements(language, nfd, elements);
    }

    CollatorNfdText storage;
    StringView nfd;
    collation::ElementList elements;
};

Result<void> CollatorAppendWeight(uint32 weight, usize bytes, Array<uint8>& out) noexcept {
    for (usize index = bytes; index != 0; --index) {
        const auto byte = static_cast<uint8>(weight >> (8 * (index - 1)));
        if (auto pushed = out.TryPushBack(byte); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

template <typename Weight>
Result<void> CollatorAppendLevel(Span<const uint64> elements, const Weight& weight, bool backwards,
                                 usize bytes, Array<uint8>& out) noexcept {
    for (usize at = 0; at < elements.Size(); ++at) {
        const uint64 element = elements[backwards ? elements.Size() - 1 - at : at];
        if (const uint32 value = weight(element); value != 0) {
            if (auto appended = CollatorAppendWeight(value, bytes, out); !appended) {
                return appended;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CollatorAppendKey(const CollatorText& text, const collation::CompareRules& rules,
                               TextCompareLevel level, Array<uint8>& out) noexcept {
    const Span<const uint64> elements = text.elements.View();
    const auto endLevel = [&out]() noexcept {
        return CollatorAppendWeight(CollatorLevelEnd, sizeof(CollatorLevelEnd), out);
    };
    auto appended =
        CollatorAppendLevel(elements, CollatorPrimaryWeight{}, false, sizeof(uint32), out);
    if (appended && level >= TextCompareLevel::Secondary) {
        appended = endLevel();
        if (appended) {
            appended = CollatorAppendLevel(elements, CollatorSecondaryWeight{},
                                           rules.backwardsSecondary, sizeof(uint16), out);
        }
    }

    if (appended && level >= TextCompareLevel::Tertiary) {
        appended = endLevel();
        if (appended && rules.caseLevel) {
            appended = CollatorAppendLevel(elements, CollatorCaseWeight{rules.upperFirst}, false,
                                           sizeof(uint16), out);
            if (appended) {
                appended = endLevel();
            }
        }

        if (appended) {
            appended = CollatorAppendLevel(
                elements, CollatorTertiaryWeight{rules.upperFirst && !rules.caseLevel}, false,
                sizeof(uint16), out);
        }
    }

    if (appended && level >= TextCompareLevel::Identical) {
        appended = endLevel();
        if (appended) {
            appended = out.TryAppend(Span<const uint8>(
                reinterpret_cast<const uint8*>(text.nfd.Data()), text.nfd.ByteCount()));
        }
    }

    return appended;
}

} // namespace

TextCollator TextCollator::Find(const CultureTag& culture) noexcept {
    if (culture.IsEmpty() || IsPseudoCulture(culture)) {
        return Root();
    }

    const auto chain = BuildCultureChain(culture);
    if (!chain) {
        return Root();
    }

    for (usize step = 0; step < chain.Value().count; ++step) {
        if (const collation::Language* found =
                collation::FindLanguage(chain.Value().steps[step].View())) {
            return TextCollator(found);
        }
    }

    return Root();
}

int TextCollator::Compare(StringView left, StringView right,
                          TextCompareLevel level) const noexcept {
    if (left == right) {
        return 0;
    }

    Allocator& allocator = TextAllocator();
    CollatorText leftText(allocator);
    CollatorText rightText(allocator);
    if (!leftText.TryRead(language_, left) || !rightText.TryRead(language_, right)) {
        platform::Fatal(
            "TextCollator::Compare needs valid UTF-8 text of at most 64 MiB and enough memory");
    }

    const collation::CompareRules rules = collation::RulesOf(language_);
    const Span<const uint64> leftElements = leftText.elements.View();
    const Span<const uint64> rightElements = rightText.elements.View();
    int order = CollatorCompareLevel(leftElements, rightElements, CollatorPrimaryWeight{}, false);
    if (order == 0 && level >= TextCompareLevel::Secondary) {
        order = CollatorCompareLevel(leftElements, rightElements, CollatorSecondaryWeight{},
                                     rules.backwardsSecondary);
    }

    if (order == 0 && level >= TextCompareLevel::Tertiary) {
        if (rules.caseLevel) {
            order = CollatorCompareLevel(leftElements, rightElements,
                                         CollatorCaseWeight{rules.upperFirst}, false);
        }

        if (order == 0) {
            order = CollatorCompareLevel(
                leftElements, rightElements,
                CollatorTertiaryWeight{rules.upperFirst && !rules.caseLevel}, false);
        }
    }

    if (order == 0 && level >= TextCompareLevel::Identical) {
        // UTF-8의 byte 순은 코드 포인트 순이다.
        order = StringView::CompareBytes(leftText.nfd, rightText.nfd);
    }

    return order;
}

Result<void> TextCollator::TryMakeSortKey(StringView text, TextCompareLevel level,
                                          Array<uint8>& out) const noexcept {
    CollatorText read(TextAllocator());
    if (auto made = read.TryRead(language_, text); !made) {
        return made;
    }

    const usize before = out.Size();
    auto appended = CollatorAppendKey(read, collation::RulesOf(language_), level, out);
    if (!appended) {
        // 줄이는 것은 실패하지 않는다.
        const auto restored = out.TryResize(before);
        static_cast<void>(restored);
    }

    return appended;
}

int TextCollator::CompareSortKeys(Span<const uint8> left, Span<const uint8> right) noexcept {
    const usize shared = left.Size() < right.Size() ? left.Size() : right.Size();
    if (shared != 0) {
        if (const int order = platform::MemoryCompare(left.Data(), right.Data(), shared);
            order != 0) {
            return order < 0 ? -1 : 1;
        }
    }

    if (left.Size() == right.Size()) {
        return 0;
    }

    return left.Size() < right.Size() ? -1 : 1;
}

} // namespace rocks
