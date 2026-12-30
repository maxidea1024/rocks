#pragma once

#include <Core/Module/ModuleImplementation.h>

namespace rocks::editor {

class EditorModeManager;

// LevelEditor 모듈의 공개 이음이다(Docs/Design/RocksStrata/51-EditorModes.ko.md STD330 — UE
// FLevelEditorModule과 GLevelEditorModeTools). 다른 Editor 모듈이 로더의
// Find<LevelEditorModuleApi>(ModuleName)로 얻어 레벨 편집기에 편집 모드를 더한다. 셸 UI 스레드
// 전용이다.
//
// 사용 예(기능 모듈 Startup):
//   auto* levelEditor =
//       context.Loader().Find<LevelEditorModuleApi>(LevelEditorModuleApi::ModuleName);
//   if (levelEditor == nullptr) {
//       return Result<void>::Failure(ErrorCode::NotFound);
//   }
//
//   auto token = levelEditor->Modes().Register({.id = "Terrain", ...});
//
// 부르는 모듈은 자기 Build.cs에 LevelEditor와 EditorViewport를 적는다. 그래야 LevelEditor보다 늦게
// 시작하고 먼저 내려가 토큰이 관리자보다 먼저 놓인다.
class LevelEditorModuleApi : public ModuleImplementation {
public:
    static constexpr const char* ModuleName = "LevelEditor";

    // 레벨 편집기의 편집 모드다. 모듈이 시작한 때부터 내려갈 때까지 산다.
    virtual EditorModeManager& Modes() noexcept = 0;
};

} // namespace rocks::editor
