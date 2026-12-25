#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumeMeshSlotMaterial.h>

namespace rocks {

// 메시 목록 풀이가 읽는 정적 메시 그리기 정보다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.6절).
// - lodCount: render LOD 수다.
// - minLod: 최소 LOD다(minLod.defaultValue — 쿠킹 값은 대상 프로파일 값).
// - slots: 모든 LOD 섹션 materialIndex 가운데 가장 큰 번호 + 1 크기다. 섹션이 쓰는 번호만 used다.
//   번호가 메시 슬롯 밖이거나 슬롯 머티리얼이 비면 빈 handle이다.
//
// 사용 예:
//   PlumeMeshRenderInfo info(allocator);
//   auto found = lookup.Find(mesh, info);
//   if (found && found.Value() == PlumeMeshRenderInfoStatus::Found) { use(info.lodCount); }
//
// 수명: slots는 allocator에서 빌린다.
struct PlumeMeshRenderInfo {
    explicit PlumeMeshRenderInfo(Allocator& allocator) noexcept : slots(allocator) {
    }

    int32 lodCount = 0;
    int32 minLod = 0;
    Array<PlumeMeshSlotMaterial> slots;
};

} // namespace rocks
