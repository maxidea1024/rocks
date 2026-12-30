#pragma once

#include "MeshEditorWindow.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class SkeletalMesh;
class StaticMesh;
struct MeshMaterialSlot;
struct MeshSourceData;
class MeshSource;
template <class S>
class StructRefArray;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 빌린 메시 값이다. 종류에 맞는 포인터 하나만 있고, 방문하는 동안만 유효하다.
struct MeshView {
    StructRefArray<MeshMaterialSlot>* slots = nullptr;
    StaticMesh* staticMesh = nullptr;
    SkeletalMesh* skeletalMesh = nullptr;
};

// 메시 값을 읽거나 고치는 함수다. 바꿨으면 참이다.
using MeshVisitor = Delegate<Result<bool>(const MeshView&)>;

// 메시 편집기가 연 메시 하나를 읽고 고치는 길이다(Docs/Design/MeshEditor 7.3절 MXR7). Details와 LOD
// 임포트가 함께 쓴다. 문서와 편집 명령은 Reset까지 빌린다. 소유 스레드 전용이다.
//
// 사용 예:
//   MeshEditTarget target;
//   target.Set(kind, *document, *commands, mesh);
//   const StringView fields[] = {"sourceLods"};
//   auto edited = target.Edit(fields, "Set Source Import Filename",
//                             MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
//                                 ...
//                                 return Result<bool>::Success(true);
//                             }));
class MeshEditTarget final {
public:
    void Set(MeshEditorKind kind, EditDocument& document, EditCommands& commands,
             ObjectHandle mesh) noexcept;
    void Reset() noexcept;

    bool IsSet() const noexcept {
        return document_ != nullptr;
    }

    ObjectHandle Mesh() const noexcept {
        return mesh_;
    }

    // 문서를 고칠 수 있는지다(읽기 전용이 아니다).
    bool CanEdit() const noexcept;

    // 메시의 LOD 0부터 몇 개를 LOD 설정 에셋이 정하는지다(MeshAnimationAssets 6.9.3절). 메시의 LOD
    // 수보다 클 수 있다. 에셋이 없거나 정적 메시면 0이다. 그 LOD의 값은 고쳐도 에셋의 값으로
    // 돌아가므로 편집을 막는 데 쓴다. 오류: Set 전 NotReady, 메시나 에셋 빌리기의 오류.
    Result<usize> CountLockedLods() const noexcept;

    // 메시를 빌려 visit을 부르고 그 답을 준다(write면 쓰기 Borrow). 오류: Set 전 NotReady, 빌리기의
    // 오류, visit의 오류.
    Result<bool> Visit(bool write, const MeshVisitor& visit) const noexcept;
    // EditFields 한 번이다. fields는 고칠 필드의 도구 이름, apply는 쓰기 Borrow 안에서 불린다.
    // 바꾼 것이 없어도 성공이다. 실패하면 Warning을 남기고 그 오류를 준다 — 이미 쓴 일부는 실행
    // 취소 기록에 남는다. 되돌리려면 바깥 Transaction을 열고 취소한다. 오류: Set 전 NotReady, 필드
    // 수가 MaxFields를 넘음 InvalidArgument, 필드 찾기·명령의 오류.
    Result<void> Edit(Span<const StringView> fields, StringView title,
                      const MeshVisitor& apply) noexcept;
    // 실행 취소 기록 없이 쓰고 패키지를 dirty로만 둔다. 다른 에셋에서 다시 나오는 값을 옮길 때 쓴다
    // — 실행 취소·다시 실행의 통지 안에서도 쓸 수 있고 그 목록을 건드리지 않는다. fields와 apply는
    // Edit와 같다. 로그는 부른 쪽이 남긴다. 오류: Set 전 NotReady, 읽기 전용 문서 PermissionDenied,
    // 필드 수가 MaxFields를 넘음 InvalidArgument, 열린 Transaction이나 편집이 있음 Busy(다음에 다시
    // 한다), 필드 찾기·쓰기의 오류(쓰던 값의 일부는 남는다).
    Result<void> EditUnrecorded(Span<const StringView> fields, const MeshVisitor& apply) noexcept;
    // 메시 패키지에서 원본 data를 out에 연다. 오류: Set 전이거나 에셋 문서가 아님 NotReady, 패키지
    // 읽기의 오류.
    Result<void> LoadSource(const MeshSourceData& data, MeshSource& out) const noexcept;

    // 한 번에 고치는 필드 수의 상한이다(다른 메시의 충돌 복사 — simpleCollision과 충돌 값 넷).
    static constexpr usize MaxFields = 5;

private:
    MeshEditorKind kind_ = MeshEditorKind::Static;
    EditDocument* document_ = nullptr;
    EditCommands* commands_ = nullptr;
    ObjectHandle mesh_{};
    uint64 requests_ = 0;
};

} // namespace rocks::editor
