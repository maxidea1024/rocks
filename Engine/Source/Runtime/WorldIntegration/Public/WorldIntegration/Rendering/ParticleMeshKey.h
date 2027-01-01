#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetLease;

// 입자 행 자원 묶음의 메시 칸 하나다(정적 메시 LOD — Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.3절, Renderer 23.7절 PUR25).
// - asset·lod: 메시 에셋과 LOD 번호. asset이 null이면 빈 칸이다(Ready, 그릴 메시 없음).
// - lease: World 에셋 매니저가 쥔 그 메시의 lease다. 있으면 렌더 캐시 키 판(version)이
//   lease->Object()가 되어 메시 행과 같은 캐시 항목을 쓰고(같은 LOD를 두 번 올리지 않는다), 다시
//   저장한 메시는 새 lease로 새 항목이 된다(RocksStrata 49.5절). null이면 캐시가 에셋 id로 스스로
//   요청한다(연결이 World의 에셋 매니저를 쓰지 않을 때 — Tryout, 메시 행과 같은 규칙). 캐시가 첫
//   사용 때 lease를 복제해 쥐므로 SetParticleResources를 부르는 동안만 살아 있으면 된다.
//
// 사용 예:
//   ParticleMeshKey key{mesh.asset, 0, leaseOrNull};
//
// 수명: 값 타입이다(lease는 빌린다).
struct ParticleMeshKey {
    AssetId asset;
    uint32 lod = 0;
    const AssetLease* lease = nullptr;
};

} // namespace rocks
