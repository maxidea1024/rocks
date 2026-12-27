#pragma once

#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 만들기 메뉴에 보일 항목 하나다(Docs/Design/RocksStrata 33.12절 5·11): 종류 자신을 만들거나,
// 따로 등록한 만드는 방법(AssetCreationDesc)이다. 글은 등록부의 것을 가리키므로 등록이 바뀌기
// 전까지만 쓴다.
struct AssetBrowserCreateItem {
    TypeId type{};
    // 0이면 종류 자신이고, 아니면 AssetKindRegistry::Creation::id다.
    uint64 creation = 0;
    const Text* name = nullptr;
    const Text* section = nullptr;
    // 하위 메뉴 이름이다(없으면 null).
    const Text* menu = nullptr;
    ui::VectorImageKey icon{};
    uint32 categories = 0;

    bool IsIn(uint32 bit) const noexcept {
        const uint32 bits = categories != 0 ? categories : AssetCategoryBit(AssetCategory::Misc);
        return (bits & bit) != 0;
    }
};

// kinds에서 만들 수 있는 항목의 자리 수다. 자리에는 만들 수 없는 종류도 들어 있다.
inline usize CreateItemSlots(const AssetKindRegistry& kinds) noexcept {
    return kinds.Count() + kinds.Creations().Size();
}

// slot 자리의 항목이다. 종류가 앞이고 따로 등록한 방법이 뒤다. 만들 수 없는 종류면 거짓이다.
//
// 사용 예:
//   AssetBrowserCreateItem item;
//   for (usize slot = 0; slot < CreateItemSlots(kinds); ++slot) {
//       if (ReadCreateItem(kinds, slot, item) && item.IsIn(bit)) { ... }
//   }
inline bool ReadCreateItem(const AssetKindRegistry& kinds, usize slot,
                           AssetBrowserCreateItem& out) noexcept {
    if (slot < kinds.Count()) {
        const AssetKindDesc& kind = kinds.At(slot);
        out = {.type = kind.type,
               .name = &kind.displayName,
               .section = kind.createSection.IsEmpty() ? nullptr : &kind.createSection,
               .menu = kind.createMenu.IsEmpty() ? nullptr : &kind.createMenu,
               .icon = kind.icon,
               .categories = kind.categories};
        return kind.create.IsBound();
    }

    const AssetKindRegistry::Creation& creation = kinds.Creations()[slot - kinds.Count()];
    out = {.type = creation.desc.type,
           .creation = creation.id,
           .name = &creation.desc.displayName,
           .section =
               creation.desc.createSection.IsEmpty() ? nullptr : &creation.desc.createSection,
           .icon = creation.desc.icon,
           .categories = creation.desc.categories};
    return true;
}

} // namespace rocks::editor
