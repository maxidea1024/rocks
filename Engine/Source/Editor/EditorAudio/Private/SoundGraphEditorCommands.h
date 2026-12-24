#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;
class SoundGraphEditorChecker;
class SoundGraphEditorPreferences;
class SoundPreviewPlayer;

// SoundGraph 편집기 창 명령 목록의 재료다.
struct SoundGraphEditorCommandArgs {
    // Strata.SoundGraphEditor 셋이다. 목록이 공유 소유로 쥔다.
    SharedPtr<ui::CommandSet> set;
    const ui::BindingManager* bindings = nullptr;
    WeakPtr<GraphCanvas> canvas{};
    // Home이 찾는 출력 노드 종류다(복사한다).
    Span<const Name> outputTypes{};
    // 재생기다. null이면 재생 명령과 분석기 명령을 잇지 않는다(Patch 창).
    SoundPreviewPlayer* player = nullptr;
    AssetId asset{};
    // 창의 자동 검사다. 재생 가능 여부와 Patch 노드 갱신이 쓴다.
    SoundGraphEditorChecker* checker = nullptr;
    // 편집기의 사용자 설정이다(Animate Wires, 보일 분석기).
    SoundGraphEditorPreferences* preferences = nullptr;
};

// 창 명령 목록을 만든다(Docs/Design/AudioSystem 3.60a.4절): Home, 연결선 모양, Animate
// Wires, 그리고 재생기가 있으면 Play·Stop·Toggle Playback과 분석기 보이기다. Refresh Patch Nodes는
// 늘 있다. 오류가 있는 그래프는 재생할 수 없고(재생 중인 소리는 계속된다), Play의 툴팁이 까닭을
// 말한다. 모든 명령은 캔버스에 열린 그래프가 있는 동안만 켜진다. 목록은 창보다 오래 살 수
// 있으므로(host 메뉴 문맥이 쥔다) 캔버스를 약하게 잡는다. 재생기, 검사기, 설정은 창이 그래프를 놓은
// 뒤에는 건드리지 않는다.
//
// 오류: set·bindings·checker·preferences·출력 종류가 없거나, 재생기가 있는데 asset이 null이면
// InvalidArgument, 셋에 없는 명령 NotFound, 할당 실패.
//
// 사용 예(창 Build):
//   auto list = MakeSoundGraphEditorCommandList(
//       allocator, {.set = set, .bindings = editor.bindings, .canvas =
//       WeakPtr<GraphCanvas>(canvas),
//                   .outputTypes = outputs, .player = &player, .asset = asset,
//                   .checker = &checker, .preferences = &preferences});
Result<SharedPtr<ui::CommandList>>
MakeSoundGraphEditorCommandList(Allocator& allocator,
                                const SoundGraphEditorCommandArgs& args) noexcept;

} // namespace rocks::editor
