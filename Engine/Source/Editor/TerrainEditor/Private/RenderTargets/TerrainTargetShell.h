#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchTargets.h"
#include "TerrainShellTargetStore.h"
#include "TerrainTargetTransfer.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

namespace rocks {

class TerrainEditorWorldService;

namespace config {

class ConfigContext;

} // namespace config

namespace editor {

class ShellExtensions;

} // namespace editor

// 지형과 render target 사이의 주고받기를 셸에 붙인다(Docs/Design/Terrain 17.7절): 셸 프레임마다
// 요청을 진행하고, 셸이 붙어 있는 동안 콘솔 명령을 받는다. 텍스처 패치가 읽는 render target도
// 여기서 읽는다(17.10절).
//
// 사용 예(모듈 Startup과 Shutdown):
//   shell_ = UniquePtr<TerrainTargetShell>::TryMake(allocator, service, extensions).Value();
//   shell_->Register(context.Lease());
//   shell_.Reset();   // service를 부수기 전
//
// 수명: service와 extensions가 더 오래 산다. 게임 스레드 전용이다.
class TerrainTargetShell final {
public:
    TerrainTargetShell(TerrainEditorWorldService& service,
                       editor::ShellExtensions& extensions) noexcept;
    ~TerrainTargetShell();

    TerrainTargetShell(const TerrainTargetShell&) = delete;
    TerrainTargetShell& operator=(const TerrainTargetShell&) = delete;

    // 셸의 프레임에 붙는다. 오류: ShellExtensions::RegisterFrameExtension의 오류.
    Result<void> Register(ModuleLease lease) noexcept;

private:
    void Update() noexcept;
    void Detach() noexcept;
    // 명령을 settings에 묶는다. 이미 묶었으면 아무것도 하지 않는다.
    void Bind(config::ConfigContext* settings) noexcept;

    editor::ShellExtensions& extensions_;
    TerrainShellTargetStore store_;
    TerrainTargetTransfer transfer_;
    TerrainEditorWorldService& service_;
    // 텍스처 패치가 읽는 render target이다(17.10절).
    TerrainPatchTargets patchTargets_;
    bool isAttached_ = false;
    // 명령을 묶은 설정이다. 묶지 못했어도 남겨 프레임마다 다시 하지 않는다.
    config::ConfigContext* settings_ = nullptr;
    editor::ShellExtensionToken token_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
