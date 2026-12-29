#pragma once

#include "../../Preview/AnimationPreviewMeshPicker.h"
#include "AnimationGraphOuterState.h"

#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 그래프 창의 미리 보기에 보일 안내 글이다. 겹치면 위의 것을 보인다(Docs/Design/AnimationGraph
// 23.6, 27.5절의 표).
enum class AnimationGraphPreviewMessage : uint8 {
    None,
    NoSkeleton,
    NoMesh,
    MeshFailed,
    // 오류가 있고 앞의 그래프가 돈다.
    LastValid,
    // 오류가 있고 도는 것이 없다.
    GraphErrors,
    NotSaved,
    MissingAsset,
    // 바깥 그래프 안에서 재생할 수 없어 이 그래프만 재생한다.
    OuterUnreadable,
    OuterErrors,
    NoOuterLayer,
    OuterRecursive,
    // 바깥 그래프의 Layer 노드가 이 그래프를 받지 않았다.
    OuterRejected,
    NotPostProcess,
    PlayFailed
};

// 글을 정하는 지금 상태다.
struct AnimationGraphPreviewStatus {
    AnimationPreviewMeshChoice mesh = AnimationPreviewMeshChoice::Waiting;
    // 메시의 로드가 끝났는데 메시가 없다.
    bool isMeshFailed = false;
    // 마지막 검사에 오류가 있다.
    bool hasErrors = false;
    bool isPlaying = false;
    // 넣은 그래프의 로드가 끝났는데 돌지 않는다.
    bool isPlayFailed = false;
    // 후처리로 재생하는데 입력 pose가 하나가 아니다.
    bool hasWrongInputs = false;
    UnshownEditsReason unshown = UnshownEditsReason::None;
    AnimationGraphOuterState outer = AnimationGraphOuterState::Alone;
    // Ready인데 지금 판을 바깥 그래프가 받지 않았다.
    bool isOuterRejected = false;
};

// 바깥 그래프에 관한 글에 넣는 것이다.
struct AnimationGraphOuterNames {
    // 바깥 그래프의 이름이다.
    Text graph;
    // Layer의 경로다. 고르지 않았으면 비어 있다.
    Text layer;
    // 받지 않은 까닭이다. OuterRejected에만 쓴다.
    Text reason;
};

AnimationGraphPreviewMessage
ChooseAnimationGraphPreviewMessage(const AnimationGraphPreviewStatus& status) noexcept;

// None이면 빈 글이다. names는 NamesOuterGraph인 글에만 쓴다.
Text AnimationGraphPreviewMessageText(AnimationGraphPreviewMessage message,
                                      const AnimationGraphOuterNames& names = {}) noexcept;

// 글에 바깥 그래프의 이름이 들어가는지다. message가 같아도 글이 달라질 수 있다.
constexpr bool NamesOuterGraph(AnimationGraphPreviewMessage message) noexcept {
    return message == AnimationGraphPreviewMessage::OuterUnreadable ||
           message == AnimationGraphPreviewMessage::OuterErrors ||
           message == AnimationGraphPreviewMessage::NoOuterLayer ||
           message == AnimationGraphPreviewMessage::OuterRecursive ||
           message == AnimationGraphPreviewMessage::OuterRejected;
}

// 화면 가운데에 보일지다. 거짓이면 위의 경고 띠다. 캐릭터가 없을 때만 가운데다.
constexpr bool IsCenterMessage(AnimationGraphPreviewMessage message) noexcept {
    return message == AnimationGraphPreviewMessage::NoSkeleton ||
           message == AnimationGraphPreviewMessage::NoMesh ||
           message == AnimationGraphPreviewMessage::MeshFailed;
}

} // namespace rocks::editor
