#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorAgentService.h"

#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// AI 에이전트 연결 모듈이다(Docs/Design/EditorAgent). 셸의 프레임마다 할 일로 등록한다. 셸이 첫
// 프레임을 돌 때 연결을 받기 시작하므로 창 없는 명령에서는 채널을 열지 않는다.
class EditorAgentModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorAgent, "The editor agent needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto service = UniquePtr<EditorAgentService>::TryMake(
            allocator_, allocator_, shell->Extensions(), context.Services());
        if (!service) {
            return Result<void>::Failure(service.Error());
        }

        service_ = Move(service.Value());
        auto frames = shell->Extensions().RegisterFrameExtension(
            {.owner = "EditorAgent",
             .update = Delegate<void()>::CreateRaw(service_.Get(), &EditorAgentService::Update),
             .needsFrames =
                 Delegate<bool()>::CreateRaw(service_.Get(), &EditorAgentService::NeedsFrames),
             .detach = Delegate<void()>::CreateRaw(service_.Get(), &EditorAgentService::Detach),
             .lease = context.Lease()});
        if (!frames) {
            Log::Error(LogEditorAgent, "The editor agent could not join the shell ({Error})",
                       ErrorCodeName(frames.Error()));
            return Result<void>::Failure(frames.Error());
        }

        frames_ = Move(frames.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        frames_.Reset();
        service_.Reset();
    }

private:
    SystemAllocator allocator_;
    UniquePtr<EditorAgentService> service_;
    ShellExtensionToken frames_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorAgentModule, EditorAgent)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(연결을 받지 않는다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorAgent)

#endif // ROCKS_WITH_EDITOR_DATA
