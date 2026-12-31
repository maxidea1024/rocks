#pragma once

#include "../../Preview/AnimationPreviewMeshPicker.h"
#include "../AnimationCompositionStatus.h"

#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 컴포지션 창의 미리 보기에 보일 안내 글이다. 겹치면 위의 것을
// 보인다(Docs/Design/AnimationComposition 13.15.8절).
enum class AnimationCompositionPreviewMessage : uint8 {
    None,
    NoSkeleton,
    NoMesh,
    MeshFailed,
    // 문제가 있고 앞의 판이 돈다.
    LastValid,
    // 세그먼트가 없고 도는 것이 없다.
    Empty,
    // 문제가 있고 도는 것이 없다.
    HasIssues,
    NotSaved,
    MissingAsset,
    // 편집을 미리 보기 에셋에 쓰지 못했다.
    UpdateFailed,
    PlayFailed
};

// 글을 정하는 지금 상태다.
struct AnimationCompositionPreviewStatus {
    AnimationPreviewMeshChoice mesh = AnimationPreviewMeshChoice::Waiting;
    // 메시의 로드가 끝났는데 메시가 없다.
    bool isMeshFailed = false;
    AnimationCompositionState composition = AnimationCompositionState::Ready;
    // 캐릭터가 컴포지션의 자세를 보이고 있다.
    bool isShown = false;
    // 에셋을 로드하거나 재생하지 못했다.
    bool isPlayFailed = false;
    UnshownEditsReason unshown = UnshownEditsReason::None;
    // 마지막 편집을 미리 보기 에셋에 쓰지 못했다.
    bool isUpdateFailed = false;
};

AnimationCompositionPreviewMessage
ChooseAnimationCompositionPreviewMessage(const AnimationCompositionPreviewStatus& status) noexcept;

// None이면 빈 글이다.
Text AnimationCompositionPreviewMessageText(AnimationCompositionPreviewMessage message) noexcept;

// 화면 가운데에 보일지다. 거짓이면 위의 경고 띠다. 캐릭터가 없을 때만 가운데다.
constexpr bool IsCenterMessage(AnimationCompositionPreviewMessage message) noexcept {
    return message == AnimationCompositionPreviewMessage::NoSkeleton ||
           message == AnimationCompositionPreviewMessage::NoMesh ||
           message == AnimationCompositionPreviewMessage::MeshFailed;
}

} // namespace rocks::editor
