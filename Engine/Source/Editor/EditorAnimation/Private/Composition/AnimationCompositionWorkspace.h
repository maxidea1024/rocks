#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCompositionEdits;
class AnimationCompositionPreview;
class AnimationCompositionTracks;
class AnimationCurveEditing;
class AnimationCurveTracks;
class AnimationEventEditing;
class AnimationEventTracks;
class AnimationTimelineRowSource;
class AnimationTimelineView;

// 컴포지션 창의 명령과 끌어 놓기가 함께 쓰는 것이다(Docs/Design/AnimationComposition 13.14.6절).
// 창이 채워 빌려 준다. 포인터가 가리키는 것은 쓰는 쪽을 Release할 때까지 산다.
struct AnimationCompositionWorkspace {
    AnimationCompositionEdits* edits = nullptr;
    // 슬롯 줄의 메뉴를 다는 곳이다. 줄과 항목은 rows에서 찾는다.
    AnimationCompositionTracks* tracks = nullptr;
    // 이벤트의 명령이 쓰는 것이다. edits와 같은 에셋을 고친다.
    AnimationEventEditing* eventEditing = nullptr;
    AnimationEventTracks* eventTracks = nullptr;
    // 커브의 명령이 쓰는 것이다. edits와 같은 에셋을 고친다.
    AnimationCurveEditing* curveEditing = nullptr;
    AnimationCurveTracks* curveTracks = nullptr;
    // timeline이 보이는 소스다.
    AnimationTimelineRowSource* rows = nullptr;
    EditorPackageSet* packages = nullptr;
    SharedPtr<AnimationTimelineView> timeline{};
    // 줄의 Preview Slot이 고치는 것이다. 없으면 그 항목이 없다.
    WeakPtr<AnimationCompositionPreview> preview{};
    SharedPtr<ui::TextShaper> shaper{};
    // 클립보드다. 없는 함수의 명령은 꺼진다.
    ui::Platform platform{};
    // 편집을 시작하지 못한 까닭이다(없어도 된다). 편집의 실패는 edits가 알린다.
    Delegate<void(const Text&)> onNotice{};
    // Slot Manager 탭을 열고 그 슬롯을 고른다. None이면 열기만 한다. 없으면 그 항목이 없다.
    Delegate<void(Name)> openSlotManager{};

    bool IsReady() const noexcept {
        return edits != nullptr && tracks != nullptr && eventEditing != nullptr &&
               eventTracks != nullptr && curveEditing != nullptr && curveTracks != nullptr &&
               rows != nullptr && packages != nullptr && timeline && shaper;
    }
};

} // namespace rocks::editor
