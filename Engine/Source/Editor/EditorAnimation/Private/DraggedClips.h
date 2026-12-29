#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

// 애니메이션 편집기들이 끌어 온 클립을 볼 때 함께 쓰는 것이다(Docs/Design/AnimationBlend 10.5.4절,
// Docs/Design/AnimationComposition 13.14.7절).
namespace rocks::editor {

class AssetDragOperation;

// 끄는 것 가운데 클립이 아닌 첫째의 번호다. 모두 클립이면 비어 있다. 에셋을 열지 않는다.
Optional<usize> FindDraggedNonClip(const AssetDragOperation& drag, TypeRegistry& types) noexcept;

// 논리 경로의 끝 이름이다.
Text NameOfLogicalPath(Allocator& allocator, StringView path) noexcept;

// 여럿(count)을 다룰 때는 까닭 앞에 어느 클립인지를 붙인다. 하나면 reason 그대로다.
Text NamedClipReason(usize count, Text&& name, Text&& reason) noexcept;

} // namespace rocks::editor
