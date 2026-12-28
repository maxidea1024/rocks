#pragma once

#include "../../Preview/AnimationPreviewMeshPicker.h"
#include "../AnimationBlendStatus.h"

#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 블렌드 창의 미리 보기에 보일 안내 글이다. 겹치면 위의 것을
// 보인다(Docs/Design/AnimationBlend 10.7.5절의 표).
enum class AnimationBlendPreviewMessage : uint8 {
    None,
    NoSkeleton,
    NoMesh,
    MeshFailed,
    // 문제가 있고 앞의 판이 돈다.
    LastValid,
    // 표본이 없고 도는 것이 없다.
    Empty,
    // 문제가 있고 도는 것이 없다.
    HasIssues,
    NotSaved,
    MissingAsset,
    // 편집을 미리 보기 에셋에 쓰지 못했다.
    UpdateFailed,
    PlayFailed,
    BaseFailed
};

// 글을 정하는 지금 상태다.
struct AnimationBlendPreviewStatus {
    AnimationPreviewMeshChoice mesh = AnimationPreviewMeshChoice::Waiting;
    // 메시의 로드가 끝났는데 메시가 없다.
    bool isMeshFailed = false;
    AnimationBlendState blend = AnimationBlendState::Ready;
    // 캐릭터가 블렌드의 자세를 보이고 있다.
    bool isShown = false;
    // 넣은 블렌드의 로드가 끝났는데 자세를 보이지 못한다.
    bool isPlayFailed = false;
    // 가산 블렌드인데 바탕 클립을 쓸 수 없다.
    bool isBaseFailed = false;
    UnshownEditsReason unshown = UnshownEditsReason::None;
    // 마지막 편집을 미리 보기 에셋에 쓰지 못했다.
    bool isUpdateFailed = false;
};

AnimationBlendPreviewMessage
ChooseAnimationBlendPreviewMessage(const AnimationBlendPreviewStatus& status) noexcept;

// None이면 빈 글이다.
Text AnimationBlendPreviewMessageText(AnimationBlendPreviewMessage message) noexcept;

// 화면 가운데에 보일지다. 거짓이면 위의 경고 띠다. 캐릭터가 없을 때만 가운데다.
constexpr bool IsCenterMessage(AnimationBlendPreviewMessage message) noexcept {
    return message == AnimationBlendPreviewMessage::NoSkeleton ||
           message == AnimationBlendPreviewMessage::NoMesh ||
           message == AnimationBlendPreviewMessage::MeshFailed;
}

} // namespace rocks::editor
