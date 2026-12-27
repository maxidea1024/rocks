#pragma once

#include <Core/Text/StringView.h>

// 머티리얼 인스턴스의 색인 태그다(Docs/Design/MaterialEditor 15.5a절). 저장할 때 MaterialInstance
// 태그 hook이 남기고, 편집기가 인스턴스를 열지 않고 부모로 자식을 찾을 때 읽는다. 강한 참조에는
// 부모가 아닌 것(덮은 머티리얼 등)도 있어 참조만으로는 가릴 수 없다.
//
// 사용 예(색인에서 부모 읽기):
//   for (const PackageTag& tag : entry.tags) {
//       if (tag.key.View() == MaterialParentTagKey) { auto id = TryParseGuid(tag.value.View()); }
//   }
namespace rocks {

// 값은 부모 에셋 id의 글이다(Guid). 부모가 없으면 빈 id다. 이 태그가 생기기 전에 저장한 파일에는
// 태그가 없다.
inline constexpr StringView MaterialParentTagKey = "Material.Parent";

} // namespace rocks
