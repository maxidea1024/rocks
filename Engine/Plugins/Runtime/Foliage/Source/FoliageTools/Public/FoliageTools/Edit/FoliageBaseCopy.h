#pragma once

#include <FoliageTools/Search/FoliageRowKey.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 복제한 바닥 하나다(FoliageBaseEdit::Copy).
struct FoliageBaseCopy {
    // 칸의 바닥 표에서 원본의 줄이다. 원본 컴포넌트는 이미 없어도 된다.
    FoliageRowKey row;
    // 사본의 컴포넌트(SceneComponent)다. 지금 있는 자리에 식생을 놓는다.
    ObjectHandle component;
};

} // namespace rocks
