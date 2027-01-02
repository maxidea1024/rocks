#pragma once

#include "TextureDetailsLayout.h"
#include "TextureEditorCommands.h"

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>

namespace rocks {

class Texture;

} // namespace rocks

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;
class Element;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class ShellExtensions;
class TextureEditorPreferences;
class TexturePreviewPanel;
struct PanelSelfCheckContext;

// 텍스처 편집기 창 하나를 지을 재료다(openSettings 밖은 모두 필수). editor는 host의 공장 인자,
// extensions는 세부 공장(Inspector), commandSet은 모듈의 명령 셋, preferences는 모든 창이 나누는
// 설정이다. 창 내용의 release까지 산다.
struct TextureEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    SharedPtr<ui::CommandSet> commandSet{};
    TextureEditorPreferences* preferences = nullptr;
    // 설정 화면을 연다(비우면 Advanced Settings가 꺼진다).
    const TextureSettingsOpener* openSettings = nullptr;
};

// 창을 열 때 켜는 채널이다(Docs/Design/TextureEditor.ko.md 1장 — UE InitTextureEditor): R·G·B는
// 켜고, 알파는 압축이 알파를 버리지 않으면 켠다. 노멀 맵·회색조·변위·알파·거리장 글꼴은 알파에
// 그림이 없거나 뜻이 달라 끈다. render target도 끈다 — 장면을 담은 대상의 알파는 덮은 정도가
// 아니라서 그림이 투명하게 보인다(UE도 같다).
uint32 InitialTextureChannels(const Texture& texture, bool isRenderTarget) noexcept;

// 텍스처 편집기 창 내용이다(Docs/Design/TextureEditor.ko.md 3장 — UE FTextureEditorToolkit). 독
// 영역 하나에 Viewport(TexturePreviewPanel, 탭 줄 숨김)와 Details(Inspector 세부 + Texture Info
// 범주)를 둔다. Release는 세부 내용과 화면을 놓는다(그 뒤 문서·명령·객체를 쓰지 않는다 —
// AssetEditorContent 계약). 소유 스레드 전용이다.
//
// 수명: 독 영역·탭 내용은 셸 창이 쥔다. 이 객체는 host가 쥔 release가 쥐고 release 뒤 부서진다.
//
// 사용 예(등록의 창 공장):
//   auto window = SharedPtr<TextureEditorWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { … }
//   // Docks()를 창 내용으로, Commands()를 요소 명령 목록으로 넘긴다
class TextureEditorWindow final {
public:
    explicit TextureEditorWindow(Allocator& allocator) noexcept;
    ~TextureEditorWindow() noexcept;

    TextureEditorWindow(const TextureEditorWindow&) = delete;
    TextureEditorWindow& operator=(const TextureEditorWindow&) = delete;

    // 탭 둘과 명령 목록을 짓는다. 오류: 재료가 모자람·대표 객체가 텍스처가 아님 InvalidArgument,
    // 세부 공장·글·독 영역의 오류(지은 세부 내용은 놓는다).
    Result<void> Build(const TextureEditorWindowArgs& args) noexcept;
    // 세부 내용과 화면을 놓는다(한 번 — 두 번째는 아무것도 하지 않는다).
    void Release() noexcept;

    // 이 창의 툴바 칸을 더한다(놓였으면 아무것도 더하지 않는다).
    Result<void> FillToolBar(ui::ToolBarBuilder& bar) noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    const SharedPtr<TexturePreviewPanel>& Panel() const noexcept {
        return panel_;
    }

    const SharedPtr<ui::Element>& Details() const noexcept {
        return details_.element;
    }

    const TextureDetailsLayout& DetailsLayout() const noexcept {
        return detailsLayout_;
    }

    // 셸 self-test 내용 검사다(7.4절): 탭 둘이 열려 있고 Viewport 탭 줄이 숨겨졌는지, context가
    // 프레임·캡처 함수를 주면 텍스처가 화면에 그려지는지 보고 캡처한다(2D TextureWindow.ppm, cube
    // TextureCubeWindow.ppm). 실패는 Error 로그와 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) const noexcept;

private:
    Result<void> BuildPanel(const TextureEditorWindowArgs& args) noexcept;
    Result<void> BuildDetails(const TextureEditorWindowArgs& args) noexcept;
    Result<void> BuildDocks() noexcept;
    bool SelfCheckImage(const PanelSelfCheckContext& context) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AssetEditorWindow* window_ = nullptr;
    // 세부 보기가 부른다 — 세부 내용보다 먼저 선언해 나중에 부순다.
    TextureDetailsLayout detailsLayout_{};
    // 세부 보기가 빌려 다시 지을 때마다 읽는다. 세부 내용보다 먼저 선언해 나중에 부순다.
    InspectorInstanceLayout detailsLayouts_[1]{};
    AssetDetailsContent details_{};
    SharedPtr<TexturePreviewPanel> panel_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::DockManager> docks_;
    TextureEditorPreferences* preferences_ = nullptr;
    bool showsReimport_ = false;
    bool released_ = false;
};

} // namespace rocks::editor
