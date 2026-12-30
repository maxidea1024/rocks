#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 에디터를 프로젝트 인자 없이 켰을 때 무엇을 여는지다(UE EAutoLoadProject).
enum class StartupProjectMode : uint8 {
    // 홈 창으로 시작한다(기본).
    HomePanel,
    // 마지막에 연 프로젝트로 바로 시작한다.
    MostRecentProject,
};

// "Load on Startup" 설정이다(Docs/Design/RocksStrata 43장 STD262 — UE UHomeScreenSettings::
// LoadAtStartup과 UEditorEngine::UpdateAutoLoadProject). 값은 설정 층이 아니라 자동 로드 파일
// (<Projects/AutoLoadProject.h>)의 있고 없음이다 — 프로젝트를 열기 전에 Launch가 읽는다. 홈 창과
// Editor Preferences의 콤보(StartupProjectCombo.h)가 이 객체 하나를 보이고 바꾼다.
//
// 파일을 열지 않은 객체(사람 없는 실행)는 값을 메모리에만 두고 파일을 읽지도 쓰지도 않는다.
//
// 사용 예(셸):
//   StartupProject startup(allocator);
//   startup.OpenUserFile();                    // 사람이 보는 실행만
//   startup.SetCurrentProject("D:/Games/Scene/Scene.rocksproject");
//   ...첫 화면을 그린 뒤...
//   startup.FinishStartup();                   // 실패 표지를 지운다
//   startup.StoreCurrentProject();             // 다음 시작 프로젝트로 남긴다
//
// 수명: 셸 실행 동안 산다(PanelContext::startupProject). 스레드: 셸(UI) 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API StartupProject final {
public:
    explicit StartupProject(Allocator& allocator) noexcept;

    StartupProject(const StartupProject&) = delete;
    StartupProject& operator=(const StartupProject&) = delete;

    // file(절대 경로 — 없어도 된다)에 붙고 지금 값을 읽는다. 내용이 틀린 파일은 있는 것이므로 Most
    // Recent Project다(Warning — 다음 쓰기가 고친다). 읽지 못하면(권한 등) Warning을 남기고 값을
    // 바꿀 수 없는 상태가 된다(CanChange 거짓 — 모르는 파일을 덮어쓰지 않는다). 오류: 빈 file은
    // InvalidArgument, 할당 실패.
    Result<void> Open(StringView file) noexcept;
    // 사용자 폴더의 자동 로드 파일(ShellAutoLoadProjectFile)에 붙는다. 경로를 얻지 못하면 Warning을
    // 남기고 값을 바꿀 수 없는 상태가 된다.
    void OpenUserFile() noexcept;

    StartupProjectMode Mode() const noexcept {
        return mode_;
    }

    // 값을 바꿀 수 있는지다(파일을 읽지 못한 실행만 거짓).
    bool CanChange() const noexcept {
        return state_ != State::Unavailable;
    }

    // 값을 바꾼다. Most Recent Project는 지금 프로젝트(없으면 빈 줄)를 파일에 쓰고, Home Panel은
    // 파일을 지운다. 실패하면 Warning을 남기고 값은 그대로다. 오류: CanChange가 거짓이면
    // Unsupported, 쓰기·지우기 실패는 그 오류.
    Result<void> SetMode(StartupProjectMode mode) noexcept;

    // 연 프로젝트의 기술자 경로를 알린다(절대 경로). 파일은 쓰지 않는다 — 사람이 Most Recent
    // Project를 고를 때(SetMode)와 StoreCurrentProject가 이 경로를 쓴다.
    void SetCurrentProject(StringView descriptorPath) noexcept;
    // Most Recent Project면 파일을 지금 프로젝트로 고쳐 쓴다(실패는 Warning). 지금 프로젝트가
    // 없으면 아무것도 하지 않는다. 셸이 첫 화면을 그린 뒤, 게임 모듈까지 붙인 실행만 부른다.
    void StoreCurrentProject() noexcept;

    // 첫 화면까지 왔다: 자동 로드 진행 표지(`<파일>.InProgress`)를 지운다(실패는 Warning — 다음
    // 시작이 자동 로드를 건너뛴다).
    void FinishStartup() noexcept;

private:
    enum class State : uint8 {
        // 파일에 붙지 않았다(값은 메모리에만 있다).
        MemoryOnly,
        File,
        Unavailable,
    };

    String file_;
    String current_;
    StartupProjectMode mode_ = StartupProjectMode::HomePanel;
    State state_ = State::MemoryOnly;
};

} // namespace rocks::editor
