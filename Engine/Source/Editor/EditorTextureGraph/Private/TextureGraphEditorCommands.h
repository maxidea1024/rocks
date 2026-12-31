#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class TextureGraphPreviews;

// 텍스처 그래프 편집기 창 명령 목록의 재료다.
struct TextureGraphEditorCommandArgs {
    // Strata.TextureGraphEditor 셋이다. 목록이 공유 소유로 쥔다.
    SharedPtr<ui::CommandSet> set;
    const ui::BindingManager* bindings = nullptr;
    WeakPtr<GraphCanvas> canvas{};
    WeakPtr<TextureGraphPreviews> previews{};
    // Home이 찾는 출력 노드 종류다.
    Name outputType{};
    // 내보내기 창을 연다. 캔버스에 열린 그래프가 있는 동안만 부른다.
    Delegate<void()> exportTextures{};
};

// 창 명령 목록을 만든다(Docs/Design/TextureGraph.ko.md 7.1절): Export Textures, Home, 연결선 모양,
// Tile Preview, 채널, Auto Update, Update다. 목록은 창보다 오래 살 수 있으므로(host 메뉴 문맥이
// 쥔다) 캔버스와 미리보기를 약하게 잡고, 창이 그래프를 놓은 뒤에는 모두 꺼진다.
//
// 오류: 재료가 모자람 InvalidArgument, 셋에 없는 명령 NotFound, 할당 실패.
Result<SharedPtr<ui::CommandList>>
MakeTextureGraphEditorCommandList(Allocator& allocator,
                                  TextureGraphEditorCommandArgs&& args) noexcept;

} // namespace rocks::editor
