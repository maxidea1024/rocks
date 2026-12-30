#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshAssemblyAttachment.h>
#include <MeshTools/MeshAssemblySlotMerge.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;

// StaticMesh나 SkeletalMesh의 조립 목록(assembly)을 코드로 채운다(Docs/Design/Polyte 11.8절).
// 부르는 즉시 메시를 고친다. 이미 있는 부품과 붙임은 그대로 두고 뒤에 더한다.
//
// 쿠킹은 메시의 virtualGeometry.enabled가 켜져 있어야 붙임을 받는다. 이 값은 부르는 쪽이 켠다.
//
// 사용 예:
//   MeshAssemblyBuilder builder(registry, access, tree);
//   auto branch = builder.AddPart(branchMesh, MeshAssemblySlotMerge::SameMaterial);
//   if (!branch) { return Result<void>::Failure(branch.Error()); }
//   for (const Transform& place : places) {
//       if (auto added = builder.AddAttachment(branch.Value(), place); !added) { return added; }
//   }
//
// 스킨 메시는 붙임마다 따라갈 본을 준다:
//   MeshAssemblyBone bone;
//   bone.name = branchBone;
//   auto added = builder.AddAttachment(branch.Value(), place, MeshAssemblySpace::Local,
//                                      Span<const MeshAssemblyBone>(&bone, 1));
//
// 스레드: registry의 소유 스레드에서만 쓴다. 메시를 빌린 채 부르지 않는다. registry가 이 객체보다
// 오래 살아야 한다.
class ROCKS_MESHTOOLS_API MeshAssemblyBuilder {
public:
    // mesh는 고칠 StaticMesh나 SkeletalMesh다.
    MeshAssemblyBuilder(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle mesh) noexcept
        : registry_(registry), access_(access), mesh_(mesh) {
    }

    // part를 붙일 부품으로 더하고 그 번호를 준다. 같은 메시를 같은 슬롯에 맞춘 부품이 이미 있으면
    // 그 번호다. 맞는 슬롯이 없으면 메시에 슬롯을 더한다. 실패하면 더하던 슬롯이 남을 수 있다.
    //
    // part는 StaticMesh이고, 고치는 메시가 SkeletalMesh면 SkeletalMesh도 된다(그 본은 쓰지 않는다).
    //
    // 오류: part가 비었거나 고치는 메시 자신이거나 정적 메시에 붙이는 스킨 메시임 InvalidArgument,
    // 메시가 아님 TypeMismatch, 그 밖의 객체 접근 오류, 할당 실패. 부품을 거쳐 자신을 담는 순환은
    // 쿠킹이 알린다.
    Result<int32> AddPart(ObjectHandle part, MeshAssemblySlotMerge merge) noexcept;

    // 부품 하나를 transform(메시 공간, cm)에 놓는다. 음수 배율도 된다. 오류: 없는 부품 번호
    // NotFound, 유한하지 않거나 배율이 0이거나 너무 큰 변환과 고치는 메시가 스킨 메시임
    // InvalidArgument, 객체 접근 오류, 할당 실패.
    Result<void> AddAttachment(int32 part, const Transform& transform) noexcept;

    // 스킨 메시에 부품을 놓고 bones를 따라가게 한다. space가 BoneRelative면 transform은 bones의
    // bind pose에 상대적이다. bones는 하나 이상이고 메시에 있는 본이어야 한다. 가중치의 합은 1이
    // 아니어도 된다. 쿠킹은 큰 것부터 8개까지 쓴다. 오류: 위의 것과, 틀린 bones나 고치는 메시가
    // 정적 메시임 InvalidArgument.
    Result<void> AddAttachment(int32 part, const Transform& transform, MeshAssemblySpace space,
                               Span<const MeshAssemblyBone> bones) noexcept;

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    ObjectHandle mesh_{};
};

} // namespace rocks
