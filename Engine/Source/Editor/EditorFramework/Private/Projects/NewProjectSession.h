#pragma once

#include "NewProjectJob.h"
#include "NewProjectTools.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/PlatformProjectBuildProcess.h>
#include <EditorBackend/ProjectBuild/SdkBuildTool.h>
#include <UiCore/SystemModalService.h>

namespace rocks::ui {

class CustomDialog;
class TextShaper;
class UiTimer;
class UiWindow;
class VectorImageAtlas;

} // namespace rocks::ui

namespace rocks::editor {

class CreatedProjectPaths;
class NewProjectView;
class RecentProjects;
class ShellProjectSwitch;

// 새 프로젝트를 만드는 동안 창을 깨우는 간격(초)이다(도구 출력과 끝을 본다).
inline constexpr double NewProjectPollInterval = 0.1;
// 이름과 위치를 다시 보는 간격(초)이다(UE active timer 1.0).
inline constexpr double NewProjectValidateInterval = 1.0;

// 시작 값이다. 글은 Initialize 동안만 빌린다(tools의 것은 NewProjectTools 설명).
struct NewProjectSessionArgs {
    // 이 실행 파일의 절대 경로다(SDK 빌드 도구를 찾는다 — 비면 도구 없음).
    StringView executablePath{};
    // Editor 타깃을 빌드할 구성 이름이다(지금 도는 Strata의 구성).
    StringView configuration{};
    // process가 있으면 도구를 찾지 않고 이것을 쓴다.
    NewProjectTools tools{};
    // 창을 닫아 달라는 부름이다(Cancel, 다 만듦, 취소한 도구가 끝남).
    Delegate<void()> onClose{};
};

// 새 프로젝트 창 하나의 일이다(Docs/Design/RocksStrata 43.4.3절 5·6 — UE SProjectDialog 만들기
// 모드의 CreateAndOpenProject). 본체(NewProjectView)를 짓고 도구를 찾고, Create가 눌리면
// 만들기(NewProjectJob)를 돌려 진행과 실패를 보인다. 다 만들면 창을 닫고 그 프로젝트로 바꾼다.
//
// - 만들기 단계가 끝나면 최근 목록과 만든 위치에 넣고 저장한다(뒤 빌드가 실패해도 남는다).
// - 도는 동안 닫으려 하면 도구를 취소하고, 도구가 끝난 뒤 onClose를 부른다.
//
// 사용 예(ProjectsWindow):
//   auto session = SharedPtr<NewProjectSession>::TryMake(allocator, allocator, shaper, recent,
//                                                        created, projects, images);
//   (void)session.Value()->Initialize({.executablePath = path, .onClose = ...});
//   ... session->View()를 창에 넣은 뒤: session->AttachWindow(*window);
//   ... 프레임마다: session->Tick();
//
// 수명: 인자로 받은 참조는 이 객체보다 오래 산다. 창에서 뺄 때 이 객체도 놓는다(소멸자가 본체의
// 콜백을 끊고, 돌던 도구를 취소하고 잠깐 기다린다 — 그사이 다 만든 프로젝트는 최근 목록에 넣는다).
// UI 스레드 전용이다.
class NewProjectSession final : public EnableSharedFromThis<NewProjectSession> {
public:
    NewProjectSession(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                      RecentProjects& recent, CreatedProjectPaths& created,
                      ShellProjectSwitch& projects, ui::VectorImageAtlas& images) noexcept;
    ~NewProjectSession() noexcept;

    NewProjectSession(const NewProjectSession&) = delete;
    NewProjectSession& operator=(const NewProjectSession&) = delete;

    // 도구를 찾고 본체를 짓는다. 도구가 없으면 본체가 그 까닭을 보인다(실패가 아니다). 오류: 두 번
    // 부르면 AlreadyExists, 본체 짓기·할당 오류.
    Result<void> Initialize(NewProjectSessionArgs&& args) noexcept;

    // 본체를 넣은 창을 단다(다시 보기 타이머, 처음 키 초점 — 템플릿 목록). 오류: Initialize 전
    // NotReady, 타이머 할당 실패.
    Result<void> AttachWindow(ui::UiWindow& window) noexcept;

    // 도구의 진행을 읽어 상태 글을 바꾸고, 끝났으면 다음 일을 한다(창 집합의 Step 앞에서 부른다).
    void Tick() noexcept;

    // 닫아도 되는지다. 도는 중이면 도구를 취소하고 거짓이다(끝나면 onClose를 부른다).
    bool RequestClose() noexcept;

    bool IsRunning() const noexcept {
        return job_ && job_->IsRunning();
    }

    const SharedPtr<NewProjectView>& View() const noexcept {
        return view_;
    }

    // 열린 실패 창이다(없으면 null — self-test).
    ui::CustomDialog* FailureDialog() const noexcept {
        return failureDialog_.Get();
    }

private:
    void Create() noexcept;
    // 위치 칸의 폴더 단추다: 폴더 대화상자를 맡긴다.
    void Browse() noexcept;
    void ShowBrowseDialog(const ui::SystemModalOwner& owner) noexcept;
    void KeepCreated(StringView descriptor) noexcept;
    void ShowProgress() noexcept;
    void Finish() noexcept;
    // 실패 창을 연다. 작업에 까닭이 없으면 fallbackReason을 보인다.
    void Fail(StringView fallbackReason) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    RecentProjects& recent_;
    CreatedProjectPaths& created_;
    ShellProjectSwitch& projects_;
    ui::VectorImageAtlas& images_;
    SdkBuildTool foundTool_;
    PlatformProjectBuildProcess platformProcess_;
    StringView tool_;
    StringView sdkRoot_;
    String configuration_;
    // 만드는 프로젝트가 들어갈 폴더다(만든 위치에 넣는다).
    String location_;
    // 마지막으로 보인 출력 줄이다.
    String shownLine_;
    NewProjectJobState shownState_ = NewProjectJobState::Idle;
    Delegate<void()> onClose_;
    UniquePtr<NewProjectJob> job_;
    SharedPtr<NewProjectView> view_;
    SharedPtr<ui::UiTimer> validateTimer_;
    // 도는 동안만 있는 깨움 타이머다.
    SharedPtr<ui::UiTimer> pollTimer_;
    SharedPtr<ui::CustomDialog> failureDialog_;
    ui::UiWindow* window_ = nullptr;
};

} // namespace rocks::editor
