#pragma once

#include <Core/Result.h>

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class EditorPreviewViewportTool;
struct PanelSelfCheckContext;

// 스킨 메시 편집기 창 하나에 붙는 확장이다(Docs/Design/MeshModeling 4.1절). 창이 열릴 때 만들고,
// 창이 문서를 놓을 때나 등록을 놓을 때 부순다. 소멸자가 켜진 도구를 취소하고 듣기를 모두 푼다.
// 그때도 MeshEditorHost는 살아 있다. 등록은 MeshEditorModuleApi가 받는다. 셸 UI 스레드 전용이다.
//
// 사용 예:
//   class ToolboxExtension final : public MeshEditorExtension {
//   public:
//       explicit ToolboxExtension(MeshEditorHost& host) noexcept;
//       EditorPreviewViewportTool* ViewportTool() noexcept override { return &session_; }
//       bool IsToolActive() const noexcept override { return session_.Tool() != nullptr; }
//       ...
//   };
class MeshEditorExtension {
public:
    virtual ~MeshEditorExtension() = default;

    // 창의 탭을 더한다. 기본 배치를 연 뒤, 저장한 배치를 되살리기 전에 한 번 부른다. 탭의 내용은
    // 확장보다 오래 살 수 있으므로 생성기에 MeshEditorHost::Lease를 주고, 내용은 확장을 약하게
    // 잡는다. 등록을 놓으면 창이 여기서 더한 탭을 뺀다. 오류면 창이 이 확장 없이 열린다.
    virtual Result<void> RegisterTabs(ui::DockManager& docks) noexcept {
        (void)docks;
        return Result<void>::Success();
    }

    // 미리보기 viewport의 입력을 본 고르기와 gizmo보다 먼저 받는 도구다(없으면 null). 천을 칠하는
    // 동안에는 묻지 않는다. 확장이 사는 동안 같은 것을 돌려준다.
    virtual EditorPreviewViewportTool* ViewportTool() noexcept {
        return nullptr;
    }

    // 프레임마다 미리보기의 자세를 맞춘 뒤에 부른다. 미리보기 장면이 없으면 부르지 않는다.
    virtual void Tick(double seconds) noexcept {
        (void)seconds;
    }

    // 참인 동안 아무 일이 없어도 다음 프레임을 그린다.
    virtual bool NeedsTick() const noexcept {
        return false;
    }

    // 도구가 켜져 있는지다. 참인 동안 창은 미리보기 LOD를 바꾸지 않고 본 트리의 편집을 끈다.
    virtual bool IsToolActive() const noexcept {
        return false;
    }

    // 창의 명령이 메시의 원본이나 본을 고치기 전이다. Transaction을 열기 전에 부른다. 켜진 도구를
    // 끝내고 적용하지 않은 것을 적용한다. 오류면 명령을 그만둔다.
    virtual Result<void> BeforeMeshEdit() noexcept {
        return Result<void>::Success();
    }

    // 창의 Save 앞이다. 오류면 저장하지 않는다.
    virtual Result<void> BeforeSave() noexcept {
        return Result<void>::Success();
    }

    // BeforeSave를 부른 저장이 끝났다. 저장하지 않았어도 부른다.
    virtual void AfterSave() noexcept {
    }

    // 적용하지 않은 값이 있는지다. 아무것도 바꾸지 않는다.
    virtual bool HasUnapplied() const noexcept {
        return false;
    }

    // 닫기 물음의 "적용"이다. 오류면 창을 닫지 않는다. "버리기"는 알리지 않는다: 창이 정말 닫히면
    // 확장이 부서지면서 버려진다.
    virtual Result<void> ApplyBeforeClose() noexcept {
        return Result<void>::Success();
    }

    // 셸 self-test다. 미리보기가 메시를 보인 뒤 창의 검사가 부른다. 버려도 되는 프로젝트의 빈
    // 메시에는 부르지 않는다. 바꾼 것은 되돌린다. 실패는 Error 로그와 거짓이다.
    virtual bool SelfCheck(const PanelSelfCheckContext& context) noexcept {
        (void)context;
        return true;
    }
};

} // namespace rocks::editor
