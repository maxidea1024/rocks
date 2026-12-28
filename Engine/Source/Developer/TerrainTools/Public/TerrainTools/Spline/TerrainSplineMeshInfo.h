#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Terrain/Splines/TerrainSplineSocket.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 점에 놓는 메시 에셋에서 연결이 읽는 값이다(Docs/Design/Terrain 8.13.3절).
// TerrainSplineMeshSource가 답한다.
struct TerrainSplineMeshInfo {
    // 에셋의 순서다. 이름이 같으면 앞의 것을 쓴다.
    Array<TerrainSplineSocket> sockets{TerrainAllocator()};

    // 이름의 socket이다. 없거나 이름이 비면 null이다.
    const TerrainSplineSocket* FindSocket(Name name) const noexcept {
        for (const TerrainSplineSocket& socket : sockets) {
            if (!name.IsNone() && socket.name == name) {
                return &socket;
            }
        }

        return nullptr;
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
