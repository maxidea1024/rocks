#pragma once

#include "../../Preview/AnimationPreviewMeshPicker.h"

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 미리 보기가 rig를 푸는지다. viewport의 테두리 색이 된다(Docs/Design/IkRig 6.8절).
enum class IkRigPreviewHealth : uint8 {
    // 문제가 없다. 테두리도 없다.
    Ready,
    // 풀지만 잘못이 있다. 노랑이다.
    HasIssues,
    // 메시나 도는 솔버가 없다. 빨강이다.
    CannotSolve
};

// viewport의 안내 글이다.
enum class IkRigPreviewMessage : uint8 {
    None,
    NoMesh,
    MeshFailed,
    NoSolvers,
    // 솔버가 있지만 이 메시에서 도는 것이 없다.
    NoRunningSolver,
    PlayFailed
};

// 정하는 데 쓰는 지금 상태다.
struct IkRigPreviewStatus {
    AnimationPreviewMeshChoice mesh = AnimationPreviewMeshChoice::Waiting;
    // 메시의 로드가 끝났는데 메시가 없다.
    bool isMeshFailed = false;
    // 에셋에 솔버가 있다.
    bool hasSolvers = false;
    // 메시에 연결한 결과를 안다. 로드하는 동안에는 거짓이다.
    bool isBound = false;
    // 연결한 솔버 가운데 도는 것이 있다.
    bool hasRunningSolver = false;
    bool hasIssues = false;
    // 고른 애니메이션을 보이지 못한다.
    bool isPlayFailed = false;
};

IkRigPreviewMessage ChooseIkRigPreviewMessage(const IkRigPreviewStatus& status) noexcept;
IkRigPreviewHealth FindIkRigPreviewHealth(const IkRigPreviewStatus& status) noexcept;

// None이면 빈 글이다.
Text IkRigPreviewMessageText(IkRigPreviewMessage message) noexcept;

// 화면 가운데에 보일지다. 거짓이면 위의 경고 띠다. 캐릭터가 없을 때만 가운데다.
constexpr bool IsCenterMessage(IkRigPreviewMessage message) noexcept {
    return message == IkRigPreviewMessage::NoMesh || message == IkRigPreviewMessage::MeshFailed;
}

} // namespace rocks::editor
