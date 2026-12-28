#pragma once

#include "ShellTryoutSparks.h"

#include <EditorFramework/Shell/SparksProject.h>

namespace rocks::editor {

class ShellSparksEditScripts;
class ShellSparksSave;

// SparksProject의 셸 구현이다. 프로젝트 재료와 저장 컴파일의 상태를 묻고, 레벨 편집 World의
// 프로그램 변화(ShellSparksEditScripts::SetChangeListener)를 여러 명령에 나눈다.
//
// 패널 등록부보다 먼저 만든다. 저장 컴파일은 나중에 생기므로 Connect로 받는다. 그 전과 뗀 뒤에는
// 컴파일이 꺼진 것으로 답한다.
//
// 사용 예:
//   ShellSparksProject sparks(allocator, tryoutScripts, editScripts);
//   sparks.Connect(&save, tool.SdkRoot());
//   ROCKS_ON_SCOPE_EXIT { sparks.Connect(nullptr, {}); };
//
// 수명: 생성자 인자와 문자열은 이 객체보다 오래 산다. 저장 컴파일은 뗄 때까지 산다.
class ShellSparksProject final : public SparksProject {
public:
    ShellSparksProject(Allocator& allocator, const ShellTryoutScripts& scripts,
                       ShellSparksEditScripts& editScripts) noexcept;
    ~ShellSparksProject() noexcept override;

    ShellSparksProject(const ShellSparksProject&) = delete;
    ShellSparksProject& operator=(const ShellSparksProject&) = delete;

    // 저장 컴파일과 그 SDK 뿌리를 단다. null이면 뗀다.
    void Connect(const ShellSparksSave* save, StringView sdkRoot) noexcept;

    StringView Name() const noexcept override {
        return scripts_.projectName;
    }

    bool IsCompileEnabled() const noexcept override;
    Text CompileOffReason() const noexcept override;
    SparksCompileState CompileState() const noexcept override;
    Result<bool> FindPackageFolders(platform::FileSystem& files, Array<String>& out,
                                    String& problem) const noexcept override;
    Result<bool> FindSchemaFolders(platform::FileSystem& files, Array<String>& out,
                                   String& problem) const noexcept override;

    MulticastDelegate<void(SparksProgramChange)>& OnProgramChanged() noexcept override {
        return changed_;
    }

private:
    static void ProgramChanged(void* context, SparksProgramChange change) noexcept;

    ShellTryoutScripts scripts_;
    ShellSparksEditScripts& editScripts_;
    const ShellSparksSave* save_ = nullptr;
    StringView sdkRoot_{};
    MulticastDelegate<void(SparksProgramChange)> changed_;
};

} // namespace rocks::editor
