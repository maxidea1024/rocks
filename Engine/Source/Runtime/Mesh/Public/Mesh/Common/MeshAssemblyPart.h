#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

// 조립 메시의 부품이다(Docs/Design/Polyte 11.2절, UE FNaniteAssemblyPart).
namespace rocks {

class SkeletalMesh;
class StaticMesh;

// 붙일 메시 하나와 그 머티리얼 대응이다. 두 메시 가운데 하나만 채운다. 참조 struct라
// StructRefArray의 원소로 둔다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다(참조 필드 쓰기는 Registry가 한다).
ROCKS_STRUCT()
struct MeshAssemblyPart {
    ROCKS_GENERATED_BODY()

    explicit MeshAssemblyPart(Allocator& allocator) noexcept : materialSlots(allocator) {
    }

    ROCKS_PROPERTY() ObjectRef<StaticMesh> staticMesh;
    // 스킨 메시의 부품으로만 쓴다. 부품 자신의 본은 쓰지 않고 붙임의 본을 따라간다.
    ROCKS_PROPERTY() ObjectRef<SkeletalMesh> skeletalMesh;
    // 부품의 슬롯 번호마다의 조립 메시 슬롯 번호다. 비면 같은 번호를 쓴다. 비지 않았으면 부품의
    // 슬롯을 모두 담아야 한다.
    ROCKS_PROPERTY() Array<int32> materialSlots;
};

} // namespace rocks
