#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스크립트가 부른 가상 텍스처 미리 부르기 하나를 가리킨다(Docs/Design/VirtualTexture 9.1.3절).
// 부른 볼륨 component에서만 뜻이 있다. 0이 null이다. 저장해서 쓸 수 없다.
//
// 사용 예(Sparks - 순간 이동 앞):
//   let ready = try volume.PreloadBounds(low, high, 0);
//   while (!volume.IsPreloadFinished(ready)) { await NextFrame(); }
ROCKS_STRUCT(ScriptType)
struct VirtualTexturePreloadHandle {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptReadOnly) uint64 id = 0;

    bool IsNull() const noexcept {
        return id == 0;
    }

    friend bool operator==(VirtualTexturePreloadHandle left,
                           VirtualTexturePreloadHandle right) noexcept {
        return left.id == right.id;
    }
};

} // namespace rocks
