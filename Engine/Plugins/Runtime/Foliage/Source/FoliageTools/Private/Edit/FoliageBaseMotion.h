#pragma once

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageInstance.h>

namespace rocks {

// 바닥이 before에서 after로 움직였을 때 식생을 함께 옮길 수 있는지다. 어느 배율의 축이든 0에
// 가까우면 거짓이다. 0에서는 역이 없고, 0으로 가면 식생이 한 면에 붙어 다시 펼 수 없다.
ROCKS_FOLIAGETOOLS_API bool CanMoveWithFoliageBase(const Transform& before,
                                                   const Transform& after) noexcept;

// 바닥이 before에서 after로 움직였을 때 instance의 새 값이다(Docs/Design/Foliage 12.4절). cell은
// 칸의 월드 변환이다. 밑동이 바닥의 같은 점에 남고, 크기와 zOffset은 그대로다. 법선에 맞춘 식생은
// 맞추기 전의 회전도 고쳐 다음에 다시 맞춰도 방향이 돌지 않는다. CanMoveWithFoliageBase가 참일 때만
// 부른다. 오류: 칸의 역변환이 없음, 유한하지 않은 값.
ROCKS_FOLIAGETOOLS_API Result<FoliageInstance>
MovedWithFoliageBase(const FoliageInstance& instance, const Transform& cell,
                     const Transform& before, const Transform& after) noexcept;

} // namespace rocks
