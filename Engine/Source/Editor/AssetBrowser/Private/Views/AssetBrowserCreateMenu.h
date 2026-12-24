#pragma once

#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindDesc.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <UiFramework/Menus/MenuBuilder.h>

// Add 메뉴의 범주 하위 메뉴 내용이다(Docs/Design/RocksStrata 33.12절 5·9).
namespace rocks::editor {

// 만들기 메뉴에서 bit 범주에 보일 종류인지다. 범주가 없으면 Misc다.
inline bool IsCreatableIn(const AssetKindDesc& kind, uint32 bit) noexcept {
    const uint32 categories =
        kind.categories != 0 ? kind.categories : AssetCategoryBit(AssetCategory::Misc);
    return kind.create.IsBound() && (categories & bit) != 0;
}

// menuIndex번째 종류와 같은 하위 메뉴에 드는지다.
inline bool SharesCreateMenu(const AssetKindRegistry& kinds, usize index, usize menuIndex,
                             uint32 bit) noexcept {
    const AssetKindDesc& kind = kinds.At(index);
    return IsCreatableIn(kind, bit) && kind.createMenu.IsIdentical(kinds.At(menuIndex).createMenu);
}

// bit 범주의 만들 수 있는 종류를 넣는다. createMenu가 있는 종류는 같은 문구(같은 Loc 키)끼리
// 하위 메뉴로 모아 뒤에 둔다. entry(menu, kind)가 항목 하나를 넣는다.
template <class Entry>
Result<void> FillCreatableKinds(Allocator& allocator, ui::MenuBuilder& menu,
                                const AssetKindRegistry& kinds, uint32 bit,
                                const Entry& entry) noexcept {
    for (usize at = 0; at < kinds.Count(); ++at) {
        const AssetKindDesc& kind = kinds.At(at);
        if (IsCreatableIn(kind, bit) && kind.createMenu.IsEmpty()) {
            entry(menu, kind);
        }
    }

    const AssetKindRegistry* source = &kinds;
    for (usize at = 0; at < kinds.Count(); ++at) {
        bool first = IsCreatableIn(kinds.At(at), bit) && !kinds.At(at).createMenu.IsEmpty();
        for (usize before = 0; first && before < at; ++before) {
            first = !SharesCreateMenu(kinds, before, at, bit);
        }

        if (!first) {
            continue;
        }

        // 종류는 메뉴가 열린 동안 바뀔 수 있어 열 때 다시 찾는다. 그 사이 없어졌으면 빈 메뉴다.
        const TypeId type = kinds.At(at).type;
        auto fill = ui::MenuFill::TryCreateLambda(
            allocator, [source, type, bit, entry](ui::MenuBuilder& sub) noexcept -> Result<void> {
                usize menuIndex = 0;
                while (menuIndex < source->Count() && source->At(menuIndex).type != type) {
                    ++menuIndex;
                }

                for (usize index = 0; menuIndex < source->Count() && index < source->Count();
                     ++index) {
                    if (SharesCreateMenu(*source, index, menuIndex, bit)) {
                        entry(sub, source->At(index));
                    }
                }

                return Result<void>::Success();
            });
        if (!fill) {
            return Result<void>::Failure(fill.Error());
        }

        menu.AddSubMenu(kinds.At(at).createMenu, Move(fill.Value()));
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
