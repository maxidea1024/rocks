#pragma once

#include <Core/Memory/Allocator.h>
#include <Font/PrebakedFontImportOptions.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::editor {

// Bake Settings 창의 속성 격자가 고치는 굽기 설정이다(Docs/Design/Font 17.6절). 창이 자기
// Registry에 하나를 만들고, Bake를 누르면 이 값을 임포트 옵션으로 넘긴다. 저장하지 않는다. 옵션
// struct가 객체가 아니라 격자에 바로 줄 수 없어 이 객체가 담는다.
ROCKS_CLASS()
class FontBakeSettings final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit FontBakeSettings(Allocator& allocator) noexcept : options(allocator) {
    }

    // 올린 멤버는 자기 Category에 선다.
    ROCKS_PROPERTY(Edit, Category = "Settings", FlattenStruct) PrebakedFontImportOptions options;
};

} // namespace rocks::editor
