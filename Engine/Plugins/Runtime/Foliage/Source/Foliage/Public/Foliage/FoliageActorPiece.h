#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// Actor 대신 그리는 정적 메시 하나다(Docs/Design/Foliage 9.9절 — UE FFoliageISMActor의
// ISMDefinition). 식생 도구가 Actor 클래스에서 뽑아 FoliageTypeActor::pieces에 적는다. 사람이
// 고치지 않는다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다(참조 필드 쓰기는 Registry가 한다).
ROCKS_STRUCT()
struct FoliageActorPiece {
    ROCKS_GENERATED_BODY()

    explicit FoliageActorPiece(Allocator& allocator) noexcept : transforms(allocator) {
    }

    ROCKS_PROPERTY(DisplayOnly, Category = "Piece") ObjectRef<StaticMesh> mesh;
    // FoliageTypeActor::pieceMaterials에서 이 조각의 것이다. 메시의 재질 칸 순서이고 빈 칸은 메시의
    // 것이다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Piece") uint32 firstMaterial = 0;
    ROCKS_PROPERTY(DisplayOnly, Category = "Piece") uint32 materialCount = 0;
    // Actor의 뿌리에 대한 변환이다. 식생 하나마다 이 수만큼 놓인다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Piece") Array<Transform> transforms;
};

} // namespace rocks
