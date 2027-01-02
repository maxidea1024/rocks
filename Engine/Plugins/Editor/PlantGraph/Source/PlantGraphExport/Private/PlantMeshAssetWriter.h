#pragma once

#include "PlantExportContext.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraph/PlantExportRecord.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>

// 내보낼 나무를 메시 에셋에 쓴다(Docs/Design/Foliage 19.4–19.6절).
namespace rocks::plant {

struct PlantMeshWrite {
    const PlantExportSettings& settings;
    const PlantExportDraft& draft;
    // 경고에 적을 메시의 경로다.
    StringView path{};
    // 이 메시를 마지막으로 만든 기록이다. 없으면 null이다.
    const PlantExportRecord* record = nullptr;
    // PlantFoliage::meshes의 차례다. 부품으로 쓰지 않는 것은 null이어도 된다.
    Span<const ObjectHandle> leafMeshes{};
    // 정적 메시면 둘 다 null이다.
    AssetId skeleton{};
    // 충돌을 만들지 않으면 null이다.
    ObjectHandle physics{};
    // 메시에 있던 충돌을 draft의 것으로 바꾼다. 거짓이면 사람이 고친 것이라 그대로 둔다.
    bool replacesCollision = true;
};

// 메시에 있는 충돌이 마지막으로 내보낸 그대로인지 본다. 기록이 없으면 충돌이 없을 때만 그대로다.
//
// physics: 내보내기가 쓸 물리 에셋이다. 정적 메시면 보지 않는다. 메시가 다른 것을 가리키면 사람이
// 바꾼 것이다.
//
// 오류: 메시나 물리 에셋을 읽을 수 없음.
Result<bool> IsPlantCollisionUntouched(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle mesh, ObjectHandle physics,
                                       const PlantExportRecord* record) noexcept;

// mesh는 context의 주 출력이다. 저장하지 않는다.
//
// 오류: 임포트 서비스의 것(context.Failure()에 까닭), 할당 실패. 실패하면 메시는 일부만 바뀌었을 수
// 있다.
Result<void> WritePlantMesh(PlantExportContext& context, EditorPackageSet& packages,
                            ObjectHandle mesh, const PlantMeshWrite& write) noexcept;

} // namespace rocks::plant
