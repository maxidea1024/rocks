#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 스크립트 brush 클래스의 코드가 바뀌었는지를 알려 주는 곳이다(Docs/Design/Terrain 18.7절).
// Sparks가 있는 쪽이 구현한다. C++ 파생의 코드는 TerrainBrush::CodeVersion이 말하므로 여기서 묻지
// 않아도 된다.
//
// 스레드: World의 게임 스레드에서만 불린다.
class TerrainBrushCodeSource {
public:
    // type의 코드가 그대로인 동안 같고, 결과를 바꿀 수 있는 고침이면 달라지는 값이다. 스크립트
    // 클래스가 아니면 0이다. 오류면 그 brush의 단은 돌지 않는다.
    virtual Result<ContentHash> CodeHash(const TypeId& type) const noexcept = 0;

protected:
    ~TerrainBrushCodeSource() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
