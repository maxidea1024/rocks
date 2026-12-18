#pragma once

#include <UnrealExchange/ExchangeSkeletalMesh.h>

#include "ExchangeMeshCommon.h"

// 스킨 메시 변환의 천 단계다(Docs/Design/UnrealExchange 20.2절). UnrealExchange 모듈 안
// ExchangeSkeletalMesh::Build만 쓴다.
namespace rocks {

struct ExchangeSkeletalMeshClothReader {
    // settings.MeshClothingAssets를 천 값으로, data.lods[i].clothBindings를 LOD 바인딩으로 옮긴다.
    // LOD를 읽은 뒤 부른다(lodParts_ 수 = 메시 LOD 수). 경고·실패 규칙은
    // ExchangeSkeletalMesh::Build 주석의 천 항목이다.
    static Result<void> Read(exchange_detail::ExchangeMeshContext& context,
                             ExchangeSkeletalMesh& mesh,
                             const ExchangeSkeletalMeshInput& input) noexcept;
};

} // namespace rocks
