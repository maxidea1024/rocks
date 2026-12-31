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

class AnimationCurveEditing;
class AnimationCurveTracks;
class AnimationTimelineRowSource;
class AnimationTimelineView;

// 커브의 명령이 쓰는 것이다(Docs/Design/AnimationComposition 13.16.9절). 포인터가 가리키는 것은
// 명령을 Release할 때까지 산다.
struct AnimationCurveWorkspace {
    AnimationCurveEditing* editing = nullptr;
    // 커브 줄의 메뉴를 다는 곳이다.
    AnimationCurveTracks* tracks = nullptr;
    // timeline이 보이는 소스다. 커브의 줄 말고 다른 줄도 있을 수 있다.
    AnimationTimelineRowSource* rows = nullptr;
    EditorPackageSet* packages = nullptr;
    SharedPtr<AnimationTimelineView> timeline{};
    SharedPtr<ui::TextShaper> shaper{};
    // 이름을 고르는 칸의 클립보드다.
    ui::Platform platform{};
    // 번호의 커브를 Curve Editor에서 연다. 없으면 Edit Curve가 없다.
    Delegate<void(uint32)> editCurve{};
    // 편집을 시작하지 못한 까닭이다(없어도 된다). 창을 닫아도 된다.
    Delegate<void(const Text&)> onNotice{};

    bool IsReady() const noexcept {
        return editing != nullptr && tracks != nullptr && rows != nullptr && packages != nullptr &&
               timeline && shaper;
    }
};

} // namespace rocks::editor
