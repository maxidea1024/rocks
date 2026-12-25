#pragma once

#include "AssetThumbnailDiskStore.h"

#include <EditorFramework/Thumbnails/AssetThumbnailService.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class ShellSceneConnection;
class ShellSceneRendering;
class ShellTryout;
class ShellUnsavedEdits;

// 셸이 가진 에셋 썸네일 하나다(Docs/Design/RocksStrata 52장): 프로젝트의 썸네일 폴더와 서비스,
// 그리고 편집을 방해하지 않도록 만들기를 막는 조건(STD343)을 묶는다.
//
// 사용 예(RunWindows):
//   ShellThumbnails thumbnails(allocator, {...});
//   thumbnails.Start(layout.IntermediateDirectory());
//   ... 창 집합을 만든 뒤 thumbnails.SetWindows(&windows), 프레임마다 thumbnails.Tick(now) ...
//
// 수명: Sources가 가리키는 것은 이 객체보다 오래 산다. 창 집합은 부수기 전에 SetWindows(nullptr)로
// 뗀다. UI 스레드 전용이다.
class ShellThumbnails {
public:
    struct Sources {
        const AssetIndex& index;
        const AssetKindRegistry& kinds;
        const ShellExtensions& extensions;
        ui::UiRenderer& renderer;
        // 일감의 렌더 타깃을 만드는 장면 렌더 서비스다.
        ShellSceneRendering& scenes;
        AssetEditorPreviewArgs preview{};
        const ShellTryout& tryout;
        const ShellSceneConnection& sceneConnection;
        const ShellUnsavedEdits& unsavedEdits;
        // 원본을 읽는 일감이 쓰는 편집 패키지다.
        EditorPackageSet& packages;
    };

    ShellThumbnails(Allocator& allocator, const Sources& sources) noexcept;

    ShellThumbnails(const ShellThumbnails&) = delete;
    ShellThumbnails& operator=(const ShellThumbnails&) = delete;

    // 썸네일 폴더("<intermediate>/Thumbnails")를 쓰기 시작한다. 빈 이름(열린 프로젝트가 없음)이면
    // 메모리에만 둔다. 실패하면 Warning을 남기고 메모리에만 둔다.
    void Start(StringView intermediate) noexcept;

    // 끌기를 볼 창 집합이다(null이면 보지 않는다).
    void SetWindows(ui::UiWindowSet* windows) noexcept {
        windows_ = windows;
    }

    // 프레임마다 한 번, viewport 에셋을 거둔 뒤에 부른다. now는 단조 시각(초)이다.
    void Tick(double now) noexcept {
        service_.Tick(now);
    }

    // level의 그림을 지금 viewport의 모습으로 새로 찍는다(52.4절 16). 실패하면 Warning을 남기고
    // 앞의 그림이 남는다.
    void RefreshLevel(AssetId level) noexcept;

    // 읽거나 만들 것이 남았는가다(셸이 유휴 대기를 줄인다).
    bool HasPendingWork() const noexcept {
        return service_.HasPendingWork();
    }

    AssetThumbnailService& Service() noexcept {
        return service_;
    }

private:
    // 새로 만들기를 시작해도 되는가다(STD343).
    bool CanPaint() noexcept;
    // 어느 창에서든 끌어 놓기 중인가다. 알 수 없으면(할당 실패) 참이다.
    bool IsDragging() noexcept;

    Allocator& allocator_;
    const ShellTryout& tryout_;
    const ShellSceneConnection& sceneConnection_;
    const ShellUnsavedEdits& unsavedEdits_;
    ui::UiWindowSet* windows_ = nullptr;
    // 창을 모을 때 재사용하는 버퍼다.
    Array<ui::UiWindow*> openWindows_;
    AssetThumbnailDiskStore store_;
    AssetThumbnailService service_;
};

} // namespace rocks::editor
