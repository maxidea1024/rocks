#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 입자 행 자원 묶음 메시 칸 하나의 비교 키다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.5절). WorldIntegration ParticleMeshKey는 lease를 빌려
// 부르는 동안만 유효하므로, 장면 표현은 받아들여진 묶음을 이 값으로 적어 다음 묶음과 견준다.
// - asset·lod: 메시 에셋과 LOD 번호(asset null은 빈 칸).
// - version: lease의 객체(AssetLease::Object — 빈 lease면 null). 다시 저장한 메시는 새 객체라
//   키가 바뀐다(렌더 캐시 키 판과 같은 값).
//
// 수명: 값 타입이다.
struct PlumeSentMeshKey {
    AssetId asset;
    uint32 lod = 0;
    ObjectHandle version{};

    friend bool operator==(const PlumeSentMeshKey& left, const PlumeSentMeshKey& right) noexcept {
        return left.asset == right.asset && left.lod == right.lod && left.version == right.version;
    }
};

} // namespace rocks
