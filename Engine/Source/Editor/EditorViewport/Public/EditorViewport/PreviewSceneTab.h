#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class DockManager;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class EditorCommands;
class EditorPreviewScene;
class EditorPreviewViewport;
class EditorViewportModuleApi;
class PreviewSceneSettings;

// 에셋 창의 Preview Scene Settings 탭이다(Docs/Design/RocksStrata 48.10절, MeshEditor 13.7절 1):
// 탭을 처음 열 때 내용을 만들고, 탭을 닫아도 창이 살아 있는 동안 같은 내용을 쥔다. 창과 탭 생성기가
// 함께 쥔다. UI 스레드 전용이다.
//
// 사용 예(에셋 창이 독 영역을 지을 때):
//   auto tab = SharedPtr<PreviewSceneTab>::TryMake(allocator);
//   (void)tab.Value()->Start({.viewports = viewports, .settings = settings, .commands = commands,
//                             .shaper = shaper, .scene = ...});
//   (void)RegisterPreviewSceneTab(allocator, area, "MyEditor.PreviewScene", tab.Value());
//   (void)area.SetClosedPlace("MyEditor.PreviewScene", "MyEditor.Details", ui::DockSide::Center);
//   ConnectPreviewSceneTab(viewport, docks, "MyEditor.PreviewScene");
//   ...창을 닫을 때(미리보기 장면보다 먼저)...
//   tab.Value()->Release();
class ROCKS_EDITORVIEWPORT_API PreviewSceneTab final {
public:
    // 포인터 재료는 Release까지 산다. settings·commands·scene은 없어도 된다.
    struct StartArgs {
        EditorViewportModuleApi* viewports = nullptr;
        config::ConfigContext* settings = nullptr;
        const EditorCommands* commands = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        // 이 창의 미리보기 장면이다(값을 끄는 동안 따라간다 — PreviewSceneSettingsArgs::scene).
        Delegate<EditorPreviewScene*()> scene{};
        // 설정을 창의 요소와 함께 놓는다(없어도 된다). 설정의 요소를 받아 탭의 내용을 돌려준다.
        // 내용을 처음 만들 때 한 번 부른다. 고칠 설정이 없어 안내 글만 있는 탭에도 부른다.
        //
        // 사용 예(설정 위에 창의 줄을 놓는다):
        //   .wrap = ... [rows](const SharedPtr<ui::Element>& settings) noexcept {
        //       return StackAbove(rows, settings);
        //   }
        Delegate<Result<SharedPtr<ui::Element>>(const SharedPtr<ui::Element>&)> wrap{};
    };

    PreviewSceneTab() noexcept;
    ~PreviewSceneTab() noexcept;

    PreviewSceneTab(const PreviewSceneTab&) = delete;
    PreviewSceneTab& operator=(const PreviewSceneTab&) = delete;

    // 오류: viewports·셰이퍼가 없음 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(StartArgs&& args) noexcept;
    // 내용이 설정과 미리보기 장면을 놓게 한다(미리보기보다 먼저 부른다).
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 오류: Start 전·Release 뒤 NotReady,
    // 만들기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    // 만든 내용이다(아직 없으면 null — 시험·self-test).
    PreviewSceneSettings* Settings() const noexcept;

private:
    Result<SharedPtr<PreviewSceneSettings>> MakeSettings() noexcept;

    StartArgs args_{};
    SharedPtr<PreviewSceneSettings> settings_;
    // 탭에 놓은 요소다. wrap이 없으면 settings_와 같다.
    SharedPtr<ui::Element> content_;
    bool started_ = false;
};

// tab을 area에 id 탭으로 등록하고 아이콘을 단다. 여는 자리는 부른 쪽이 정한다. 오류: 할당 실패,
// DockManager::RegisterSpawner의 오류.
ROCKS_EDITORVIEWPORT_API Result<void>
RegisterPreviewSceneTab(Allocator& allocator, ui::DockManager& area, StringView id,
                        const SharedPtr<PreviewSceneTab>& tab) noexcept;

// viewport 툴바의 "Preview Scene Settings..."가 docks의 id 탭을 앞으로 가져오게 한다. docks는
// 약하게 잡는다. id는 viewport보다 오래 사는 글자다(탭 id 상수).
ROCKS_EDITORVIEWPORT_API void ConnectPreviewSceneTab(EditorPreviewViewport& viewport,
                                                     const SharedPtr<ui::DockManager>& docks,
                                                     StringView id) noexcept;

} // namespace rocks::editor
