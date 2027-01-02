#pragma once

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/TransactionToken.h>
#include <EditorViewport/EditorPreviewViewportTool.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/MeshToolEnd.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <Object/EditObjects.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks::editor {

class MeshTool;
class MeshToolHost;
class MeshToolListener;

namespace detail {

class MeshToolStep;

} // namespace detail

// 메시 도구를 켜고 끝내는 세션이다(Docs/Design/MeshModeling 2장 — UE UInteractiveToolManager와
// UEditorInteractiveToolsContext). 창이 하나를 갖는다. 한 번에 도구 하나만 켜진다. 창은 이것을
// 미리보기 viewport의 도구로 걸고, NeedsTick이 참인 동안 프레임마다 Tick을 부른다.
//
// 도구가 켜진 동안의 변경은 기록부에 들어가 되돌릴 수 있고, 도구가 끝나면 빠진다. 수락은 되돌리기
// 하나로 남는다.
//
// 도구의 함수나 알림 안, 기록부가 바쁜 동안 부른 Start와 End는 미뤄졌다가 그것이 끝난 뒤나 다음
// Tick에 한다. 마지막 요청 하나만 남는다. 미룬 요청은 성공으로 돌려주고, 그때의 실패는 Warning이다.
//
// 사용 예:
//   MeshToolSession session(allocator, registry, host);
//   if (auto opened = session.Open(); !opened) { return opened; }
//   (void)session.Start("Smooth");
//   ...
//   (void)session.AcceptOrComplete();   // Accept 단추, Enter
//   ...창을 닫을 때(기록부가 쉴 때)...
//   if (auto closed = session.Close(); !closed) { /* 닫기를 미룬다 */ }
//
// 수명: registry와 host보다 먼저 부순다. 셸 UI 스레드 전용이다.
class ROCKS_MESHMODELINGTOOLS_API MeshToolSession final : public EditorPreviewViewportTool,
                                                          private EditObserver {
public:
    MeshToolSession(Allocator& allocator, MeshToolRegistry& registry, MeshToolHost& host) noexcept;
    // 켜진 도구를 취소한다. 기록부가 바빠 단계를 떼지 못하면 Fatal이다(먼저 Close를 부른다).
    ~MeshToolSession() noexcept override;

    MeshToolSession(const MeshToolSession&) = delete;
    MeshToolSession& operator=(const MeshToolSession&) = delete;

    // 등록부와 편집 관찰자 목록에 건다. 오류: 두 번째 호출 AlreadyExists, 할당 실패.
    Result<void> Open() noexcept;
    // 켜진 도구를 취소하고 Open이 건 것을 푼다. 도구의 결과를 남기려면 먼저 EndIfAble을 부른다.
    // 오류: 도구의 함수 안이거나 기록부가 바쁘면 Busy(도구가 남는다).
    Result<void> Close() noexcept;

    const MeshToolRegistry& Registry() const noexcept {
        return registry_;
    }

    // 도구를 켤 수 있는가다(단추의 켜짐).
    bool CanStart(StringView id) const noexcept;
    // id 도구를 켠다. 켜진 도구가 있으면 EndIfAble(false)로 먼저 끝낸다. 그것이 실패하면 앞
    // 도구가 남고 그 오류다. 오류: 모르는 id NotFound, 켤 수 없으면 NotReady, 만들기와
    // MeshTool::Start의 오류.
    Result<void> Start(StringView id) noexcept;

    // 켜진 도구를 end로 끝낸다. 없으면 아무 일도 없다. applies가 참이면 결과를 에셋에도 적용한다
    // (수락과 같은 되돌리기 하나에 든다). 적용이 실패해도 도구는 끝나고 결과는 편집 중인 메시에
    // 남는다. 오류: 도구에 맞지 않는 end(HasAccept) InvalidArgument, 수락할 수 없으면 NotReady,
    // MeshTool::Finish의 오류. 실패하면 도구는 켜진 채다.
    Result<void> End(MeshToolEnd end, bool applies = false) noexcept;
    // 수락할 수 있으면 수락, 아니면 취소, 고치는 대로 결과인 도구면 완료한다.
    Result<void> EndIfAble(bool applies) noexcept;
    // Accept·Complete 단추와 Enter, Cancel·Complete 단추와 Esc다. 앞의 것은 AppliesOnAccept를
    // 따른다.
    Result<void> AcceptOrComplete() noexcept;
    Result<void> CancelOrComplete() noexcept;

    // 수락할 때 에셋에도 적용하는가다(MMD6 — 기본 참).
    bool AppliesOnAccept() const noexcept {
        return appliesOnAccept_;
    }
    void SetAppliesOnAccept(bool applies) noexcept {
        appliesOnAccept_ = applies;
    }

    // 켜진 도구다. 없으면 null이다. 끝나는 중인 도구도 준다.
    const MeshTool* Active() const noexcept;
    bool IsActive() const noexcept {
        return active_ != nullptr;
    }
    // 켜진 도구의 id다. 없으면 비었다. 도구가 끝날 때까지 유효하다.
    StringView ActiveId() const noexcept;
    // 켜진 도구가 입력을 받는가다. 끝나는 중이거나 취소를 기다리면 거짓이다.
    bool AcceptsInput() const noexcept;
    bool HasAccept() const noexcept;
    bool CanAccept() const noexcept;
    // 켜진 도구의 설정 객체다(Inspector에 보인다). 없으면 빈 handle이다.
    ObjectHandle Settings() const noexcept;

    // 지금 본이 바뀌었다. 창이 부른다. 도구를 바로 부를 수 없으면(도구의 함수 안이거나 시작이
    // 되돌려짐) 부를 수 있게 된 뒤의 Tick에서 한 번 알린다.
    void NoteCurrentBone() noexcept;

    // 관찰자를 더한다. 알림은 더한 순서대로다. 오류: 이미 더한 것 AlreadyExists, 할당 실패.
    Result<void> AddListener(MeshToolListener& listener) noexcept;
    void RemoveListener(MeshToolListener& listener) noexcept;

    // 참인 동안 Tick을 부른다.
    bool NeedsTick() const noexcept;
    // 미룬 일을 하고 도구의 Tick을 부른다. seconds는 앞 프레임부터 지난 시간이다.
    void Tick(double seconds) noexcept;

    Result<void> DrawElements(const render::ViewDesc& view,
                              SceneViewElements& out) noexcept override;
    // 켜진 도구를 따른다(MeshTool::BlocksPicking). 도구가 끝나는 중이면 참이다.
    bool BlocksPicking() const noexcept override;
    Optional<Box<double>> FocusBounds() const noexcept override;
    bool OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    bool OnKey(const EditorViewportKey& key) noexcept override;
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnOtherButtonDown(EditorViewportButton button) noexcept override;
    bool OnWheel(const EditorViewportPointer& pointer, float notches) noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    void OnClick(const EditorViewportClick& click) noexcept override;
    void OnMarquee(const EditorViewportMarquee& marquee) noexcept override;
    void OnViewFocusLost() noexcept override;
    Optional<input::MouseCursor>
    Cursor(const EditorViewportPointer& pointer) const noexcept override;

private:
    friend class MeshToolContext;
    friend class MeshToolRegistry;
    friend class detail::MeshToolStep;

    enum class RequestKind : uint8 {
        None,
        Start,
        End,
        EndIfAble
    };

    struct Request {
        explicit Request(Allocator& allocator) noexcept : id(allocator) {
        }

        RequestKind kind = RequestKind::None;
        String id;
        MeshToolEnd end = MeshToolEnd::Cancel;
        bool applies = false;
    };

    // 켜진 도구 하나다.
    struct ActiveTool {
        ActiveTool(Allocator& allocator, MeshToolSession& session) noexcept
            : id(allocator), context(session) {
        }

        // 코드 lease다. 맨 먼저 선언해 도구가 부서진 뒤에 놓는다.
        ModuleLease lease{};
        String id;
        uint64 handle = 0;
        RootRef<Object> settings{};
        MeshToolContext context;
        UniquePtr<MeshTool> tool{};
    };

    // 도구나 관찰자를 부르는 동안이다. 이 동안의 Start와 End는 미룬다.
    class Call {
    public:
        explicit Call(MeshToolSession& session) noexcept : session_(session) {
            ++session_.callDepth_;
        }
        ~Call() noexcept {
            --session_.callDepth_;
        }
        Call(const Call&) = delete;
        Call& operator=(const Call&) = delete;

    private:
        MeshToolSession& session_;
    };

    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;
    void NoteSettingsEdit(Span<const ObjectHandle> objects) noexcept;

    // 지금 켜거나 끝낼 수 없는가다.
    bool MustDefer() const noexcept;
    Result<void> Defer(RequestKind kind, StringView id, MeshToolEnd end, bool applies) noexcept;
    void RunRequest() noexcept;

    Result<void> StartNow(StringView id) noexcept;
    Result<void> EndIfAbleNow(bool applies) noexcept;
    Result<void> EndNow(MeshToolEnd end, bool applies) noexcept;
    Result<void> FinishKeeping(MeshToolEnd end, bool applies) noexcept;
    // 단계를 떼고 도구를 부순다. 기록부가 바쁘면 남겨 두고 다음 Tick에 다시 한다.
    void TryRelease() noexcept;
    void LosePress() noexcept;
    // 알리지 못한 지금 본의 바뀜을 알린다.
    void SendCurrentBone() noexcept;
    // 도구가 보이던 미리보기, 색, 글을 거둔다.
    void ClearShown() noexcept;
    // 등록부가 부른다.
    void OnToolUnregistered(uint64 handle) noexcept;
    void OnToolListChanged() noexcept;

    Result<void> MakeSettings(const MeshToolRegistry::Entry& entry, ActiveTool& active) noexcept;
    Result<RootRef<Object>> RestoreSettings(TypeId type, Span<const uint8> bytes,
                                            StringView name) noexcept;
    void DropSettings(ActiveTool& active) noexcept;
    void KeepSettings() noexcept;
    // 도구의 누름과 제스처, 세부 창이 하던 편집을 끝낸다(도구의 함수 안이면 아무 일도 없다).
    void SettleEdits(bool keeps) noexcept;

    Result<void> RecordStep(UniquePtr<MeshToolChange>& change, StringView title) noexcept;
    Result<void> CommitMesh(DynamicMesh&& mesh, StringView title) noexcept;
    Result<void> BeginGesture(StringView title) noexcept;
    void EndGesture() noexcept;
    // 도구에 알린 뒤 제스처를 닫는다.
    void LoseGesture() noexcept;
    Result<void> EditSetting(StringView field, const FieldValue& value, StringView title) noexcept;
    // 시작 단계가 되돌려졌거나 돌아왔다.
    void SetStartUndone(bool undone) noexcept;

    template <class Send>
    void Notify(Send&& send) noexcept;

    Allocator& allocator_;
    MeshToolRegistry& registry_;
    MeshToolHost& host_;
    Array<MeshToolListener*> listeners_;
    UniquePtr<ActiveTool> active_{};
    Request request_;
    // 수락이 연 Transaction이다. Commit이 처음 불릴 때 연다.
    TransactionToken accepting_{};
    // 이어지는 누름이 연 Transaction이다(BeginGesture).
    TransactionToken gesture_{};
    uint32 callDepth_ = 0;
    uint32 notifying_ = 0;
    MeshToolEnd leavingBy_ = MeshToolEnd::Cancel;
    bool open_ = false;
    bool appliesOnAccept_ = true;
    bool starting_ = false;
    bool finishing_ = false;
    // Finish가 끝났고 단계 떼기가 남았다.
    bool leaving_ = false;
    bool startUndone_ = false;
    bool pressed_ = false;
    // 지금 본이 바뀐 것을 도구에 아직 알리지 않았다.
    bool hasNewBone_ = false;
    // 도구가 설정을 고치는 중이다. 그 도구에는 알리지 않는다.
    bool editsSetting_ = false;
};

} // namespace rocks::editor
