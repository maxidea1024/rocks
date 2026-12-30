#pragma once

#include <Base/Types.h>

namespace rocks {

// 메시 삼각형(complex 충돌)을 아직 만들지 않는 이유다(PhysicsModule 7.1.29절 PH6d1b). 넣은
// 컴포넌트마다 Warning을 남긴다.
enum class TriangleMeshDeferral : uint8 {
    None = 0,
    // Release 구성 — 실행 중 메시 형상을 만들지 않는다(쿠킹 삼각형이 없을 때 — 7.1.30절 PH6e3b).
    RuntimeCooking = 1,
    // 충돌 LOD bulk가 스트리밍(sidecar)이라 메모리에 없다.
    StreamedLod = 2,
    // 충돌 LOD에 stream이 없다(장치 없는 프로파일 쿠킹 — 전용 서버).
    NoRenderStreams = 3,
    // 렌더 LOD가 없다(에디터 패키지 — 원본에서 쿠킹하는 것은 PH6e).
    NoRenderLods = 4,
    // 렌더 데이터가 손상이다(skinned per-poly 원천 — PhysicsModule 9.9.1절, 손상 Warning은 읽은
    // 쪽이 이미 남겼다).
    CorruptRenderData = 5,
    // LOD에 삼각형이 없다(skinned per-poly 원천 — UE GetPhysicsTriMeshData 거짓, 9.9.1절).
    NoTriangles = 6
};

// 로그용 이름이다(모르는 값은 "Unknown").
ROCKS_WORLDINTEGRATION_API const char*
TriangleMeshDeferralName(TriangleMeshDeferral deferral) noexcept;

} // namespace rocks
