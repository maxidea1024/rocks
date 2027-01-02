#pragma once

#include <Core/Text/StringView.h>

// 파생 컴포지션의 부모와 바꿀 클립을 에셋 색인에 남기는 태그다(Docs/Design/AnimationComposition
// 14.3절). 자식의 파일에는 부모의 클립이 적히지 않으므로, 쿠커가 이 태그와 부모의 색인 항목으로
// 함께 쿠킹할 에셋을 구한다. 값은 모두 에셋 id다(AssetTagSink::AddAsset). 부모가 없으면 쓰지
// 않는다.
namespace rocks {

// 부모 컴포지션이다.
inline constexpr StringView ChildCompositionParentTagKey = "Animation.CompositionParent";
// 바꾸기 하나는 태그 둘이다. 뒤에 붙은 번호가 같은 것이 짝이다(예: "….CompositionSource.0"과
// "….CompositionTarget.0").
inline constexpr StringView ChildCompositionSourceTagPrefix = "Animation.CompositionSource.";
inline constexpr StringView ChildCompositionTargetTagPrefix = "Animation.CompositionTarget.";

} // namespace rocks
