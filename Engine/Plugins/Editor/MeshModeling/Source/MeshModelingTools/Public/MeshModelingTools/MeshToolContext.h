#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MeshModelingTools/MeshToolChange.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

class DynamicMesh;
class Text;
class WorkerScheduler;
struct BoneHierarchy;

} // namespace rocks

namespace rocks::editor {

class EditorPreviewViewport;
class MeshToolSession;

// 켜진 도구가 대상과 세션에 닿는 자리다(Docs/Design/MeshModeling 2.2절 — UE
// UInteractiveToolManager의 IToolsContextQueriesAPI·IToolsContextTransactionsAPI).
// MeshTool::Start가 받고 도구가 부서질 때까지 산다. 셸 UI 스레드 전용이다.
class ROCKS_MESHMODELINGTOOLS_API MeshToolContext final {
public:
    explicit MeshToolContext(MeshToolSession& session) noexcept : session_(session) {
    }
    MeshToolContext(const MeshToolContext&) = delete;
    MeshToolContext& operator=(const MeshToolContext&) = delete;

    Allocator& GetAllocator() const noexcept;
    // 편집 중인 메시다. Commit 전까지 바뀌지 않는다.
    const DynamicMesh& Mesh() const noexcept;
    // 편집 중인 메시의 본이다(MeshToolHost::Bones). 없으면 null이다.
    const BoneHierarchy* Bones() const noexcept;
    // 지금 본의 번호다. 바뀌면 MeshTool::OnCurrentBoneChanged가 불린다.
    Optional<uint32> CurrentBone() const noexcept;
    // 창이 없으면 null이다.
    EditorPreviewViewport* Viewport() const noexcept;
    Result<WorkerScheduler*> Workers() const noexcept;

    // 도구의 설정 객체다(MeshToolDesc::settings). 없으면 빈 handle이다.
    ObjectHandle Settings() const noexcept;
    // 설정을 T로 읽는다. 오류: 설정이 없거나 형이 다르면 조회의 오류.
    //
    // 사용 예:
    //   auto borrowed = context_->ReadSettings<SmoothToolSettings>();
    //   auto settings = borrowed ? borrowed.Value().Get() : ...;
    template <class T>
    Result<Borrow<T>> ReadSettings() const noexcept {
        return Objects().template Resolve<T>(Objects().OwnerAccess(), Settings());
    }
    ObjectRegistry& Objects() const noexcept;

    // 이미 한 변경을 되돌리기 목록에 넣는다. 도구가 끝나면 목록에서 빠진다. 실패하면 change는
    // 그대로 남으므로 부른 쪽이 되돌린다. 오류: Start 안이나 끝나는 중이면 NotReady, 기록부가
    // 바쁘면 Busy, 할당 실패.
    Result<void> Record(UniquePtr<MeshToolChange>& change, StringView title) noexcept;

    // 결과를 편집 중인 메시로 넘긴다. Finish(Accept)에서 부르면 수락의 되돌리기 하나에 든다. 그
    // 밖에서는(고치는 대로 결과인 도구) title의 되돌리기 하나가 되고 도구가 끝나도 남는다. 오류:
    // Start 안이나 취소하는 중이면 NotReady, MeshToolHost::Commit의 오류.
    Result<void> Commit(DynamicMesh&& mesh, StringView title) noexcept;

    // 아직 넘기지 않은 결과를 편집 중인 메시 대신 보인다. null이면 편집 중인 메시로 돌아간다.
    // mesh는 다음 호출까지 살아 있어야 하고, 고치면 다시 부른다. 도구가 끝나면 지워진다.
    void ShowPreview(const DynamicMesh* mesh) noexcept;
    // 머티리얼 대신 정점 색(선형)을 보인다. 비면 머티리얼로 돌아간다. 길이는 지금 보이는 메시의
    // VertexIdLimit이므로 ShowPreview 뒤에 부른다. 도구가 끝나면 지워진다. 오류: 길이가 다르면
    // InvalidArgument, 할당 실패.
    //
    // 사용 예:
    //   Array<LinearColor> colors(allocator);   // mesh.VertexIdLimit()개
    //   ...
    //   if (auto shown = context_->ShowVertexColors(colors.View()); !shown) { ... }
    Result<void> ShowVertexColors(Span<const LinearColor> colors) noexcept;
    // 사용자에게 보일 글이다. 도구가 끝나면 지워진다.
    void ShowNotice(const Text& notice) noexcept;
    // 입력과 Tick 밖에서 표시나 NeedsTick, CanAccept가 바뀌었다.
    void RequestUpdate() noexcept;

private:
    MeshToolSession& session_;
};

} // namespace rocks::editor
