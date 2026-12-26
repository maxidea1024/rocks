#include "CollationElements.h"

#include "CollationTables.generated.h"

#include <Base/Types.h>
#include <Core/Text/Unicode.h>

namespace rocks::detail::collation {
namespace {

using PointList = ShortList<uint32, InlineElements>;

static_assert(CaseShift == ElementCaseShift, "The element layout and the tables must agree");

constexpr uint32 SpanStartMask = (1u << SpanStartBits) - 1;
constexpr uint32 SpanCountMask = (1u << SpanCountBits) - 1;
constexpr uint32 PointMask = (1u << PointBits) - 1;
constexpr uint32 RunGrowsFlag = 1u << PointBits;
constexpr uint32 RunCountShift = PointBits + 1;
constexpr uint32 ContextLengthMask = (1u << ContextLengthBits) - 1;
constexpr uint32 PackedPrimaryShift = PackedSecondaryBits + PackedTertiaryBits;
constexpr uint32 UpperCaseBits = 2;

constexpr uint32 FirstHangulSyllable = 0xAC00;
constexpr uint32 FirstHangulLead = 0x1100;
constexpr uint32 FirstHangulVowel = 0x1161;
constexpr uint32 BeforeFirstHangulTrail = 0x11A7;
constexpr uint32 HangulTrailCount = 28;
constexpr uint32 HangulVowelBlock = 21 * HangulTrailCount;
constexpr usize MaxSyllableJamo = 3;
// 떨어진 축약을 찾을 때 살펴보는 결합 부호의 상한이다(건너뛰는 것은 29개까지다). Unicode의
// Stream-Safe Text Format(UAX #15)이 한 글자에 두는 상한과 같다. 없으면 부호만 길게 이은 글자가
// 제곱 시간이 된다.
constexpr usize MaxScannedMarks = 30;

constexpr uint64 MakeElement(uint32 primary, uint32 secondary, uint32 tertiary) noexcept {
    return (static_cast<uint64>(primary) << 32) | (static_cast<uint64>(secondary) << 16) | tertiary;
}

uint64 Unpack(uint32 packed) noexcept {
    if ((packed & UniqueFlag) != 0) {
        return UniqueElements[packed & ~UniqueFlag];
    }

    const uint32 tertiary = packed & ((1u << PackedTertiaryBits) - 1);
    const uint32 secondary = (packed >> PackedTertiaryBits) & ((1u << PackedSecondaryBits) - 1);
    // 둘째 순위 1은 common이고 2부터는 결합 부호의 무게다.
    uint32 secondaryWeight = secondary << SecondaryShift;
    if (secondary > 1) {
        secondaryWeight = IgnorableSecondaryBase + ((secondary - 1) << SecondaryShift);
    }

    const uint32 upper = (UpperTertiaryRanks >> tertiary) & 1u;
    return MakeElement((packed >> PackedPrimaryShift) << PrimaryShift, secondaryWeight,
                       (tertiary << TertiaryShift) | ((upper * UpperCaseBits) << CaseShift));
}

// 글자 하나의 대응이다: 요소 하나, 또는 value의 요소·문맥이다.
struct Found {
    uint64 single = 0;
    uint32 value = 0;
    bool isSingle = false;
};

constexpr Found Single(uint64 element) noexcept {
    return Found{.single = element, .isSingle = true};
}

// point와 같은 줄이다. 없으면 null이다.
const Mapping* FindMapping(Span<const Mapping> mappings, uint32 point) noexcept {
    usize low = 0;
    usize high = mappings.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (mappings[middle].point < point) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < mappings.Size() && mappings[low].point == point ? &mappings[low] : nullptr;
}

// 정렬된 values에서 value의 자리다. 없으면 IndexNone이다.
usize FindOffset(Span<const uint16> values, uint32 value) noexcept {
    usize low = 0;
    usize high = values.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (values[middle] < value) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < values.Size() && values[low] == value ? low : IndexNone;
}

Found ImplicitOf(uint32 point) noexcept {
    uint32 implicitClass = UnassignedClass;
    for (const ImplicitRange& range : ImplicitRanges) {
        if (point <= range.last) {
            if (point >= range.first) {
                implicitClass = range.implicitClass;
            }

            break;
        }
    }

    return Single(MakeElement(ImplicitBase | (implicitClass << ImplicitClassShift) | point,
                              CommonSecondary, CommonTertiary));
}

Found FindRoot(uint32 point) noexcept {
    // 첫 글자가 point 이하인 마지막 구간이다.
    usize low = 0;
    usize high = RootRunsCount;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if ((RootRuns[middle].key & PointMask) <= point) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low != 0) {
        const Run& run = RootRuns[low - 1];
        const uint32 offset = point - (run.key & PointMask);
        if (offset < run.key >> RunCountShift) {
            const uint32 steps = (run.key & RunGrowsFlag) != 0 ? offset : 0;
            return Single(Unpack(run.element + (steps << PackedPrimaryShift)));
        }
    }

    const Mapping* own = FindMapping(Span<const Mapping>(Mappings, RootMappingsCount), point);
    return own != nullptr ? Found{.value = own->value} : ImplicitOf(point);
}

Found FindIn(const Language* language, uint32 point) noexcept {
    if (language == nullptr) {
        return FindRoot(point);
    }

    if (const Mapping* own = FindMapping(
            Span<const Mapping>(Mappings + language->mappings, language->mappingCount), point)) {
        return Found{.value = own->value};
    }

    for (uint32 index = 0; index < language->offsetTableCount; ++index) {
        const OffsetTable& table = OffsetTables[language->offsetTables + index];
        if (point < table.first) {
            continue;
        }

        const uint16* values = Offsets + table.start;
        const uint32 offset = point - table.first;
        uint32 found = 0;
        if (table.dense != 0) {
            found = offset < table.count ? values[offset] : 0;
        } else if (const usize at = FindOffset(Span<const uint16>(values, table.count), offset);
                   at != IndexNone) {
            found = values[table.count + at];
        }

        if (found != 0) {
            return Single(MakeElement(table.primary + found, CommonSecondary, CommonTertiary));
        }
    }

    return FindRoot(point);
}

Result<void> AppendSpan(uint32 value, ElementList& out) noexcept {
    const uint32* packed = Elements + (value & SpanStartMask);
    const uint32 count = (value >> SpanStartBits) & SpanCountMask;
    for (uint32 index = 0; index < count; ++index) {
        if (auto pushed = out.TryPushBack(Unpack(packed[index])); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 한글 음절의 요소를 가진 한자다(ko). 그런 글자가 아니면 handled는 거짓이다.
Result<void> AppendSyllable(const Language* language, uint32 point, ElementList& out,
                            bool& handled) noexcept {
    handled = false;
    if (language == nullptr || language->syllableCount == 0) {
        return Result<void>::Success();
    }

    const uint16* values = Offsets + language->syllables;
    const usize count = language->syllableCount;
    const usize at = FindOffset(Span<const uint16>(values, count), point);
    if (at == IndexNone) {
        return Result<void>::Success();
    }

    handled = true;
    const uint32 syllable = values[count + at] - FirstHangulSyllable;
    const uint32 trail = syllable % HangulTrailCount;
    const uint32 jamo[MaxSyllableJamo] = {FirstHangulLead + syllable / HangulVowelBlock,
                                          FirstHangulVowel +
                                              syllable % HangulVowelBlock / HangulTrailCount,
                                          BeforeFirstHangulTrail + trail};
    const usize jamoCount = trail != 0 ? MaxSyllableJamo : MaxSyllableJamo - 1;
    for (usize index = 0; index < jamoCount; ++index) {
        // 자모는 요소가 하나다(생성기가 확인한다).
        uint64 element = FindRoot(jamo[index]).single;
        if (index + 1 == jamoCount) {
            element += static_cast<uint64>(values[2 * count + at]) << 16;
        }

        if (auto pushed = out.TryPushBack(element); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool Matches(Span<const uint32> points, usize at, const uint32* expected, usize count) noexcept {
    if (count > points.Size() - at) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        if (points[at + index] != expected[index]) {
            return false;
        }
    }

    return true;
}

struct ContextView {
    const uint32* prefix = nullptr;
    const uint32* suffix = nullptr;
    usize prefixCount = 0;
    usize suffixCount = 0;

    explicit ContextView(const Context& context) noexcept
        : prefix(ContextPoints + (context.text & SpanStartMask)),
          prefixCount((context.text >> SpanStartBits) >> ContextLengthBits),
          suffixCount((context.text >> SpanStartBits) & ContextLengthMask) {
        suffix = prefix + prefixCount;
    }
};

// points[at]의 문맥 가운데 맞는 것을 골라 요소를 붙이고, 쓴 글자 수를 consumed에 둔다. 떨어져 있는
// 결합 부호를 끌어와 쓰면 건너뛴 부호의 앞으로 옮긴다(UCA S2.1).
Result<void> AppendContext(uint32 value, PointList& points, usize at, ElementList& out,
                           usize& consumed) noexcept {
    const Span<const Context> contexts(Contexts + (value & SpanStartMask),
                                       (value >> SpanStartBits) & SpanCountMask);
    // 앞 문맥이 긴 것, 뒤 글자가 많은 것이 먼저이고 마지막은 문맥이 없는 줄이라 늘 하나는 맞는다.
    usize match = contexts.Size() - 1;
    for (usize index = 0; index < contexts.Size(); ++index) {
        const ContextView context(contexts[index]);
        if (context.prefixCount <= at &&
            Matches(points.View(), at - context.prefixCount, context.prefix, context.prefixCount) &&
            Matches(points.View(), at + 1, context.suffix, context.suffixCount)) {
            match = index;
            break;
        }
    }

    consumed = 1 + ContextView(contexts[match]).suffixCount;
    uint8 skippedClass = 0;
    for (usize next = at + consumed;
         next < points.View().Size() && next - (at + consumed) < MaxScannedMarks; ++next) {
        const uint32 point = points.View()[next];
        const uint8 combining = GetCanonicalCombiningClass(point);
        if (combining == 0) {
            break;
        }

        // 건너뛴 부호와 결합 등급이 같으면 막힌 것이다(NFD라 등급은 줄지 않는다).
        bool extended = false;
        if (combining != skippedClass) {
            const ContextView current(contexts[match]);
            for (usize index = 0; index < match && !extended; ++index) {
                const ContextView longer(contexts[index]);
                if (longer.prefixCount == current.prefixCount &&
                    longer.suffixCount == current.suffixCount + 1 &&
                    longer.suffix[current.suffixCount] == point &&
                    Matches(Span<const uint32>(longer.prefix, longer.prefixCount), 0,
                            current.prefix, current.prefixCount) &&
                    Matches(Span<const uint32>(longer.suffix, longer.suffixCount), 0,
                            current.suffix, current.suffixCount)) {
                    match = index;
                    extended = true;
                }
            }
        }

        if (extended) {
            points.MoveForward(next, at + consumed);
            ++consumed;
        } else {
            skippedClass = combining;
        }
    }

    return AppendSpan(contexts[match].elements, out);
}

uint32 Reorder(const Language* language, uint32 primary) noexcept {
    // 구간은 시작 순이고 첫 구간은 0에서 시작한다. 몇 개뿐이라 차례로 본다.
    uint32 delta = 0;
    for (uint32 index = 0; index < language->reorderRangeCount; ++index) {
        const ReorderRange& range = ReorderRanges[language->reorderRanges + index];
        if (primary < range.start) {
            break;
        }

        delta = range.delta;
    }

    return primary + delta;
}

} // namespace

CompareRules RulesOf(const Language* language) noexcept {
    if (language == nullptr) {
        return CompareRules{};
    }

    return CompareRules{.upperFirst = language->upperFirst,
                        .caseLevel = language->caseLevel,
                        .backwardsSecondary = language->backwardsSecondary};
}

const Language* FindLanguage(StringView key) noexcept {
    usize low = 0;
    usize high = LanguageIndexesCount;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order = StringView::CompareBytes(StringView(LanguageIndexes[middle].key), key);
        if (order == 0) {
            return &Languages[LanguageIndexes[middle].language];
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

Result<void> TryAppendElements(const Language* language, StringView nfd,
                               ElementList& out) noexcept {
    auto decoded = nfd.TryCodePoints();
    if (!decoded) {
        return Result<void>::Failure(decoded.Error());
    }

    PointList points(out.GetAllocator());
    for (const char32_t point : decoded.Value()) {
        if (auto pushed = points.TryPushBack(point); !pushed) {
            return pushed;
        }
    }

    // shifted: 공백·문장 부호와 그 뒤에 붙은 부호를 없는 것으로 본다.
    const bool shifted = language != nullptr && language->shifted;
    const bool reorders = language != nullptr && language->reorderRangeCount != 0;
    bool afterVariable = false;
    ElementList found(out.GetAllocator());
    for (usize at = 0; at < points.View().Size();) {
        found.Clear();
        usize consumed = 1;
        const uint32 point = points.View()[at];
        bool isSyllable = false;
        if (auto appended = AppendSyllable(language, point, found, isSyllable); !appended) {
            return appended;
        }

        if (!isSyllable) {
            const Found mapping = FindIn(language, point);
            Result<void> appended = Result<void>::Success();
            if (mapping.isSingle) {
                appended = found.TryPushBack(mapping.single);
            } else if ((mapping.value & ContextFlag) != 0) {
                appended = AppendContext(mapping.value, points, at, found, consumed);
            } else {
                appended = AppendSpan(mapping.value, found);
            }

            if (!appended) {
                return appended;
            }
        }

        at += consumed;
        for (const uint64 element : found.View()) {
            const uint32 primary = PrimaryOf(element);
            if (shifted) {
                if (primary >= VariableFirst && primary < VariableLimit) {
                    afterVariable = true;
                    continue;
                }

                if (primary == 0 && afterVariable) {
                    continue;
                }

                afterVariable = false;
            }

            const uint32 moved = reorders && primary != 0 ? Reorder(language, primary) : primary;
            const uint64 value = MakeElement(moved, SecondaryOf(element), TertiaryOf(element));
            if (auto pushed = out.TryPushBack(value); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail::collation
