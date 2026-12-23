#pragma once

#include "BakeSupplyInstance.h"
#include "BakeSupplyMesh.h"
#include "BakeSupplyPlace.h"
#include "BakeSupplySpace.h"
#include "BakeSupplyView.h"

// 공급이 값을 만들 때 읽는 자료 묶음이다(Docs/Design/Ignis 14.9.3절). place만 묶음마다 바뀐다.
namespace rocks::bake_material {

struct BakeSupplyState {
    BakeSupplySpace space = BakeSupplySpace::Material;
    // 인스턴스 공간에서만 null이 아니다.
    const BakeSupplyMesh* mesh = nullptr;
    const BakeSupplyInstance* instance = nullptr;
    const BakeSupplyView* view = nullptr;
    BakeSupplyPlace place;
};

} // namespace rocks::bake_material
