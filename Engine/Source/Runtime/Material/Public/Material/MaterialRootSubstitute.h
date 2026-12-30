#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// 부모 사슬을 따라가다 루트 머티리얼 from을 만나면 대신 읽을 객체 to다. 에디터가 적용하지 않은
// 편집이 있는 머티리얼의 적용한 판을 읽을 때 쓴다(Docs/Design/MaterialEditor 15.1절 MED118). from이
// null이면 바꾸지 않는다.
//
// 사용 예:
//   auto light = ResolveMaterialLightBakeSettings(registry, access, parent, {opened, applied});
struct MaterialRootSubstitute {
    ObjectHandle from{};
    ObjectHandle to{};

    ObjectHandle Follow(ObjectHandle material) const noexcept {
        return !from.IsNull() && material == from ? to : material;
    }
};

} // namespace rocks
