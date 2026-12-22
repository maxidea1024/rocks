#pragma once

#include <Base/Types.h>

namespace rocks {
class ModuleLoader;
} // namespace rocks

namespace streaming_bench {

// Actor가 actors개인 셀 하나를 되풀이해 읽고 편입하고 내리며 단계마다 걸린 시간을 출력한다.
// Actor마다 SceneComponent가 둘이고 에셋은 없다. 렌더·물리 상태를 만드는 시간은 들지 않는다.
// 실패하면 거짓이다.
bool MeasureCell(rocks::ModuleLoader& modules, rocks::uint32 actors) noexcept;

} // namespace streaming_bench
