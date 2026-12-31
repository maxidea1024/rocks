#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러 상태 하나의 행 자원 묶음이 평평한 작업 목록에서 차지하는 범위다(Docs/Design/Plume/
// 10-Renderers/10.21-Pu7eRenderConnection.ko.md 10.21.3절 — 묶음 번호는 렌더러 상태 번호).
// PlumeCollectRendererMaterialResources가 상태마다 하나 채우고, 장면 표현은 받아들여진 묶음의
// 범위(sentGroups)로 다음 묶음과 견준다. Mesh 칸 범위는 PU7e4가 더한다.
// - materialBegin·materialCount: 머티리얼 목록 안 시작과 개수(Sprite는 1, 다른 종류는 아직 0).
// - textureBegin·textureCount: 텍스처 목록 안 시작과 개수(묶음 안 칸 번호는 시작에서 센다).
struct PlumeResourceGroupRange {
    uint32 materialBegin = 0;
    uint32 materialCount = 0;
    uint32 textureBegin = 0;
    uint32 textureCount = 0;

    friend bool operator==(const PlumeResourceGroupRange& left,
                           const PlumeResourceGroupRange& right) noexcept {
        return left.materialBegin == right.materialBegin &&
               left.materialCount == right.materialCount &&
               left.textureBegin == right.textureBegin && left.textureCount == right.textureCount;
    }
};

} // namespace rocks
