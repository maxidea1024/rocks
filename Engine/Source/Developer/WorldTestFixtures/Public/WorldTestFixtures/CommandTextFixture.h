#pragma once

#include <Core/Containers/Array.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// Text 쓰기 명령(SetText)과 인스펙터 Text 칸 fixture다(Docs/Design/Localization 6.4절 "LZ5c1 구현
// 규칙"): 편집 Text 필드 둘(같은 객체 안 같은 id 복사본), Text 배열 원소, 편집할 수 없는 Text,
// Text가 아닌 편집 필드.
ROCKS_CLASS()
class CommandTextProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit CommandTextProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), lines(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Texts") Text label;
    ROCKS_PROPERTY(Edit, Category = "Texts") Text caption;
    ROCKS_PROPERTY(Edit, Category = "Texts") Array<Text> lines;
    ROCKS_PROPERTY(DisplayOnly, Category = "Texts") Text shownOnly;
    // Text가 아닌 편집 필드다(SetText의 형식 거부).
    ROCKS_PROPERTY(Edit, Category = "Texts") int32 count = 0;
};

} // namespace rocks::world_fixture
