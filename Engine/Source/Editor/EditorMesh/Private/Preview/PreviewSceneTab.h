#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class EditorCommands;
class EditorViewportModuleApi;
class MeshPreview;
class PreviewSceneSettings;

// 메시 창의 Preview Scene Settings 탭이다(Docs/Design/MeshEditor 13.7절 1): 탭을 처음 열 때 내용을
// 만들고, 탭을 닫아도 창이 살아 있는 동안 같은 내용을 쥔다. 창과 탭 생성기가 함께 쥔다. UI 스레드
// 전용이다.
//
// 사용 예(창의 탭 생성기):
//   auto content = previewTab->Content();
class PreviewSceneTab final {
public:
    // 포인터 재료는 Release까지 산다. preview는 이 창의 미리보기다(값을 끄는 동안 따라간다).
    // settings·commands·preview는 없어도 된다.
    struct StartArgs {
        EditorViewportModuleApi* viewports = nullptr;
        config::ConfigContext* settings = nullptr;
        const EditorCommands* commands = nullptr;
        const MeshPreview* preview = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
    };

    PreviewSceneTab() noexcept;
    ~PreviewSceneTab() noexcept;

    PreviewSceneTab(const PreviewSceneTab&) = delete;
    PreviewSceneTab& operator=(const PreviewSceneTab&) = delete;

    // 오류: viewports·셰이퍼가 없음 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(const StartArgs& args) noexcept;
    // 내용이 설정과 미리보기 장면을 놓게 한다(미리보기보다 먼저 부른다).
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 오류: Start 전·Release 뒤 NotReady,
    // 만들기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 만든 내용이다(아직 없으면 null — 시험·self-test).
    PreviewSceneSettings* Settings() const noexcept;

private:
    StartArgs args_{};
    SharedPtr<PreviewSceneSettings> settings_;
    bool started_ = false;
};

} // namespace rocks::editor
