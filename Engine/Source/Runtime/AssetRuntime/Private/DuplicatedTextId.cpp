#include <AssetRuntime/DuplicatedTextId.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>

// 복제 사본의 에셋 문구 새 id다(Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.2절
// LZ5c2a2)와 고른 id만 바꾸는 제자리 재발급(Docs/Design/Localization 7.3절 LZ5c3e2b1).
namespace rocks {

Guid DeriveDuplicatedTextId(AssetId copy, Guid old) noexcept {
    return DeriveGuid(DuplicatedTextDomain, copy.value, old);
}

bool IsChosenTextIdList(Span<const Guid> chosen) noexcept {
    for (usize index = 0; index < chosen.Size(); ++index) {
        if (chosen[index] == Guid{}) {
            return false;
        }

        if (index > 0 && !GuidLess(chosen[index - 1], chosen[index])) {
            return false;
        }
    }

    return true;
}

Guid DeriveChosenTextId(AssetId owner, Span<const Guid> chosen, Guid id) noexcept {
    if (chosen.IsEmpty()) {
        return DeriveDuplicatedTextId(owner, id);
    }

    const usize at = algo::LowerBound(chosen, id, GuidLess);
    if (at < chosen.Size() && chosen[at] == id) {
        return DeriveDuplicatedTextId(owner, id);
    }

    return id;
}

} // namespace rocks
