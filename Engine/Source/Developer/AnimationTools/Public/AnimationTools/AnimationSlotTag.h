#pragma once

#include <Core/Text/StringView.h>

// 에셋이 쓰는 애니메이션 슬롯의 이름을 에셋 색인에 남기는 태그다(Docs/Design/AnimationComposition
// 13.17.5절). 슬롯의 이름을 바꾸거나 지우기 전에, 에셋을 열지 않고 쓰는 곳을 찾는다.
//
// 저장할 때마다 내용에서 새로 만든다. 쓰는 슬롯이 없어도 값이 NoAnimationSlotTagValue인 태그 하나를
// 쓴다. 그래서 태그가 하나도 없으면 이 태그보다 먼저 저장한 에셋이고, 쓰는지 알 수 없다. 이름은
// ASCII 대소문자를 가리지 않으므로 값은 NameTextEquals로 견준다.
//
// 사용 예:
//   for (const PackageTag& tag : entry.tags) {
//       if (tag.key.View() == AnimationSlotTagKey) {
//           isKnown = true;
//           isUsed = isUsed || NameTextEquals(tag.value.View(), slot);
//       }
//   }
namespace rocks {

// 컴포지션의 슬롯 트랙, 애니메이션 그래프의 슬롯 노드, 스켈레톤이 가진 슬롯이다.
inline constexpr StringView AnimationSlotTagKey = "Animation.Slot";
// 레벨이나 prefab에 저장한 컴포넌트의 슬롯 레이어다.
inline constexpr StringView AnimationSlotLayerTagKey = "Animation.SlotLayer";
// 읽을 수 없는 슬롯이 있는 에셋이다: 속성을 읽을 수 없는 슬롯 노드가 있는 애니메이션 그래프, 읽지
// 못한 기록이 있는 레벨이나 prefab. 값은 늘 "true"다.
inline constexpr StringView AnimationSlotUnreadableTagKey = "Animation.SlotUnreadable";
// 쓰는 슬롯이 없다. 빈 이름의 글과 같아 슬롯의 이름이 될 수 없다.
inline constexpr StringView NoAnimationSlotTagValue = "None";

} // namespace rocks
