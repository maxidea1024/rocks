#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <FoliageTools/Surface/FoliageSurfaceHit.h>

namespace rocks {

// 닿은 면을 보고 할 일이다.
enum class FoliageSurfaceVerdict : uint8 {
    // 이 면에 놓는다.
    Accept,
    // 이 면을 지나 다음 면을 본다.
    Skip,
    // 이 광선으로는 놓지 않는다.
    Stop
};

// 부르는 쪽이 면을 더 가릴 때 쓴다(절차 배치의 막는 볼륨과 볼륨의 안쪽). 가까운 것부터 불린다.
// Visit 안에서 같은 FoliageSurfaceTracer로 찾지 않는다.
class FoliageSurfaceVisitor {
public:
    virtual FoliageSurfaceVerdict Visit(const FoliageSurfaceHit& hit) noexcept = 0;

protected:
    ~FoliageSurfaceVisitor() noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
