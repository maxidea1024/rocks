#pragma once

#include <Base/Types.h>

namespace rocks {

// 렌더러 상태 하나의 행 자원 묶음이 평평한 작업 목록에서 차지하는 범위다(Docs/Design/Plume/
// 10-Renderers/10.21-Pu7eRenderConnection.ko.md 10.21.3절 — 묶음 번호는 렌더러 상태 번호).
// PlumeCollectRendererMaterialResources가 상태마다 하나 채우고, 장면 표현은 받아들여진 묶음의
// 범위(sentGroups)로 다음 묶음과 견준다.
// - materialBegin·materialCount: 머티리얼 목록 안 시작과 개수(Sprite·Ribbon은 1, Mesh는 원소마다
//   슬롯 전부, Light는 0).
// - textureBegin·textureCount: 텍스처 목록 안 시작과 개수(묶음 안 칸 번호는 시작에서 센다).
// - meshBegin·meshCount: 메시 칸 목록 안 시작과 개수(Mesh만 — 원소마다 LOD 구간, 10.21.5절).
struct PlumeResourceGroupRange {
    uint32 materialBegin = 0;
    uint32 materialCount = 0;
    uint32 textureBegin = 0;
    uint32 textureCount = 0;
    uint32 meshBegin = 0;
    uint32 meshCount = 0;

    friend bool operator==(const PlumeResourceGroupRange& left,
                           const PlumeResourceGroupRange& right) noexcept {
        return left.materialBegin == right.materialBegin &&
               left.materialCount == right.materialCount &&
               left.textureBegin == right.textureBegin && left.textureCount == right.textureCount &&
               left.meshBegin == right.meshBegin && left.meshCount == right.meshCount;
    }
};

} // namespace rocks
