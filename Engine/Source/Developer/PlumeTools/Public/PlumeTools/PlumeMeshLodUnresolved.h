#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <PlumeTools/PlumeMeshLodField.h>

// LOD 값 채우기가 static int 기록을 찾지 못한 binding 하나다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.2절 PUD234). 부르는 쪽(쿠킹 진단·편집기 메시지)이 알린다.
// - meshIndex: 렌더러 meshes 원소 번호.
// - field: 그 원소의 지금 lodMode가 쓰는 필드.
// - resolvedName: 풀린 binding 이름(Emitter. → 이미터 이름).
// - defaultValue: 대신 쓴 binding 기본값.
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct PlumeMeshLodUnresolved {
    explicit PlumeMeshLodUnresolved(Allocator& allocator) noexcept : resolvedName(allocator) {
    }

    int32 meshIndex = 0;
    PlumeMeshLodField field = PlumeMeshLodField::Level;
    String resolvedName;
    int32 defaultValue = 0;
};

} // namespace rocks
