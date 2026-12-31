#include "ShellAssets.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <AssetDatabase/AssetTypeHookSetRegistry.h>
#include <Core/Diagnostics/Log.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <TextLayoutBackend/BakeFontGlyphs.h>
#include <TextLayoutBackend/InspectFontFile.h>
#include <TextureTools/TextureImport.h>

namespace rocks::editor {

ShellAssets::ShellAssets(Allocator& allocator, ModuleLoader& modules,
                         NamePool* sharedNames) noexcept
    : modules_(&modules), types_(allocator, modules, {}, sharedNames),
      hooks_(allocator, types_.Types()), hookTokens_(allocator),
      importers_(allocator, types_.Types()), importerTokens_(allocator),
      worldSettingsClass_(allocator), session_(allocator), events_(allocator) {
}

Result<void> ShellAssets::Open(StringView projectDirectory,
                               const config::ConfigContext* settings) noexcept {
    if (auto started = types_.Start(); !started) {
        Log::Error(LogEditorFramework, "The asset type module {Module} could not start ({Error})",
                   types_.Module(), ErrorCodeName(started.Error()));
        return started;
    }

    if (auto registered = RegisterProductTypeHooks(nullptr, hooks_, hookTokens_); !registered) {
        Log::Error(LogEditorFramework,
                   "The product asset type hooks could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    // 적재된 플러그인의 hook이다(Docs/Design/BuildTargets 3.13절). 빠진 채 저장하면 색인 태그와
    // 의존이 틀리므로 하나라도 실패하면 열지 않는다(까닭은 등록부가 Error로 남긴다).
    if (auto registered = RegisterPluginTypeHooks(*modules_, hooks_, hookTokens_); !registered) {
        return registered;
    }

    productImporters_.font.SetInspector(&text::InspectFontFile);
    productImporters_.prebakedFont.SetBaker(&text::BakeFontGlyphs);
    if (auto registered = RegisterProductImporters(&productImporters_, importers_, importerTokens_);
        !registered) {
        Log::Error(LogEditorFramework,
                   "The product asset importers could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    // 적재된 플러그인의 임포터다(Docs/Design/MeshEditor 10.12절 2 — glTF·USD). 한 묶음이 실패해도
    // 편집기는 연다(실패한 묶음은 등록부가 Error로 남긴다).
    if (const auto* sets = modules_->Services().Find<AssetImporterSetRegistry>(); sets != nullptr) {
        (void)sets->RegisterAll(importers_, importerTokens_);
    }

    EditorAssetSessionConfig config;
    config.projectRoot = projectDirectory;
    config.types = &types_.Types();
    config.names = &types_.Names();
    config.hooks = &hooks_;
    // 임포터 표와 원본 하나의 임포터 선택 번역기다(23장 STD51 — DDS 머리의 차원).
    config.importers = &importers_;
    config.importTranslator = {&TranslateTextureImportArguments, nullptr};
    // 새 레벨의 WorldSettings 클래스다(41.3절 4 — 게임 모듈 타입이 등록된 타입 세션으로 푼다).
    worldSettingsClass_.Resolve(types_.Types(), settings);
    config.worldSettingsType = worldSettingsClass_.Type();
    // 편집기는 엔진 콘텐츠를 쓰지 않는다 — 어느 길로 연 `/Engine` 패키지든 저장을 거부한다(UE
    // 엔진 콘텐츠 View 모드 — MaterialEditor 5.7절 ME1b4 세부 1).
    config.protectEngineContent = true;
    // 원인(배치·색인·휴지통)은 세션이 Error로 남긴다.
    if (auto opened = session_.Open(config); !opened) {
        Log::Error(LogEditorFramework, "The asset session could not be opened ({Error})",
                   ErrorCodeName(opened.Error()));
        return opened;
    }

    if (session_.IsEngineOnly()) {
        Log::Info(LogEditorFramework, "No project is open; only /Engine content is shown");
    } else {
        Log::Info(LogEditorFramework, "Opened the project at '{Path}'", session_.Layout().Root());
    }

    events_.Publish(session_.Revision());
    return Result<void>::Success();
}

void ShellAssets::Tick() noexcept {
    if (!session_.IsOpen()) {
        return;
    }

    session_.Tick();
    events_.Publish(session_.Revision());
}

} // namespace rocks::editor
