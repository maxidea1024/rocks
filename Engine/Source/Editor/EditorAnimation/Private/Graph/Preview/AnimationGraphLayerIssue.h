#pragma once

#include "AnimationGraphLayerPlace.h"

#include <AnimationGraph/AnimationLayerResult.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 고른 그래프가 Layer 노드에 들어가지 못한 까닭이다(Docs/Design/AnimationGraph 27.4절).
struct AnimationGraphLayerIssue {
    AnimationGraphLayerPlace place;
    AssetId graph{};
    // 거짓이면 노드에 맞지 않은 것이다.
    bool isLoadFailed = false;
    AnimationLayerStatus status = AnimationLayerStatus::Accepted;
    // 맞지 않은 것뿐이면 None이다.
    ErrorCode error = ErrorCode::None;
    // 맞지 않은 파라미터나 입력이다. 문서의 pool 것이다.
    Name name{};

    bool operator==(const AnimationGraphLayerIssue&) const noexcept = default;
};

// 줄과 창 알림에 보일 글이다("AG_Rifle does not have the parameter Recoil that this node sets").
Text AnimationGraphLayerIssueText(EditorPackageSet& packages, const AnimationGraphLayerIssue& issue,
                                  Allocator& allocator) noexcept;

} // namespace rocks::editor
