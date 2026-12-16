#include <AssetRuntime/DuplicatedTextId.h>
#include <ContentHashing/DeriveGuid.h>

// 복제 사본의 에셋 문구 새 id다(Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.2절
// LZ5c2a2).
namespace rocks {

Guid DeriveDuplicatedTextId(AssetId copy, Guid old) noexcept {
    return DeriveGuid(DuplicatedTextDomain, copy.value, old);
}

} // namespace rocks
