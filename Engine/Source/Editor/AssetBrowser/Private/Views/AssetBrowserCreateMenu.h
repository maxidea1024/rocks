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

// 묶음 하나의 종류를 넣는다. inGroup(index)가 그 묶음의 종류인지다. createSection이 없는 종류가
// 먼저고, 같은 문구끼리 제목 아래에 모인 묶음이 뒤에 온다. 제목 있는 묶음을 넣었으면 참이다.
template <class InGroup, class Entry>
bool FillKindGroup(ui::MenuBuilder& menu, const AssetKindRegistry& kinds, const InGroup& inGroup,
                   const Entry& entry) noexcept {
    for (usize at = 0; at < kinds.Count(); ++at) {
        if (inGroup(at) && kinds.At(at).createSection.IsEmpty()) {
            entry(menu, kinds.At(at));
        }
    }

    bool sections = false;
    for (usize at = 0; at < kinds.Count(); ++at) {
        const Text& heading = kinds.At(at).createSection;
        bool first = inGroup(at) && !heading.IsEmpty();
        for (usize before = 0; first && before < at; ++before) {
            first = !inGroup(before) || !kinds.At(before).createSection.IsIdentical(heading);
        }

        if (!first) {
            continue;
        }

        sections = true;
        menu.BeginSection(heading);
        for (usize index = at; index < kinds.Count(); ++index) {
            if (inGroup(index) && kinds.At(index).createSection.IsIdentical(heading)) {
                entry(menu, kinds.At(index));
            }
        }
    }

    return sections;
}

// bit 범주의 만들 수 있는 종류를 넣는다. createMenu가 있는 종류는 같은 문구(같은 Loc 키)끼리
// 하위 메뉴로 모아 뒤에 둔다. entry(menu, kind)가 항목 하나를 넣는다.
template <class Entry>
Result<void> FillCreatableKinds(Allocator& allocator, ui::MenuBuilder& menu,
                                const AssetKindRegistry& kinds, uint32 bit,
                                const Entry& entry) noexcept {
    const bool sections = FillKindGroup(
        menu, kinds,
        [&kinds, bit](usize index) noexcept {
            const AssetKindDesc& kind = kinds.At(index);
            return IsCreatableIn(kind, bit) && kind.createMenu.IsEmpty();
        },
        entry);
    if (sections) {
        // 하위 메뉴가 마지막 제목 아래에 들지 않게 한다.
        menu.BeginSection();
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

                if (menuIndex < source->Count()) {
                    (void)FillKindGroup(
                        sub, *source,
                        [source, menuIndex, bit](usize index) noexcept {
                            return SharesCreateMenu(*source, index, menuIndex, bit);
                        },
                        entry);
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
