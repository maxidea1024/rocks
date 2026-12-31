#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationEventEditing;
class AnimationEventTracks;
class AnimationTimelineRowSource;
class AnimationTimelineView;

// 이벤트의 명령이 쓰는 것이다(Docs/Design/AnimationComposition 13.16.7절). 포인터가 가리키는 것은
// 명령을 Release할 때까지 산다.
struct AnimationEventWorkspace {
    AnimationEventEditing* editing = nullptr;
    // 트랙 줄의 메뉴를 다는 곳이다.
    AnimationEventTracks* tracks = nullptr;
    // timeline이 보이는 소스다. 이벤트의 줄 말고 다른 줄도 있을 수 있다.
    AnimationTimelineRowSource* rows = nullptr;
    EditorPackageSet* packages = nullptr;
    SharedPtr<AnimationTimelineView> timeline{};
    SharedPtr<ui::TextShaper> shaper{};
    // 클립보드다. 없는 함수의 명령은 꺼진다.
    ui::Platform platform{};
    // 편집을 시작하지 못한 까닭이나 붙이며 바꾼 것이다(없어도 된다). 창을 닫아도 된다.
    Delegate<void(const Text&)> onNotice{};

    bool IsReady() const noexcept {
        return editing != nullptr && tracks != nullptr && rows != nullptr && packages != nullptr &&
               timeline && shaper;
    }
};

} // namespace rocks::editor
