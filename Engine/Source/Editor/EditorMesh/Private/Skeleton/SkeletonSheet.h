#pragma once

#include "SkeletonRetargeting.h"

#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <SkeletonView/SkeletonBlendProfiles.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks {

class EditorPackageSet;
struct BoneHierarchy;

} // namespace rocks

namespace rocks::editor {

class EditDocument;

// 두 에셋 가운데 하나의 소켓이다. object가 null이면 그 에셋이 없다(스켈레톤이 없는 메시).
struct SkeletonSocketSide {
    explicit SkeletonSocketSide(Allocator& allocator) noexcept : sockets(allocator) {
    }

    ObjectHandle object{};
    Array<BoneSocket> sockets;
    // Write가 쓸 에셋이다. sockets를 고친 쪽이 참으로 둔다.
    bool changed = false;
};

// 메시와 스켈레톤의 소켓, 스켈레톤의 가상 본·retargeting 방식·블렌드 프로필을 함께 고치는 작업
// 사본이다(Docs/Design/MeshEditor 17.7·17.9절). 사본에서 다 고친 뒤 한 번에 쓰므로, 도중에 실패해도
// 두 에셋은 그대로다. 소유 스레드 전용이다.
//
// 사용 예:
//   SkeletonSheet sheet(allocator);
//   ROCKS_RETURN_IF_ERROR(sheet.Read(document, mesh));
//   ROCKS_RETURN_IF_ERROR(sheet.Add(SkeletonItemKind::MeshSocket, socket));
//   ROCKS_RETURN_IF_ERROR(sheet.Write(document, packages, "Create Mesh Socket"));
class SkeletonSheet final {
public:
    explicit SkeletonSheet(Allocator& allocator) noexcept
        : skeleton_(allocator), mesh_(allocator), virtualBones_(allocator), retargeting_(allocator),
          blendProfiles_(allocator) {
    }

    SkeletonSheet(const SkeletonSheet&) = delete;
    SkeletonSheet& operator=(const SkeletonSheet&) = delete;

    // mesh와 그 스켈레톤을 읽는다(앞 내용은 버린다). 오류: 에셋 읽기의 오류, 할당 실패.
    Result<void> Read(EditDocument& document, ObjectHandle mesh) noexcept;

    // 소켓 종류의 에셋이다. kind는 SkeletonSocket이나 MeshSocket이다.
    SkeletonSocketSide& Side(SkeletonItemKind kind) noexcept {
        return kind == SkeletonItemKind::SkeletonSocket ? skeleton_ : mesh_;
    }

    // ref가 가리키는 소켓이다(없으면 null). 다음 더하기·빼기까지 유효하다.
    BoneSocket* Find(const SkeletonItemRef& ref) noexcept;
    // 두 에셋 어느 쪽이든 name을 쓰는 소켓이 있는지다.
    bool IsNameUsed(Name name) const noexcept;
    usize Count() const noexcept {
        return skeleton_.sockets.Size() + mesh_.sockets.Size();
    }

    // kind의 에셋 끝에 더한다. 오류: 그 에셋이 없음 NotFound, 할당 실패.
    Result<void> Add(SkeletonItemKind kind, const BoneSocket& socket) noexcept;
    // 없는 소켓이면 거짓이다.
    bool Remove(const SkeletonItemRef& ref) noexcept;

    // ---- 가상 본 ----

    Span<const VirtualBone> VirtualBones() const noexcept {
        return virtualBones_.View();
    }

    // 끝에 더한다. 오류: 스켈레톤이 없음 NotFound, 할당 실패.
    Result<void> AddVirtualBone(const VirtualBone& bone) noexcept;
    // from을 쓰던 가상 본과 두 에셋의 소켓이 to를 쓴다. 메시의 소켓이 바뀌면 메시도 쓴다.
    void RenameVirtualBone(Name from, Name to) noexcept;
    // 뺀 것에 붙어 있던 두 에셋의 소켓은 뺀 것의 타깃 본에 붙는다. 없는 가상 본이면 거짓이다.
    bool RemoveVirtualBone(Name name) noexcept;

    // 스켈레톤의 본마다의 translation retargeting 방식이다. 스켈레톤이 없으면 비어 있다.
    SkeletonRetargeting& Retargeting() noexcept {
        return retargeting_;
    }

    // 스켈레톤의 블렌드 프로필이다. 스켈레톤이 없으면 비어 있다.
    SkeletonBlendProfiles& BlendProfiles() noexcept {
        return blendProfiles_;
    }

    // Write가 kind 항목을 가진 에셋을 쓸 것인지다.
    bool IsChanged(SkeletonItemKind kind) const noexcept {
        return kind == SkeletonItemKind::MeshSocket
                   ? mesh_.changed
                   : skeleton_.changed || virtualBonesChanged_ || retargeting_.IsChanged() ||
                         blendProfiles_.IsChanged();
    }

    // 바뀐 에셋을 실행 취소 기록 title 하나로 쓴다. 바뀐 것이 없으면 아무것도 하지 않는다.
    // 오류: EditRecorded의 오류(두 에셋은 그대로다).
    Result<void> Write(EditDocument& document, EditorPackageSet& packages,
                       StringView title) noexcept;

private:
    // from에 붙은 두 에셋의 소켓을 to에 붙인다.
    void MoveSockets(Name from, Name to) noexcept;
    Result<void> StoreAssets(EditDocument& document) noexcept;
    Result<void> StoreSkeleton(Skeleton& value) noexcept;

    SkeletonSocketSide skeleton_;
    SkeletonSocketSide mesh_;
    Array<VirtualBone> virtualBones_;
    bool virtualBonesChanged_ = false;
    SkeletonRetargeting retargeting_;
    SkeletonBlendProfiles blendProfiles_;
};

// 기준 자세에서 본이나 가상 본 name의 component 공간 자리다. 가상 본은 타깃 본의 자리다(UE와 같다).
// 없는 본이면 빈 값이다.
Optional<Transform3d> FindReferencePlace(const BoneHierarchy& bones,
                                         Span<const VirtualBone> virtualBones, Name name) noexcept;

// kind의 에셋의 기준 자세에서, socket을 본 parent에 붙여도 제자리에 있게 상대 변환을 바꾼다. 부모
// 이름은 바꾸지 않는다. 두 본 가운데 하나가 에셋에 없으면 Warning을 남기고 그대로 둔다(UE
// SetSocketParent도 그대로 둔다).
// 오류: 에셋 읽기의 오류.
Result<void> KeepSocketPlace(EditDocument& document, ObjectHandle mesh, SkeletonItemKind kind,
                             Name parent, BoneSocket& socket) noexcept;

} // namespace rocks::editor
