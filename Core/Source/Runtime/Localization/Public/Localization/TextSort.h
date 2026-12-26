#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Localization/TextCollator.h>
#include <Localization/TextContext.h>
#include <Localization/TextMemory.h>

// 화면 목록을 이름순으로 정렬한다(Docs/Design/Localization 5.11절 — LZ13c).
namespace rocks {

// 목록의 정렬 키를 만든다. 한 줄 안에서 앞에 붙인 것이 먼저 비교된다. SortByShownText가 만들어
// 넘긴다. U+0000이 든 글자는 순서가 늘 같을 뿐 어디에 놓일지는 정하지 않는다(조각의 끝을 그 값으로
// 적는다).
class ROCKS_LOCALIZATION_API ShownTextKey {
public:
    // context의 화면 언어로 풀고 견준다. context는 이 객체보다 오래 산다.
    explicit ShownTextKey(const TextContextSnapshot& context) noexcept;

    ShownTextKey(const ShownTextKey&) = delete;
    ShownTextKey& operator=(const ShownTextKey&) = delete;

    // 문구다. 풀어서 보이는 글자를 화면 언어의 순서로 비교한다. 오류: ResolveText의 오류.
    Result<void> Append(const Text& text) noexcept;
    // 이미 글자인 이름(에셋·Actor 이름)이다. 화면 언어의 순서로 비교한다. 오류: 잘못된 UTF-8
    // InvalidArgument.
    Result<void> Append(StringView shown) noexcept;
    // 식별자·경로다. byte 순으로 비교한다(언어와 무관하다).
    Result<void> AppendIdentifier(StringView identifier) noexcept;
    // 묶음 번호·TypeId처럼 작은 것이 앞인 수다.
    Result<void> AppendNumber(uint64 value) noexcept;

    Span<const uint8> View() const noexcept {
        return bytes_.View();
    }

private:
    const TextContextSnapshot& context_;
    TextCollator order_;
    Array<uint8> bytes_;
};

// items를 appendKey가 만든 키의 순서로 정렬한다. 키가 같으면 원래 순서를 지킨다. 줄마다 문구를 한
// 번만 풀므로 비교자에서 ResolveText를 부르는 것보다 싸다. 언어가 바뀌면 다시 부른다.
//
// appendKey는 Result<void>(const T& item, ShownTextKey& key) noexcept 꼴이다. 그 오류와 할당 실패를
// 돌려주며, 실패하면 items는 그대로다. T는 옮길 수 있으면 된다(복사하지 않는다).
//
// 사용 예(묶음 → 보이는 이름 → 식별자):
//   auto sorted = SortByShownText(rows.View(), context,
//                                 [](const Row& row, ShownTextKey& key) noexcept {
//       auto added = key.AppendNumber(row.group);
//       if (added) {
//           added = key.Append(row.displayName);
//       }
//
//       return added ? key.AppendIdentifier(row.id.View()) : Move(added);
//   });
template <typename T, typename AppendKey>
Result<void> SortByShownText(Span<T> items, const TextContextSnapshot& context,
                             const AppendKey& appendKey) noexcept {
    // 모든 줄의 키를 한 배열에 잇고 줄마다 그 구간을 기억한다.
    struct Row {
        usize start;
        usize size;
        usize index;
    };

    ShownTextKey key(context);
    Array<Row> rows(TextAllocator());
    Array<T> sorted(TextAllocator());
    if (auto reserved = rows.TryReserve(items.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = sorted.TryReserve(items.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < items.Size(); ++index) {
        const usize start = key.View().Size();
        if (auto appended = appendKey(static_cast<const T&>(items[index]), key); !appended) {
            return appended;
        }

        if (auto pushed = rows.TryPushBack(Row{start, key.View().Size() - start, index}); !pushed) {
            return pushed;
        }
    }

    const Span<const uint8> bytes = key.View();
    rows.Sort([bytes](const Row& left, const Row& right) noexcept {
        const int order = TextCollator::CompareSortKeys(
            Span<const uint8>(bytes.Data() + left.start, left.size),
            Span<const uint8>(bytes.Data() + right.start, right.size));
        return order != 0 ? order < 0 : left.index < right.index;
    });
    for (const Row& row : rows) {
        // 자리를 미리 잡아 실패하지 않는다.
        const auto pushed = sorted.TryPushBack(Move(items[row.index]));
        static_cast<void>(pushed);
    }

    for (usize index = 0; index < items.Size(); ++index) {
        items[index] = Move(sorted[index]);
    }

    return Result<void>::Success();
}

} // namespace rocks
