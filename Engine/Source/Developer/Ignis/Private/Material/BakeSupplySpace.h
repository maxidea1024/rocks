#pragma once

#include <Base/Types.h>

// 공급이 값을 만드는 공간이다(Docs/Design/Ignis 14.9.3절 "공급이 빌리는 자료").
namespace rocks::bake_material {

enum class BakeSupplySpace : uint8 {
    // 재질 공간 캔버스다(UV 0–1 사각형 — BakeSupplyCanvas). 인스턴스 값이 없다.
    Material = 0,
    // 인스턴스 메시다(BakeSupplyMesh·BakeSupplyInstance를 읽는다).
    Instance = 1
};

} // namespace rocks::bake_material
