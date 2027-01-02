#pragma once

#include "AssetBrowserCreateItem.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/TextSort.h>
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

// bit 범주에 만들 수 있는 것을 메뉴 차례로 모은다: 묶지 않은 것, 하위 메뉴에 든 것, 머리글에 든
// 것이고, 묶음 이름 차례, 그 안은 보이는 이름 차례다(UE NewAssetContextMenu SortSubMenus). 글은
// 등록부의 것을 가리킨다. 오류: 할당 실패, 문구를 풀지 못함.
inline Result<void> ListCreateItems(const AssetKindRegistry& kinds, uint32 bit,
                                    Array<AssetBrowserCreateItem>& out) noexcept {
    AssetBrowserCreateItem item;
    for (usize slot = 0; slot < CreateItemSlots(kinds); ++slot) {
        if (!ReadCreateItem(kinds, slot, item) || !item.IsIn(bit)) {
            continue;
        }

        if (auto added = out.TryPushBack(item); !added) {
            return added;
        }
    }

    return SortByShownText(
        out.View(), CurrentTextContext(),
        [](const AssetBrowserCreateItem& row, ShownTextKey& key) noexcept -> Result<void> {
            const Text* const group = row.menu != nullptr ? row.menu : row.section;
            auto added =
                key.AppendNumber(row.menu != nullptr ? 1 : (row.section != nullptr ? 2 : 0));
            if (added && group != nullptr) {
                added = key.Append(*group);
            }

            return added ? key.Append(*row.name) : Move(added);
        });
}

// bit 범주의 만들 수 있는 것을 ListCreateItems의 차례로 넣는다. 묶음은 같은 문구(같은 Loc
// 키)끼리다. entry(menu, item)가 항목 하나를 넣는다.
template <class Entry>
Result<void> FillCreatableKinds(Allocator& allocator, ui::MenuBuilder& menu,
                                const AssetKindRegistry& kinds, uint32 bit,
                                const Entry& entry) noexcept {
    Array<AssetBrowserCreateItem> items(allocator);
    if (auto listed = ListCreateItems(kinds, bit, items); !listed) {
        return listed;
    }

    const AssetKindRegistry* source = &kinds;
    Allocator* memory = &allocator;
    for (usize at = 0; at < items.Size(); ++at) {
        const AssetBrowserCreateItem& item = items[at];
        if (item.menu == nullptr) {
            if (item.section != nullptr && (at == 0 || !SharesCreateSection(items[at - 1], item))) {
                menu.BeginSection(*item.section);
            }

            entry(menu, item);
            continue;
        }

        if (at != 0 && SharesCreateMenu(items[at - 1], item)) {
            continue;
        }

        // 종류는 메뉴가 열린 동안 바뀔 수 있어 열 때 다시 찾는다. 그 사이 없어졌으면 빈 메뉴다.
        const TypeId type = item.type;
        auto fill = ui::MenuFill::TryCreateLambda(
            allocator,
            [source, memory, type, bit, entry](ui::MenuBuilder& sub) noexcept -> Result<void> {
                const AssetKindDesc* const first = source->FindExact(type);
                Array<AssetBrowserCreateItem> members(*memory);
                if (auto listed = ListCreateItems(*source, bit, members); !listed) {
                    return listed;
                }

                for (const AssetBrowserCreateItem& member : members) {
                    if (first != nullptr && member.menu != nullptr &&
                        member.menu->IsIdentical(first->createMenu)) {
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

    return Result<void>::Success();
}

} // namespace rocks::editor
