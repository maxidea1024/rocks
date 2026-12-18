#pragma once

#include <Base/Types.h>

namespace rocks {

// 충돌 질의가 읽을 형상이다(Docs/Design/Terrain 4.6절 6 — UE EHeightfieldSource의 None·Simple·
// Complex, Editor 형상은 Rocks에 없다). Simple인데 단순 형상이 따로 없으면 질의는 값이 없다(UE와
// 같다 — 단순 형상 포인터가 null).
//
// 사용 예:
//   auto z = proxy.GetHeightAtLocation(location, TerrainHeightfieldSource::Simple);
enum class TerrainHeightfieldSource : uint8 {
    // 형상을 읽지 않는다(질의는 늘 값이 없다).
    None,
    // 단순 충돌 형상(simpleCollisionMipLevel — 단순 질의용).
    Simple,
    // 복잡 충돌 형상(collisionMipLevel — 기본).
    Complex,
};

} // namespace rocks
