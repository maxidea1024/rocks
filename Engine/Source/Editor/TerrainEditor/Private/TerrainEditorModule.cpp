#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorHoleNotice.h"
#include "TerrainEditorLog.h"

#include <Config/ConfigContext.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.generated.h>

// TerrainEditor 모듈의 수명 객체다(Docs/Design/Terrain 5.7절 TN2d4c3): Startup이 셸의 편집 World
// 서비스 목록에 지형 병합 서비스(TerrainEditorWorldService)를 등록하고, Shutdown이 등록 토큰을
// 놓는다. 칠한 구멍이 보이지 않으면 셸 알림을 띄운다(14.7.4절). 셸 뒤에 싣는 에디터 기능
// 모듈이다(LoadingPhase PostEngineInit — Rocks Strata StrataFeatureModules).
namespace rocks {

namespace {

class TerrainEditorModule final : public ModuleImplementation {
public:
    // 사용자 설정을 등록한다(설정 화면의 Terrain Editor 절과 도구 값의 저장 자리 — 7.9.4절).
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<TerrainEditorUserSettings>();
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<editor::EditorShell>(editor::EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogTerrainEditor, "The terrain editor needs the shell module {Module}",
                       StringView(editor::EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto made = UniquePtr<TerrainEditorWorldService>::TryMake(TerrainAllocator(),
                                                                  shell->WorldServices());
        if (!made) {
            Log::Error(LogTerrainEditor, "The terrain merge service could not be made: {Error}",
                       ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        auto notice =
            UniquePtr<TerrainEditorHoleNotice>::TryMake(TerrainAllocator(), shell->Notifications());
        if (!notice) {
            Log::Error(LogTerrainEditor, "The terrain hole notice could not be made: {Error}",
                       ErrorCodeName(notice.Error()));
            return Result<void>::Failure(notice.Error());
        }

        TerrainEditorHoleNotice* shown = notice.Value().Get();
        made.Value()->SetOnInvisibleHoles(
            Delegate<void()>::CreateLambda([shown]() noexcept { shown->Show(); }));
        auto token = made.Value()->Register(context.Lease());
        if (!token) {
            Log::Error(LogTerrainEditor,
                       "The terrain merge service could not be registered: {Error}",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        notice_ = Move(notice.Value());
        service_ = Move(made.Value());
        token_ = Move(token.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        // 토큰을 먼저 놓는다(열린 World의 처리기를 뗀다) — 그 뒤 서비스를 부순다.
        token_.Reset();
        service_.Reset();
        notice_.Reset();
    }

private:
    // 서비스의 콜백이 부르므로 서비스보다 먼저 선언된다.
    UniquePtr<TerrainEditorHoleNotice> notice_;
    // 서비스가 토큰보다 먼저 선언된다(소멸은 거꾸로 — 토큰이 등록을 푼 뒤 서비스가 부서진다).
    UniquePtr<TerrainEditorWorldService> service_;
    editor::EditorWorldServiceToken token_;
};

} // namespace

} // namespace rocks

// TerrainEditor 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::TerrainEditorModule, TerrainEditor)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(병합 서비스가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, TerrainEditor)

#endif // ROCKS_WITH_EDITOR_DATA
