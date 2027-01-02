#pragma once

#include "ClipRetargetBatchScene.h"

#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.h>
#include <Core/Text/StringView.h>

// 컴포지션을 옮기는 시험이 함께 쓰는 에셋이다.
namespace rocks::clip_retarget_test {

// Walk와 Idle을 이어 붙인 Attack을 더한다. 두 클립도 만든다.
AnimationComposition* AddAttack(ClipRetargetBatchScene& scene) noexcept;

// 앞서 옮긴 Attack이다: 대상 뼈대를 쓰고, 배율이 OldRate이고, 클립이 없는 Attack_Dwarf.
void AddOldAttack(ClipRetargetBatchScene& scene) noexcept;

// composition의 첫 트랙과 세그먼트가 같은 트랙을 slot에 더한다.
void AddTrack(ClipRetargetBatchScene& scene, AnimationComposition& composition,
              StringView slot) noexcept;

// parent의 구성을 쓰고 from 대신 to를 쓰는 파생 컴포지션 name을 더한다.
AnimationComposition* AddChild(ClipRetargetBatchScene& scene, StringView name, StringView parent,
                               StringView from, StringView to) noexcept;

// skeleton의 group에 slot을 더한다. 없는 그룹은 만든다.
void AddSlot(ClipRetargetBatchScene& scene, Skeleton& skeleton, StringView group,
             StringView slot) noexcept;

} // namespace rocks::clip_retarget_test
