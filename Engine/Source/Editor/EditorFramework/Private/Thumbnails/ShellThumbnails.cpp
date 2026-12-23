#include "ShellThumbnails.h"

#include "../Rendering/ShellSceneConnection.h"
#include "../Shell/ShellTryout.h"
#include "../Shell/ShellUnsavedEdits.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/File.h>
#include <UiFramework/Application/Application.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 프로젝트 Intermediate 아래의 썸네일 폴더다(52장 STD340).
constexpr StringView ThumbnailFolder = "/Thumbnails";

} // namespace

ShellThumbnails::ShellThumbnails(Allocator& allocator, const Sources& sources) noexcept
    : allocator_(allocator), tryout_(sources.tryout), sceneConnection_(sources.sceneConnection),
      unsavedEdits_(sources.unsavedEdits), openWindows_(allocator),
      store_(allocator, platform::PhysicalFileSystem()),
      service_(allocator,
               {.index = sources.index,
                .kinds = sources.kinds,
                .extensions = sources.extensions,
                .renderer = sources.renderer,
                .store = store_,
                .makeTarget = AssetThumbnailService::TargetMaker::CreateLambda(
                    [scenes = &sources.scenes](uint32 width, uint32 height) noexcept {
                        return scenes->CreateRenderTarget(width, height);
                    }),
                .releaseTarget = AssetThumbnailService::TargetRelease::CreateLambda(
                    [scenes = &sources.scenes](ui::UiTextureId target) noexcept {
                        scenes->ReleaseRenderTarget(target);
                    }),
                .preview = sources.preview,
                .assets = AssetThumbnailService::AssetManagerFinder::CreateLambda(
                    [this]() noexcept { return sceneConnection_.Manager(); }),
                .packages = &sources.packages,
                .canPaint = AssetThumbnailService::PaintGate::CreateLambda(
                    [this]() noexcept { return CanPaint(); }),
                .editVersion = AssetThumbnailService::EditVersion::CreateLambda(
                    [this](AssetId asset) noexcept { return unsavedEdits_.VersionOf(asset); }),
                .editRevision = AssetThumbnailService::EditRevision::CreateLambda(
                    [this]() noexcept { return unsavedEdits_.Revision(); })}) {
}

void ShellThumbnails::Start(StringView intermediate) noexcept {
    if (intermediate.IsEmpty()) {
        return;
    }

    String directory(allocator_);
    Result<void> started = directory.TryAssign(intermediate);
    if (started) {
        started = directory.TryAppend(ThumbnailFolder);
    }

    if (started) {
        started = store_.Start(directory.View());
    }

    if (!started) {
        Log::Warning(LogEditorFramework,
                     "The asset thumbnail folder could not be opened ({Error}); thumbnails are "
                     "made again each time the editor starts",
                     ErrorCodeName(started.Error()));
    }
}

void ShellThumbnails::RefreshLevel(AssetId level) noexcept {
    if (auto refreshed = service_.Refresh(level); !refreshed) {
        Log::Warning(LogEditorFramework,
                     "The thumbnail of level {Level} could not be taken ({Error}); the last one "
                     "stays",
                     level, ErrorCodeName(refreshed.Error()));
    }
}

bool ShellThumbnails::CanPaint() noexcept {
    if (tryout_.HasSession() || sceneConnection_.HasPendingWork()) {
        return false;
    }

    // 고친 모습이 화면에 먼저 나온다. 편집본은 화면의 로드가 끝나야 바뀌므로 썸네일의 로드가
    // 이어지면 밀린다.
    if (unsavedEdits_.IsEditing() || unsavedEdits_.HasPendingWork()) {
        return false;
    }

    // 바뀐 에셋의 새 판이 다 올라오기 전에 만들면 옛 판의 그림이 새 열쇠로 남는다.
    const AssetManager* manager = sceneConnection_.Manager();
    if (manager == nullptr || manager->PendingRefreshes() > 0) {
        return false;
    }

    return windows_ == nullptr || !IsDragging();
}

bool ShellThumbnails::IsDragging() noexcept {
    if (!windows_->CollectWindows(openWindows_)) {
        return true;
    }

    for (ui::UiWindow* window : openWindows_) {
        if (window->App().IsDragging(0)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
