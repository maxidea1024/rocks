#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/CultureTag.h>
#include <Localization/TextAllocatorOverride.h>
#include <Localization/TextContext.h>
#include <Localization/TextSort.h>
#include <Platform/Fatal.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 화면 목록의 이름순 정렬이다(Docs/Design/Localization 5.11절 LZ13c).
namespace {

// 옮기기만 되는 줄이다.
struct TextSortRow {
    Text name;
    uint32 group = 0;
    uint32 number = 0;
};

TextContextSnapshot TextSortContext(StringView culture) noexcept {
    auto tag = CultureTag::Parse(culture);
    if (!tag) {
        platform::Fatal("The test culture is not valid");
    }

    auto made = TextContextSnapshot::Create(tag.Value(), Span<const CatalogSnapshot>());
    if (!made) {
        platform::Fatal("The test text context could not be created");
    }

    return Move(made.Value());
}

Array<TextSortRow> TextSortRows(Allocator& allocator, Span<const StringView> names) noexcept {
    Array<TextSortRow> rows(allocator);
    for (const StringView name : names) {
        TextSortRow row;
        row.name = Text::FromValue(name);
        row.number = static_cast<uint32>(rows.Size());
        if (!rows.TryPushBack(Move(row))) {
            platform::Fatal("The test rows could not be made");
        }
    }

    return rows;
}

Result<void> TextSortByName(const TextSortRow& row, ShownTextKey& key) noexcept {
    return key.Append(row.name);
}

// 줄의 처음 번호를 차례로 이은 값이다("3012" 꼴 — 열 줄보다 적은 목록만).
uint32 TextSortNumbers(const Array<TextSortRow>& rows) noexcept {
    uint32 result = 0;
    for (const TextSortRow& row : rows) {
        result = result * 10 + row.number;
    }

    return result;
}

} // namespace

TEST(TextSort_FollowsTheLanguage) {
    SystemAllocator allocator;
    const StringView names[] = {"\u00F6l", "zebra", "Ofen", "apfel"};
    // 독일어의 ö는 o 곁이고 스웨덴어의 ö는 z 뒤다.
    auto german = TextSortRows(allocator, names);
    REQUIRE(SortByShownText(german.View(), TextSortContext("de"), &TextSortByName));
    CHECK(TextSortNumbers(german) == 3201);
    auto swedish = TextSortRows(allocator, names);
    REQUIRE(SortByShownText(swedish.View(), TextSortContext("sv"), &TextSortByName));
    CHECK(TextSortNumbers(swedish) == 3210);
    // 원문 문맥은 루트 순서다.
    auto source = TextSortRows(allocator, names);
    REQUIRE(SortByShownText(source.View(), TextContextSnapshot::Source(), &TextSortByName));
    CHECK(TextSortNumbers(source) == 3201);
}

TEST(TextSort_EarlierPartsWinAndTiesKeepTheirOrder) {
    SystemAllocator allocator;
    const StringView names[] = {"b", "a", "ab", "a", "B"};
    auto rows = TextSortRows(allocator, names);
    const TextContextSnapshot context = TextSortContext("en");
    // 앞이 같은 이름("a", "ab")은 뒤에 붙인 것과 섞이지 않는다. 같은 이름은 원래 차례다.
    REQUIRE(SortByShownText(rows.View(), context, &TextSortByName));
    CHECK(TextSortNumbers(rows) == 13204);

    // 묶음이 이름보다 먼저다. 큰 수도 수의 순서다.
    for (TextSortRow& row : rows) {
        row.group = row.number < 2 ? 0x1000u : 0x20u;
    }

    REQUIRE(SortByShownText(rows.View(), context,
                            [](const TextSortRow& row, ShownTextKey& key) noexcept {
                                auto added = key.AppendNumber(row.group);
                                return added ? key.Append(row.name) : Move(added);
                            }));
    CHECK(TextSortNumbers(rows) == 32410);

    // 식별자는 언어와 무관한 byte 순이다(대문자가 앞이다).
    Array<StringView> identifiers(allocator);
    for (const StringView identifier : {StringView("b"), StringView("a"), StringView("B")}) {
        REQUIRE(identifiers.TryPushBack(identifier));
    }

    REQUIRE(SortByShownText(identifiers.View(), context,
                            [](const StringView& identifier, ShownTextKey& key) noexcept {
                                return key.AppendIdentifier(identifier);
                            }));
    CHECK(identifiers[0] == "B" && identifiers[1] == "a" && identifiers[2] == "b");

    // 빈 목록과 한 줄이다.
    REQUIRE(SortByShownText(Span<TextSortRow>(), context, &TextSortByName));
    REQUIRE(SortByShownText(Span<TextSortRow>(rows.Data(), 1), context, &TextSortByName));
    CHECK(TextSortNumbers(rows) == 32410);
}

TEST(TextSort_FailureLeavesTheItems) {
    SystemAllocator allocator;
    const StringView names[] = {"c", "b", "a"};
    auto rows = TextSortRows(allocator, names);
    const TextContextSnapshot context = TextSortContext("en");
    const auto refuse = [](const TextSortRow& row, ShownTextKey& key) noexcept {
        return row.number == 2 ? Result<void>::Failure(ErrorCode::NotFound) : key.Append(row.name);
    };
    CHECK(SortByShownText(rows.View(), context, refuse).Error() == ErrorCode::NotFound);
    CHECK(TextSortNumbers(rows) == 12);
    // 풀지 못하는 문구(빈 Text)와 잘못된 UTF-8이다.
    rows[1].name = Text();
    CHECK(SortByShownText(rows.View(), context, &TextSortByName).Error() ==
          ErrorCode::InvalidArgument);
    const auto malformed = [](const TextSortRow&, ShownTextKey& key) noexcept {
        return key.Append(StringView("\xFF"));
    };
    CHECK(SortByShownText(rows.View(), context, malformed).Error() == ErrorCode::InvalidArgument);
    CHECK(TextSortNumbers(rows) == 12);

    // 할당이 어디서 실패해도 줄은 그대로다.
    const auto byNumber = [](const TextSortRow& row, ShownTextKey& key) noexcept {
        return key.AppendNumber(row.number == 0 ? 9 : row.number);
    };
    bool finished = false;
    for (uint64 attempt = 1; attempt < 16 && !finished; ++attempt) {
        test::NFailAllocator failing(allocator);
        failing.FailOnAttempt(attempt);
        const ScopedTextAllocatorOverride scope(failing);
        const auto sorted = SortByShownText(rows.View(), context, byNumber);
        finished = sorted.IsOk();
        CHECK(finished || sorted.Error() == ErrorCode::OutOfMemory);
        CHECK(TextSortNumbers(rows) == (finished ? 120u : 12u));
    }

    CHECK(finished);
}

TEST(TextSort_CurrentContextFollowsTheProvider) {
    SourceTextContextProvider provider;
    {
        const TextContextProviderScope none(nullptr);
        CHECK(CurrentTextContext().IsValid());
        CHECK(CurrentTextContext().Culture() == TextContextSnapshot::Source().Culture());
    }

    const TextContextProviderScope installed(&provider);
    CHECK(CurrentTextContext().Revision() == provider.Acquire().Revision());
}
