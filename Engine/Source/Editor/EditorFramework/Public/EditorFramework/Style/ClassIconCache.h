#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

// 화면 하나의 클래스 아이콘 기억이다(Docs/Design/RocksStrata 41장 41.4절 2·47.4.1절 2). TypeId마다
// ClassIcons::NameOf 결과를 기억해 행을 다시 묶을 때 사슬을 다시 오르지 않는다. 찾지 못한 타입은
// 기억하지 않는다(다음 행이 다시 찾는다 — 잠시의 실패를 굳히지 않는다). Warning은 한 번이다. 소유
// 스레드 전용이다.
//
// 사용 예:
//   ClassIconCache icons(allocator);
//   (void)icon->SetStyleBrush(ui::StyleBrush::Svg(icons.Find(types, item.type), size, color));
class ROCKS_EDITORFRAMEWORK_API ClassIconCache final {
public:
    explicit ClassIconCache(Allocator& allocator) noexcept;

    // type의 아이콘 키다. types가 null이거나 찾지 못하면 ClassIcons::Fallback()이다(처음 한 번
    // Warning).
    ui::VectorImageKey Find(TypeRegistry* types, TypeId type) noexcept;

private:
    ui::VectorImageKey Missing(StringView reason) noexcept;

    HashMap<TypeId, StringView> names_;
    bool warned_ = false;
};

} // namespace rocks::editor
