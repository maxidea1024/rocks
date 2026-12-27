#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

struct AssetDragItem;

// items를 끄기 시작하는 응답이다(Docs/Design/RocksStrata 22.5절 ST8a5c). Asset Browser와 에셋
// 선택기가 같이 쓴다. 장식에는 하나면 name, 여럿이면 개수가 보인다. items가 비었거나 만들지 못하면
// 받지 않은 응답이다(실패는 Warning).
ui::PointerReply StartAssetDrag(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                Span<const AssetDragItem> items, StringView name) noexcept;

} // namespace rocks::editor
