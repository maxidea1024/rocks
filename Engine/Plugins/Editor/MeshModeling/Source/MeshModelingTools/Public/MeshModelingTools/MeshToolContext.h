#pragma once

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MeshModelingTools/MeshToolChange.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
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

    // 누름이 이어지는 동안의 변경을 title의 되돌리기 하나로 묶기 시작한다(붓의 한 획, 누르고 있는
    // 키). EndGesture까지 Record와 EditSetting이 여기에 들고, 되돌리기와 다른 명령은 Busy다. 누름을
    // 잃거나 viewport가 초점을 잃거나 도구가 끝날 때는 세션이 닫는다. 오류: Start 안이나 끝나는
    // 중이면 NotReady, 이미 열렸거나 기록부가 바쁘면 Busy, 할당 실패.
    //
    // 사용 예:
    //   bool OnPress(...) { return context_->BeginGesture("Paint Skin Weights").IsOk(); }
    //   void OnRelease(...) { (void)context_->Record(change, "Paint Skin Weights");
    //                         context_->EndGesture(); }
    Result<void> BeginGesture(StringView title) noexcept;
    // 제스처를 닫는다. 남은 변경이 없으면 되돌리기 목록에 아무것도 남지 않는다. 열리지 않았으면 할
    // 일이 없다.
    void EndGesture() noexcept;
    bool HasGesture() const noexcept;

    // 설정 객체의 실수 필드 하나를 사용자가 고친 것처럼 바꾼다. field는 경로다("brush.radius").
    // 제스처 밖이면 title의 되돌리기 하나다. MeshTool::OnSettingsChanged는 불리지 않는다. 오류:
    // 설정이 없거나 Start 안이면 NotReady, 경로와 쓰기의 오류(EditField).
    Result<void> EditSetting(StringView field, float value, StringView title) noexcept;
    // 설정 객체의 열거 필드 하나를 바꾼다. 규칙과 오류는 위와 같다.
    //
    // 사용 예:
    //   (void)context_->EditSetting("element", EditSkinWeightsElement::Edges, "Selection");
    template <class Enum>
        requires IsEnumV<Enum>
    Result<void> EditSetting(StringView field, Enum value, StringView title) noexcept {
        return EditEnumSetting(field, TypeIdOf<Enum>(), static_cast<int64>(value), title);
    }

    // 창에서 고른 본의 번호를 bones에 채운다(MeshToolHost::ReadSelectedBones).
    Result<void> ReadSelectedBones(Array<uint32>& bones) const noexcept;
    // 지금 본을 bone으로 바꾼다(MeshToolHost::SelectBone). 바뀌면 OnCurrentBoneChanged가 나중에
    // 불린다.
    void SelectBone(uint32 bone) noexcept;
    // 시스템 클립보드의 글이다(MeshToolHost). 오류: 클립보드가 없으면 NotReady, 할당 실패.
    Result<void> ReadClipboardText(String& text) const noexcept;
    Result<void> WriteClipboardText(StringView text) noexcept;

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
    // 보이는 메시에서 가중치만 바뀐 정점을 알린다(MeshToolHost::NoteShownWeights).
    Result<void> NoteShownWeights(Span<const uint32> vertices) noexcept;
    // 보이는 색의 일부만 바꾼다(MeshToolHost::UpdateVertexColors).
    Result<void> UpdateVertexColors(Span<const uint32> vertices,
                                    Span<const LinearColor> colors) noexcept;
    // 화면에 그린 정점의 자리다(MeshToolHost::ReadShownPositions).
    //
    // 사용 예(Tick에서 붓의 면을 따라잡는다):
    //   auto read = context_->ReadShownPositions(revision_, positions_, moved_);
    //   if (read && read.Value() != revision_) {
    //       surface_.Move(moved_.View(), positions_.View());
    //       revision_ = read.Value();
    //   }
    Result<uint64> ReadShownPositions(uint64 revision, Array<Vec3d>& positions,
                                      Array<uint32>& moved) const noexcept;
    // 키를 도구가 받도록 viewport로 초점을 옮긴다(MeshToolHost::FocusViewport).
    void FocusViewport() noexcept;
    // 사용자에게 보일 글이다. 도구가 끝나면 지워진다.
    void ShowNotice(const Text& notice) noexcept;
    // 끄는 값을 누른 자리 옆에 보이는 글이다(MeshToolHost::ShowPointerText). 도구가 끝나면
    // 지워진다.
    void ShowPointerText(const Text& text, const Vec2d& pixel) noexcept;
    // 입력과 Tick 밖에서 표시나 NeedsTick, CanAccept가 바뀌었다.
    void RequestUpdate() noexcept;

private:
    Result<void> EditEnumSetting(StringView field, TypeId type, int64 value,
                                 StringView title) noexcept;

    MeshToolSession& session_;
};

} // namespace rocks::editor
