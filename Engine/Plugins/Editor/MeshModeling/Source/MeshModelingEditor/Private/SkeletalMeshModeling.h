#pragma once

#include "EditedMeshPreview.h"
#include "SkeletalMeshEditing.h"
#include "SkeletalMeshModelingLink.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorMesh/MeshEditorExtension.h>
#include <MeshModelingTools/MeshToolListener.h>

namespace rocks::ui {

class MessageDialog;
enum class AppReturnType : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class InspectorClassLayouts;
class InspectorValueEditors;
class MeshEditorHost;
class MeshModelingPreferences;
class MeshModelingWindows;
class MeshModelingWorkers;
class MeshToolbox;
class MeshToolOverlay;
class MeshToolRegistry;

// 확장이 모듈에서 빌리는 것들이다. 모두 확장보다 오래 산다.
struct SkeletalMeshModelingServices {
    MeshToolRegistry* tools = nullptr;
    MeshModelingWorkers* workers = nullptr;
    MeshModelingPreferences* preferences = nullptr;
    MeshModelingWindows* windows = nullptr;
    // 도구 설정을 보이는 Inspector의 것이다.
    const InspectorValueEditors* editors = nullptr;
    const InspectorClassLayouts* layouts = nullptr;
};

// 스킨 메시 편집기 창 하나에 메시 도구를 붙이는 확장이다(Docs/Design/MeshModeling 4장). 편집 사본,
// 사본을 그리는 미리보기, Toolbox 탭, viewport의 수락 단추를 갖는다. 화면의 단추는 모두 여기 함수를
// 부른다. 실패는 Warning으로 남긴다. 셸 UI 스레드 전용이다.
//
// 사용 예:
//   auto made = SkeletalMeshModeling::Make(allocator, host, services);   // 확장의 make
class SkeletalMeshModeling final : public MeshEditorExtension, private MeshToolListener {
public:
    // 오류: services가 빔 InvalidArgument, 요소 만들기와 세션을 여는 오류, 할당 실패.
    static Result<UniquePtr<MeshEditorExtension>>
    Make(Allocator& allocator, MeshEditorHost& host,
         const SkeletalMeshModelingServices& services) noexcept;

    SkeletalMeshModeling(Allocator& allocator, MeshEditorHost& host,
                         const SkeletalMeshModelingServices& services) noexcept;
    ~SkeletalMeshModeling() noexcept override;

    SkeletalMeshModeling(const SkeletalMeshModeling&) = delete;
    SkeletalMeshModeling& operator=(const SkeletalMeshModeling&) = delete;

    MeshEditorHost& Host() noexcept {
        return host_;
    }
    SkeletalMeshEditing& Editing() noexcept {
        return editing_;
    }
    const SkeletalMeshEditing& Editing() const noexcept {
        return editing_;
    }
    const EditedMeshPreview& Preview() const noexcept {
        return preview_;
    }
    MeshToolbox* Toolbox() const noexcept {
        return toolbox_.Get();
    }
    MeshToolOverlay* Overlay() const noexcept {
        return overlay_.Get();
    }

    // --- 화면의 단추 ---

    // 도구를 쓸 수 있는 메시인가다.
    bool CanToggleTools() const noexcept;
    bool AreToolsOn() const noexcept;
    // 도구를 켜거나 끄고 사용자 설정에 남긴다. 끌 때 적용하지 않은 변경이 있으면 묻는다.
    void SetToolsOn(bool on) noexcept;

    // 끄기 전 물음의 답이다: Yes면 적용하고, No면 버리고 끈다. 그 밖은 켠 채 둔다.
    void TakeAnswer(ui::AppReturnType answer) noexcept;

    bool CanStartTool(StringView id) const noexcept;
    void StartTool(StringView id) noexcept;
    // 켜진 도구를 수락하거나 완료한다. applies가 참이면 에셋에도 적용하고, 다음 수락의 기본이 된다.
    void AcceptTool(bool applies) noexcept;
    void CancelTool() noexcept;

    // 적용하지 않은 변경을 적용하거나 버릴 수 있는가다(도구가 켜져 있으면 거짓이다).
    bool CanApply() const noexcept;
    void ApplyChanges() noexcept;
    void DiscardChanges() noexcept;

    // Toolbox에서 고른 묶음이다.
    StringView Group() const noexcept {
        return group_.View();
    }
    void SelectGroup(StringView group) noexcept;

    // --- MeshEditorExtension ---
    Result<void> RegisterTabs(ui::DockManager& docks) noexcept override;
    EditorPreviewViewportTool* ViewportTool() noexcept override;
    void Tick(double seconds) noexcept override;
    bool NeedsTick() const noexcept override;
    bool IsToolActive() const noexcept override;
    Result<void> BeforeMeshEdit() noexcept override;
    Result<void> BeforeSave() noexcept override;
    void AfterSave() noexcept override;
    bool HasUnapplied() const noexcept override;
    Result<void> ApplyBeforeClose() noexcept override;
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept override;

private:
    Result<void> Start() noexcept;
    Result<void> MakeElements() noexcept;
    Result<void> AskBeforeTurningOff() noexcept;
    Result<void> TurnOff() noexcept;
    void KeepToolsOn(bool on) noexcept;
    void RefreshElements() noexcept;
    // 실패하면 Warning을 남긴다.
    void Report(StringView action, const Result<void>& result) const noexcept;

    void OnToolStarted(MeshToolSession& session) noexcept override;
    void OnToolEnded(MeshToolSession& session, StringView id, MeshToolEnd end) noexcept override;
    void OnToolSettingsChanged(MeshToolSession& session) noexcept override;
    void OnToolListChanged(MeshToolSession& session) noexcept override;

    Allocator& allocator_;
    MeshEditorHost& host_;
    SkeletalMeshModelingServices services_;
    SharedPtr<SkeletalMeshModelingLink> link_{};
    String group_;
    // 저장하는 동안 끝낸 도구다. 저장이 끝나면 다시 켠다.
    String resumed_;
    SkeletalMeshEditing editing_;
    // editing_보다 먼저 부서진다.
    EditedMeshPreview preview_;
    SharedPtr<MeshToolbox> toolbox_{};
    SharedPtr<MeshToolOverlay> overlay_{};
    SharedPtr<ui::MessageDialog> question_{};
    bool isListening_ = false;
};

} // namespace rocks::editor
