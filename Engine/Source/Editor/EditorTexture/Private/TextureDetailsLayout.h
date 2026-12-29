#pragma once

#include "RenderTargetMemoryRow.h"

#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Texture/TextureEnums.h>

namespace rocks::editor {

class TexturePreviewPanel;

// 세부 탭 맨 위 "Texture Info" 범주다(Docs/Design/TextureEditor.ko.md 3장 4 — UE
// FTextureEditorToolkit::PopulateQuickInfo). 읽기 전용 행 여섯: 가져온 크기, 보이는 크기, 형식, mip
// 수, GPU 크기, 원본 형식. 보이는 값은 지금 데스크톱 프로필의 쿠킹 결과이고, 아직 모르면
// "Compiling"이다. render target은 원본이 없어 가져온 크기와 원본 형식 행이 없고, 큰 대상이면
// 메모리 경고 줄이 맨 위에 있다(RenderTargetMemoryRow).
//
// 사용 예:
//   layout.Attach(*panel);
//   const InspectorInstanceLayout layouts[] = {layout.MakeLayout()};
//   args.instanceLayouts = layouts;          // 세부를 만드는 동안만 읽는다
//   ...
//   layout.Refresh();                        // 텍스처 정보가 바뀐 뒤
//
// 수명: 세부 보기가 놓일 때까지 산다(보기가 이 객체를 부른다). UI 스레드 전용이다.
class TextureDetailsLayout final {
public:
    TextureDetailsLayout() noexcept = default;

    TextureDetailsLayout(const TextureDetailsLayout&) = delete;
    TextureDetailsLayout& operator=(const TextureDetailsLayout&) = delete;

    // 정보를 읽을 화면이다(Detach까지 산다).
    void Attach(const TexturePreviewPanel& panel) noexcept {
        panel_ = &panel;
    }

    void Detach() noexcept {
        panel_ = nullptr;
    }

    // 세부 보기에 걸 배치다(이 객체를 가리킨다).
    InspectorInstanceLayout MakeLayout() noexcept;
    // 행을 다시 짓게 한다(보기가 없으면 아무 일도 없다).
    void Refresh() const noexcept {
        refresh_.Request();
    }

    // 정보 행이다.
    enum class Row : uint8 {
        ImportedSize,
        DisplayedSize,
        Format,
        Mips,
        ResourceSize,
        SourceFormat
    };

    // 행 하나의 값이다(시험).
    Text ValueOf(Row row) const noexcept;
    // 마지막으로 지은 대상에 이 행이 있는지다.
    bool ShowsRow(Row row) const noexcept;

private:
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    // 가져온 원본의 크기·형식과 render target인지를 읽어 둔다.
    void ReadSource(InspectorLayoutBuilder& layout) noexcept;

    const TexturePreviewPanel* panel_ = nullptr;
    // 마지막 짓기의 위젯 재료와 다시 짓기 요청이다(짓기마다 새로 읽는다).
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    // 원본이다(없으면 형식이 Invalid).
    TextureSourceFormat sourceFormat_ = TextureSourceFormat::Invalid;
    uint32 sourceWidth_ = 0;
    uint32 sourceHeight_ = 0;
    uint32 sourceSlices_ = 1;
    bool isRenderTarget_ = false;
    RenderTargetMemoryRow memoryRow_;
};

} // namespace rocks::editor
