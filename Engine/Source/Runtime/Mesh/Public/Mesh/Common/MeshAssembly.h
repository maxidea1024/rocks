#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/Common/MeshAssemblyAttachment.h>
#include <Mesh/Common/MeshAssemblyPart.h>
#include <Meta/Annotations.h>
#include <Object/StructRefArray.h>

// 부품을 여러 번 붙여 만든 메시의 목록이다(Docs/Design/Polyte 11장, UE FNaniteAssemblyData).
namespace rocks {

// 메시에 더 붙이는 부품과 그 자리다. 나무 한 그루를 줄기(메시 자신의 원본)와 가지 몇 가지를 수천
// 번 붙인 것으로 둘 때 쓴다. 비면 보통 메시다. 붙임이 있으면 메시의 virtualGeometry.enabled가
// 참이어야 한다. 쿠킹이 부품의 삼각형을 이 메시에 복사하므로 실행할 때는 부품 메시가 필요 없다.
//
// 코드로 만들 때는 MeshAssemblyBuilder(MeshTools)를 쓴다. 틀린 값(범위 밖 번호, 순환, 크기가 0인
// 변환 등)은 메시를 쿠킹할 때 오류가 된다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다(참조 필드 쓰기는 Registry가 한다).
ROCKS_STRUCT()
struct MeshAssembly {
    ROCKS_GENERATED_BODY()

    explicit MeshAssembly(Allocator& allocator) noexcept
        : parts(allocator), attachments(allocator) {
    }

    ROCKS_PROPERTY() StructRefArray<MeshAssemblyPart> parts;
    // 편 뒤에(부품이 조립 메시면 그 붙임까지) 65,535개까지다.
    ROCKS_PROPERTY() Array<MeshAssemblyAttachment> attachments;

    bool IsEmpty() const noexcept {
        return attachments.IsEmpty();
    }
};

} // namespace rocks
