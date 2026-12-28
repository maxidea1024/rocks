#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 지형마다 도구가 고칠 edit layer로 고른 것이다(Docs/Design/Terrain 8.11.2절). 저장하지 않는다.
//
// 사용 예:
//   choices.Set(terrain, layer);
//   const Guid layer = choices.Find(terrain);   // 고른 적이 없으면 null GUID
//
// 게임 스레드 전용이다.
class TerrainEditLayerChoices final {
public:
    TerrainEditLayerChoices() noexcept;

    // terrain에서 고른 layer다. 고르지 않았으면 null GUID다.
    Guid Find(const Guid& terrain) const noexcept;
    // terrain에서 layer를 골랐다고 기억한다. null layer는 잊는다. null terrain은 아무 일도 없다.
    // 할당에 실패하면 Warning을 남기고 기억하지 않는다.
    void Set(const Guid& terrain, const Guid& layer) noexcept;

private:
    struct Choice {
        Guid terrain{};
        Guid layer{};
    };

    Array<Choice> choices_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
