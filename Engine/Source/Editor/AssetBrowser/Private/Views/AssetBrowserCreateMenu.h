#pragma once

#include "AssetBrowserCreateItem.h"

#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <UiFramework/Menus/MenuBuilder.h>

// Add 메뉴의 범주 하위 메뉴 내용이다(Docs/Design/RocksStrata 33.12절 5·9·11).
namespace rocks::editor {

// bit 범주에 만들 수 있는 것이 있는지다.
inline bool HasCreatableKinds(const AssetKindRegistry& kinds, uint32 bit) noexcept {
    AssetBrowserCreateItem item;
    for (usize slot = 0; slot < CreateItemSlots(kinds); ++slot) {
        if (ReadCreateItem(kinds, slot, item) && item.IsIn(bit)) {
            return true;
        }
    }

    return false;
}

// 두 항목이 같은 하위 메뉴에 드는지다.
inline bool SharesCreateMenu(const AssetBrowserCreateItem& left,
                             const AssetBrowserCreateItem& right) noexcept {
    return left.menu != nullptr && right.menu != nullptr && left.menu->IsIdentical(*right.menu);
}

// 두 항목이 같은 머리글에 드는지다. 하위 메뉴에 든 항목의 머리글은 보지 않는다.
inline bool SharesCreateSection(const AssetBrowserCreateItem& left,
                                const AssetBrowserCreateItem& right) noexcept {
    return left.menu == nullptr && right.menu == nullptr && left.section != nullptr &&
           right.section != nullptr && left.section->IsIdentical(*right.section);
}

// slot 앞에 slot의 항목과 shares인 항목이 있는지다(묶음마다 처음 한 번만 만들려고 본다).
inline bool HasEarlierCreateItem(const AssetKindRegistry& kinds, usize slot, uint32 bit,
                                 const AssetBrowserCreateItem& item,
                                 bool (*shares)(const AssetBrowserCreateItem&,
                                                const AssetBrowserCreateItem&) noexcept) noexcept {
    AssetBrowserCreateItem before;
    for (usize at = 0; at < slot; ++at) {
        if (ReadCreateItem(kinds, at, before) && before.IsIn(bit) && shares(before, item)) {
            return true;
        }
    }

    return false;
}

// bit 범주의 만들 수 있는 것을 넣는다. 묶지 않은 것, 하위 메뉴(createMenu), 머리글
// 묶음(createSection) 순서다. 묶음은 같은 문구(같은 Loc 키)끼리다. entry(menu, item)가 항목
// 하나를 넣는다.
template <class Entry>
Result<void> FillCreatableKinds(Allocator& allocator, ui::MenuBuilder& menu,
                                const AssetKindRegistry& kinds, uint32 bit,
                                const Entry& entry) noexcept {
    const usize slots = CreateItemSlots(kinds);
    AssetBrowserCreateItem item;
    for (usize slot = 0; slot < slots; ++slot) {
        if (ReadCreateItem(kinds, slot, item) && item.IsIn(bit) && item.menu == nullptr &&
            item.section == nullptr) {
            entry(menu, item);
        }
    }

    const AssetKindRegistry* source = &kinds;
    for (usize slot = 0; slot < slots; ++slot) {
        if (!ReadCreateItem(kinds, slot, item) || !item.IsIn(bit) || item.menu == nullptr ||
            HasEarlierCreateItem(kinds, slot, bit, item, &SharesCreateMenu)) {
            continue;
        }

        // 종류는 메뉴가 열린 동안 바뀔 수 있어 열 때 다시 찾는다. 그 사이 없어졌으면 빈 메뉴다.
        const TypeId type = item.type;
        auto fill = ui::MenuFill::TryCreateLambda(
            allocator, [source, type, bit, entry](ui::MenuBuilder& sub) noexcept -> Result<void> {
                const AssetKindDesc* first = source->FindExact(type);
                AssetBrowserCreateItem member;
                for (usize at = 0; first != nullptr && at < CreateItemSlots(*source); ++at) {
                    if (ReadCreateItem(*source, at, member) && member.IsIn(bit) &&
                        member.menu != nullptr && member.menu->IsIdentical(first->createMenu)) {
                        entry(sub, member);
                    }
                }

                return Result<void>::Success();
            });
        if (!fill) {
            return Result<void>::Failure(fill.Error());
        }

        menu.AddSubMenu(*item.menu, Move(fill.Value()));
    }

    for (usize slot = 0; slot < slots; ++slot) {
        if (!ReadCreateItem(kinds, slot, item) || !item.IsIn(bit) || item.menu != nullptr ||
            item.section == nullptr ||
            HasEarlierCreateItem(kinds, slot, bit, item, &SharesCreateSection)) {
            continue;
        }

        menu.BeginSection(*item.section);
        AssetBrowserCreateItem member;
        for (usize at = slot; at < slots; ++at) {
            if (ReadCreateItem(kinds, at, member) && member.IsIn(bit) &&
                SharesCreateSection(member, item)) {
                entry(menu, member);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
