#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/Common/MeshAssemblyBone.h>
#include <Meta/Annotations.h>

// 조립 메시에 부품을 놓은 자리다(Docs/Design/Polyte 11.2절, UE FNaniteAssemblyNode).
namespace rocks {

// 붙임의 변환이 무엇에 상대적인지다(UE ENaniteAssemblyNodeTransformSpace).
ROCKS_ENUM()
enum class MeshAssemblySpace : uint8 {
    // 메시 공간이다.
    Local,
    // 영향 본의 bind pose다. 영향이 여럿이면 가중치로 섞는다. 스킨 메시에서만 쓴다.
    BoneRelative
};

// 부품 하나를 메시에 놓은 것이다. 같은 부품을 여러 번 놓아도 모양은 한 벌만 저장한다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct MeshAssemblyAttachment {
    ROCKS_GENERATED_BODY()

    explicit MeshAssemblyAttachment(Allocator& allocator) noexcept : bones(allocator) {
    }

    // MeshAssembly::parts의 번호다.
    ROCKS_PROPERTY() int32 part = 0;
    // 부품을 놓는 변환이다(cm). 음수 배율도 된다. 유한하고 배율이 0이 아니어야 한다.
    ROCKS_PROPERTY() Transform transform;
    ROCKS_PROPERTY() MeshAssemblySpace space = MeshAssemblySpace::Local;
    // 따라갈 본이다. 스킨 메시는 하나 이상 있어야 하고 정적 메시는 보지 않는다.
    ROCKS_PROPERTY() Array<MeshAssemblyBone> bones;
};

} // namespace rocks
