#include <Object/EditorCategories.h>

#include "TypeRegistryEditorMeta.h"

#include <Platform/Memory.h>

// 타입 범주 목록 병합이다(Docs/Design/EditorMetadata 2.9절). 목록은 ';'로 이은 범주 경로이고,
// 병합은 고정 크기 버퍼(MaxCategoryListBytes) 위에서 순서를 지키며 넣고 뺀다.
namespace rocks {

namespace {

// list의 항목마다 visit(item)을 부른다. visit이 거짓이면 멈추고 거짓이다.
template <class Visit>
bool ForEachCategoryItem(Span<const char> list, Visit visit) noexcept {
    usize start = 0;
    for (usize index = 0; index <= list.Size(); ++index) {
        if (index == list.Size() || list[index] == ';') {
            if (list.Size() != 0 && !visit(Span<const char>(list.Data() + start, index - start))) {
                return false;
            }

            start = index + 1;
        }
    }

    return true;
}

bool SameCategory(Span<const char> left, Span<const char> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool ValidCategoryList(Span<const char> list) noexcept {
    return list.Size() <= MaxCategoryListBytes &&
           ForEachCategoryItem(list, [](Span<const char> item) noexcept {
               return item.Size() != 0 && detail::IsCategoryPath(item);
           });
}

// 순서를 지키는 범주 목록 버퍼다(저장소는 MergedTypeCategories 칸).
class CategoryListBuffer {
public:
    explicit CategoryListBuffer(char* storage) noexcept : storage_(storage) {
    }

    Span<const char> View() const noexcept {
        return {storage_, size_};
    }

    bool Contains(Span<const char> item) const noexcept {
        return CategoryListContains(View(), item);
    }

    // 없으면 뒤에 붙인다. 버퍼를 넘으면 거짓이다.
    bool AppendUnique(Span<const char> item) noexcept {
        if (Contains(item)) {
            return true;
        }

        const usize separator = size_ != 0 ? 1 : 0;
        if (size_ + separator + item.Size() > MaxCategoryListBytes) {
            return false;
        }

        if (separator != 0) {
            storage_[size_++] = ';';
        }

        platform::MemoryCopy(storage_ + size_, item.Data(), item.Size());
        size_ += item.Size();
        return true;
    }

    // 있으면 빼고 참이다(남은 순서는 그대로).
    bool Remove(Span<const char> item) noexcept {
        usize start = 0;
        for (usize index = 0; index <= size_; ++index) {
            if (index != size_ && storage_[index] != ';') {
                continue;
            }

            if (SameCategory(Span<const char>(storage_ + start, index - start), item)) {
                // 항목과 앞 구분자(첫 항목이면 뒤 구분자)를 지운다.
                const usize from = start != 0 ? start - 1 : start;
                const usize to = start != 0 ? index : (index < size_ ? index + 1 : index);
                platform::MemoryMove(storage_ + from, storage_ + to, size_ - to);
                size_ -= to - from;
                return true;
            }

            start = index + 1;
        }

        return false;
    }

private:
    char* storage_;
    usize size_ = 0;
};

bool AppendAll(CategoryListBuffer& buffer, Span<const char> list) noexcept {
    return ForEachCategoryItem(
        list, [&](Span<const char> item) noexcept { return buffer.AppendUnique(item); });
}

// list의 항목 중 except에 없는 것만 붙인다.
bool AppendExcept(CategoryListBuffer& buffer, Span<const char> list,
                  Span<const char> except) noexcept {
    return ForEachCategoryItem(list, [&](Span<const char> item) noexcept {
        return CategoryListContains(except, item) || buffer.AppendUnique(item);
    });
}

bool Disjoint(Span<const char> left, Span<const char> right) noexcept {
    return ForEachCategoryItem(
        left, [&](Span<const char> item) noexcept { return !CategoryListContains(right, item); });
}

} // namespace

bool CategoryListContains(Span<const char> list, Span<const char> path) noexcept {
    return !ForEachCategoryItem(
        list, [&](Span<const char> item) noexcept { return !SameCategory(item, path); });
}

Result<void> MergeTypeCategories(const TypeEditorMeta* parent, const TypeEditorMeta& own,
                                 MergedTypeCategories& out) noexcept {
    const TypeEditorMeta empty{};
    const TypeEditorMeta& base = parent != nullptr ? *parent : empty;
    // own의 필드 숨김·여러 줄은 병합하지 않는다(Sparks가 받지 않는 지정자 — EditorMetadata 2.12절
    // 규칙 9). 조용히 버리지 않게 거부한다.
    if (own.hiddenFields.Size() != 0 || own.multiLineFields.Size() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const char> lists[] = {own.hideCategories,          own.showCategories,
                                      own.autoExpandCategories,    own.autoCollapseCategories,
                                      own.prioritizeCategories,    base.hideCategories,
                                      base.showCategories,         base.autoExpandCategories,
                                      base.autoCollapseCategories, base.prioritizeCategories};
    for (const Span<const char>& list : lists) {
        if (!ValidCategoryList(list)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!Disjoint(own.hideCategories, own.showCategories) ||
        !Disjoint(own.autoExpandCategories, own.autoCollapseCategories)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool showsNothing = false;
    CategoryListBuffer hide(out.hide);
    CategoryListBuffer show(out.show);
    CategoryListBuffer expand(out.autoExpand);
    CategoryListBuffer collapse(out.autoCollapse);
    CategoryListBuffer prioritize(out.prioritize);
    bool fits = AppendAll(hide, own.hideCategories) && AppendAll(hide, base.hideCategories) &&
                AppendAll(show, base.showCategories);
    // own 보임: 숨김에 있으면 지우고, 없으면 상위 경로가 숨겨졌을 때만 보임 목록에 남긴다(UE
    // MergeShowCategories — 숨김은 앞 항목을 지운 뒤의 상태로 본다).
    fits = fits && ForEachCategoryItem(own.showCategories, [&](Span<const char> item) noexcept {
               if (hide.Remove(item)) {
                   return true;
               }

               for (usize index = 0; index < item.Size(); ++index) {
                   if (item[index] == '|' && hide.Contains(Span<const char>(item.Data(), index))) {
                       return show.AppendUnique(item);
                   }
               }

               // 아무것도 다시 보이지 않는 항목이다(UE는 조용히 버린다 — 오류로 알린다).
               showsNothing = true;
               return false;
           });
    if (showsNothing) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    fits = fits && AppendAll(expand, own.autoExpandCategories) &&
           AppendExcept(expand, base.autoExpandCategories, own.autoCollapseCategories) &&
           AppendAll(collapse, own.autoCollapseCategories) &&
           AppendExcept(collapse, base.autoCollapseCategories, own.autoExpandCategories) &&
           AppendAll(prioritize, own.prioritizeCategories.Size() != 0 ? own.prioritizeCategories
                                                                      : base.prioritizeCategories);
    if (!fits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    out.meta = TypeEditorMeta{};
    out.meta.displayName = own.displayName;
    out.meta.category = own.category;
    out.meta.help = own.help;
    out.meta.hideCategories = hide.View();
    out.meta.showCategories = show.View();
    out.meta.autoExpandCategories = expand.View();
    out.meta.autoCollapseCategories = collapse.View();
    out.meta.prioritizeCategories = prioritize.View();
    out.meta.flags =
        (own.flags & static_cast<uint32>(TypeEditFlags::HiddenInPicker)) |
        ((own.flags | base.flags) & (static_cast<uint32>(TypeEditFlags::NotPlaceable) |
                                     static_cast<uint32>(TypeEditFlags::CollapseCategories)));
    // 선언 순서 목록은 상속하지 않는다(own의 view를 빌린다).
    out.meta.fieldOrder = own.fieldOrder;
    // 버튼도 상속하지 않는다(own의 view를 빌린다 — CollectEditorButtons가 사슬을 잇는다).
    out.meta.buttons = own.buttons;
    // 필드 숨김·여러 줄은 Sparks가 지정자를 받지 않으므로 부모의 병합 값을 그대로 잇는다(base의
    // view를 빌린다 — EditorMetadata 2.12절 규칙 9).
    out.meta.hiddenFields = base.hiddenFields;
    out.meta.multiLineFields = base.multiLineFields;
    return Result<void>::Success();
}

} // namespace rocks
