#pragma once

#include "NewProjectJobState.h"

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/ProjectBuildProcess.h>
#include <EditorBackend/ProjectBuild/ProjectRebuild.h>

namespace rocks::editor {

// 만들 프로젝트와 쓸 도구다. 글은 Start 동안만 빌린다.
struct NewProjectJobRequest {
    // SDK 빌드 도구 실행 파일과 SDK 뿌리다(FindSdkBuildTool).
    StringView tool{};
    StringView sdkRoot{};
    // 템플릿 폴더(ProjectTemplate::directory)와 프로젝트 이름, 프로젝트 폴더가 들어갈 폴더다.
    StringView templateDirectory{};
    StringView name{};
    StringView location{};
    // Editor 타깃을 빌드할 구성 이름이다(지금 도는 Strata의 구성).
    StringView configuration{};
};

// 새 프로젝트를 만들고 그 Editor 타깃을 빌드한다(Docs/Design/RocksStrata 43.4.3절 6 STD390 — UE
// SProjectDialog::CreateAndOpenProject·BuildCodeProject). SDK 빌드 도구를 `new-project`,
// `projectfiles`(Windows만), `game` 순서로 자식 프로세스로 돌린다. 어느 호출도 기다리지 않는다.
// 셸이 프레임마다 Tick을 부른다.
//
// - 만들기가 끝나면 onCreated를 한 번 부른다(최근 목록과 만든 위치에 넣을 자리). 뒤 단계가
//   실패하거나 취소돼도 프로젝트는 남는다.
// - Cancel은 도구에 정상 취소를 알린다. 만드는 중이면 명령이 만든 폴더를 지운다. 도구가 끝나면
//   Cancelled다. 취소를 알린 뒤에는 도구가 일을 마쳤어도 Cancelled이고 다음 단계로 가지 않는다.
//   만들기를 마쳤으면 프로젝트는 남는다(onCreated).
//
// 크기: ProjectRebuild를 품어 약 120 KiB다. 힙에 둔다.
//
// 사용 예:
//   auto job = UniquePtr<NewProjectJob>::TryMake(allocator, allocator, process);
//   job->SetOnCreated(...);
//   if (auto started = job->Start(request); !started) { /* job->FailureText() */ }
//   ... 프레임마다: job->Tick(); if (!job->IsRunning()) { job->State()를 본다 }
//
// 수명: process는 이 객체보다 오래 산다. 도는 채로 부수면 취소하고 도구가 끝나기를 잠깐 기다린다.
// 그사이 만들기가 끝나면 그때도 onCreated를 부르므로, 콜백이 쓰는 것은 이 객체보다 오래 살아야
// 한다. 스레드: UI 스레드 전용이다.
class NewProjectJob final : private ProjectRebuildListener {
public:
    // 실패 창에 보일 도구 출력의 상한이다(뒤에서부터).
    static constexpr usize MaxOutputBytes = 64 * 1024;
    // 도는 채로 부술 때 도구를 기다리는 최대 시간이다.
    static constexpr uint32 ShutdownWaitMilliseconds = 5000;

    NewProjectJob(Allocator& allocator, ProjectBuildProcess& process) noexcept;
    ~NewProjectJob() noexcept override;

    NewProjectJob(const NewProjectJob&) = delete;
    NewProjectJob& operator=(const NewProjectJob&) = delete;

    // 만든 프로젝트의 기술자 경로를 받는 콜백이다(Tick 안에서 부른다).
    void SetOnCreated(Delegate<void(StringView)>&& callback) noexcept;

    // 만들기를 시작한다. 앞 결과(출력, 까닭)는 버린다. 오류: 도는 중 Busy(상태 그대로), 빈 칸
    // InvalidArgument와 할당 실패(상태 Idle), 도구를 시작하지 못함(상태 Failed와 FailureText).
    Result<void> Start(const NewProjectJobRequest& request) noexcept;

    // 도구의 출력과 끝을 읽고, 단계가 끝났으면 다음 단계를 시작한다. 도는 중이 아니면 할 일이 없다.
    void Tick() noexcept;

    // 정상 취소를 알린다(여러 번 불러도 된다). 도는 중이 아니면 할 일이 없다.
    void Cancel() noexcept;

    NewProjectJobState State() const noexcept {
        return state_;
    }

    bool IsRunning() const noexcept {
        return state_ == NewProjectJobState::Creating ||
               state_ == NewProjectJobState::GeneratingFiles ||
               state_ == NewProjectJobState::Building;
    }

    bool IsCancelRequested() const noexcept {
        return cancelRequested_;
    }

    // 만들기 단계가 끝나 프로젝트가 있는지다.
    bool IsCreated() const noexcept {
        return created_;
    }

    // 만드는(만든) 프로젝트의 이름과 기술자 경로다.
    StringView Name() const noexcept {
        return name_.View();
    }

    StringView DescriptorPath() const noexcept {
        return descriptor_.View();
    }

    // 도구의 출력(뒤에서부터 MaxOutputBytes, 줄마다 '\n')과 마지막 줄이다.
    StringView Output() const noexcept;
    StringView LastLine() const noexcept;

    // Failed의 까닭(영어 한 문장)이다.
    StringView FailureText() const noexcept {
        return failure_.View();
    }

private:
    void OnOutputLine(StringView line, bool truncated) noexcept override;
    void OnFinished(const ProjectRebuild& rebuild) noexcept override;
    // 만든 프로젝트에 command를 돌리고 state로 간다.
    void StartStep(ProjectToolCommand command, NewProjectJobState state) noexcept;
    void Fail(StringView reason) noexcept;

    ProjectRebuild rebuild_;
    Delegate<void(StringView)> onCreated_;
    String tool_;
    String sdkRoot_;
    String configuration_;
    String name_;
    String projectDirectory_;
    String descriptor_;
    String output_;
    String failure_;
    NewProjectJobState state_ = NewProjectJobState::Idle;
    bool cancelRequested_ = false;
    bool created_ = false;
    // 단계의 도구가 성공으로 끝났다. 다음 단계는 Tick이 시작한다.
    bool stepDone_ = false;
};

} // namespace rocks::editor
