#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Button;
class TextShaper;
struct ButtonStyle;

} // namespace rocks::ui

namespace rocks::editor {

// 메시 도구 화면의 단추 모양이다(UE SkeletalMeshModelingToolsStyle.cpp). 나뉜 단추는 왼쪽(Apply나
// Exit)과 오른쪽(More)이 틈 없이 맞닿는다.
enum class MeshToolButtonLook : uint8 {
    // 에셋에 적용하는 초록 단추다. 모서리 넷이 둥글다.
    Apply,
    // 나뉜 단추의 왼쪽이다.
    ApplySplit,
    ExitSplit,
    // 나뉜 단추의 오른쪽(메뉴를 여는 쪽)이다.
    MoreSplit,
    // 취소와 버리기다.
    Plain
};

ui::ButtonStyle MeshToolButtonStyle(MeshToolButtonLook look) noexcept;

// 글 단추를 만든다. 오류: 요소 만들기의 오류, 할당 실패.
Result<SharedPtr<ui::Button>> MakeMeshToolButton(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 MeshToolButtonLook look, const Text& label,
                                                 const Text& toolTip,
                                                 Delegate<void()>&& onClicked) noexcept;

} // namespace rocks::editor
