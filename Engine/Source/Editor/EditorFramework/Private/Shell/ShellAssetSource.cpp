#include "ShellAssetSource.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAssetSourceHost/EditorAssetSourceHostDesc.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/ProjectBuild/SparksProgramFile.h>
#include <Localization/Loc.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <RenderBase/EngineShaderHost.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 원천 시작 실패 알림 글이다(39.3절 4 — Tryout은 에셋 없이 돈다).
constexpr TextLiteral AssetSourceStartFailedText =
    Loc("Shell.AssetSource.StartFailed",
        "The editor asset source could not start. Tryout runs without assets.");
// 시작 실패 알림이 남는 시간(초)이다(Tryout 시작 실패 알림과 같다).
constexpr float AssetSourceStartFailedExpire = 6.0f;

} // namespace

ShellAssetSource::ShellAssetSource(Allocator& allocator, ModuleLoader& modules,
                                   EditorAssetSession& session, TypeRegistry& types,
                                   NamePool& names, EditorNotifications& notifications) noexcept
    : allocator_(allocator), modules_(modules), session_(session), types_(types), names_(names),
      notifications_(notifications), scriptProgram_(allocator) {
}

void ShellAssetSource::NameScriptProgram(const ShellTryoutScripts& scripts) noexcept {
    scriptProgram_.Clear();
    if (scripts.projectDirectory.IsEmpty()) {
        return;
    }

    if (auto named = SparksProgramFile(scripts.projectDirectory, scripts.projectName,
                                       scripts.configuration, scriptProgram_);
        !named) {
        Log::Error(LogEditorFramework,
                   "The Sparks program path for the editor asset source could not be made "
                   "({Error}); assets with Sparks classes do not cook in the editor",
                   ErrorCodeName(named.Error()));
        scriptProgram_.Clear();
    }
}

void ShellAssetSource::Start(config::ConfigContext* settings, graphics::Backend backend,
                             const ProjectPluginSet& plugins,
                             const ShellTryoutScripts& scripts) noexcept {
    if (!session_.IsOpen() || !session_.Layout().HasMount(AssetMount::Game)) {
        Log::Info(LogEditorFramework, "The editor asset source is off: {Reason}",
                  StringView("there is no project"));
        return;
    }

    if (settings == nullptr) {
        Log::Info(LogEditorFramework, "The editor asset source is off: {Reason}",
                  StringView("the shell has no settings context"));
        return;
    }

    NameScriptProgram(scripts);
    EditorAssetSourceHostDesc desc;
    desc.modules = &modules_;
    desc.types = &types_;
    desc.names = &names_;
    desc.layout = &session_.Layout();
    desc.index = &session_.Service().Index();
    desc.configRegistry = &session_.Packages().Registry();
    desc.configAccess = session_.Packages().Access();
    desc.settings = settings;
    desc.scriptProgram = scriptProgram_.View();
    desc.plugins = &plugins;
    desc.deviceBackend = StringView(graphics::BackendName(backend));
    desc.deviceShaderFormat = render::EngineShaderFormat(backend);
    // 셸 엔진 셰이더 호스트의 등록부다(37.13절 2 — Main이 셸 실행 전에 Freeze했고 장면 렌더러는
    // lane 시작 때 열렸다). 호스트가 없으면 구독자 없이 연다(STD214 Info).
    const auto* shaders = modules_.Services().Find<render::EngineShaderHost>();
    desc.shaderTypes = shaders != nullptr ? &shaders->Registry() : nullptr;
    if (auto started = host_.Start(desc); !started) {
        // 단계와 오류는 호스트가 Error로 남겼다(STD215).
        NotifyStartFailed(started.Error());
    }
}

void ShellAssetSource::Tick() noexcept {
    host_.Tick();
}

bool ShellAssetSource::HasPendingWork() const noexcept {
    return host_.HasPendingWork();
}

bool ShellAssetSource::IsRunning() const noexcept {
    return host_.IsRunning();
}

EditorAssetSource* ShellAssetSource::Source() noexcept {
    return host_.Source();
}

void ShellAssetSource::NotifyStartFailed(ErrorCode error) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text(AssetSourceStartFailedText);
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = AssetSourceStartFailedExpire;
    (void)notifications_.AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)notifications_.Add(Move(info));
}

} // namespace rocks::editor
