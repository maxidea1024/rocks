#pragma once

#include "../Preview/PlantPreview.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class CommandList;
class DockManager;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportModuleApi;
class PreviewSceneTab;
struct AssetEditorArgs;
struct PanelSelfCheckContext;

} // namespace rocks::editor

namespace rocks::plant {

// 식물을 미리 보이는 편집기 창의 바탕이다: 그래프 편집기와 인스턴스 편집기가 나눠 쓴다
// (Docs/Design/Foliage 21.3, 21.9절). 등록은 이것으로 프레임마다 창을 갱신한다. UI 스레드 전용이다.
class PlantEditorWindow {
public:
    virtual ~PlantEditorWindow() noexcept;

    PlantEditorWindow(const PlantEditorWindow&) = delete;
    PlantEditorWindow& operator=(const PlantEditorWindow&) = delete;

    // 밀린 계산과 화면을 갱신한다(셸 프레임마다).
    virtual void Update() noexcept = 0;
    virtual bool NeedsFrames() const noexcept = 0;

    // 셸 self-test의 내용 검사다. 실패는 Error 로그와 거짓이다. 문서는 바꾸지 않는다.
    virtual bool SelfCheck(const editor::PanelSelfCheckContext& context) noexcept = 0;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    const PlantPreview& Preview() const noexcept {
        return preview_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 색의 양 끝을 정한다. least가 most보다 크지 않아야 한다.
    void SetValueRange(const PlantValueRange& range) noexcept;

protected:
    explicit PlantEditorWindow(Allocator& allocator) noexcept;

    // area에 Preview Scene Settings 탭을 더한다. 처음에는 닫혀 있고 beside 옆에 열린다. viewports가
    // 없으면 아무것도 하지 않는다. 오류: 탭 만들기와 등록의 오류.
    Result<void> BuildPreviewScene(const editor::AssetEditorArgs& editor,
                                   editor::EditorViewportModuleApi* viewports,
                                   ui::DockManager& area, StringView tab,
                                   StringView beside) noexcept;
    // docks_를 둔 뒤에 부른다.
    void ConnectPreviewScene(StringView tab) noexcept;
    void ReleasePreview() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<ui::CommandList> commands_;
    PlantPreview preview_;

private:
    SharedPtr<editor::PreviewSceneTab> previewScene_;
};

} // namespace rocks::plant
