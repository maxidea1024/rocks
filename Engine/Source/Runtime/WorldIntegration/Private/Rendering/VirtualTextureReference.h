#pragma once

#include <Object/Object.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 컴포넌트의 가상 텍스처 목록에서 그릴 수 있는 항목인가다. 비었거나 에셋 안의 다른 객체를 가리키는
// 항목은 없는 것으로 본다.
inline bool IsVirtualTextureReference(const SoftObjectRef<Object>& reference) noexcept {
    return !reference.asset.IsNull() && reference.objectPath.IsEmpty();
}

} // namespace rocks
