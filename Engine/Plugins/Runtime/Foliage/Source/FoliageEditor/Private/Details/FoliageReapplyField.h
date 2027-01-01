#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Foliage/FoliageType.h>

namespace rocks {

// 다시 적용할 때 보이는 필드 하나다(Docs/Design/Foliage 11.11절 "세부 정보"의 표).
struct FoliageReapplyField {
    // FoliageType의 필드다.
    StringView field;
    // 켜면 이 필드를 다시 적용하는 값과 그 이름이다.
    StringView flagName;
    bool FoliageType::* flag = nullptr;
    // 행 앞에 상자를 둔다. 아니면 다른 행의 상자를 따라 켜지고 꺼진다.
    bool hasCheck = true;
    // 크기를 다시 정할 때만 보인다.
    bool needsScaling = false;
};

// 다시 적용할 때 보이는 필드 모두다.
Span<const FoliageReapplyField> FoliageReapplyFields() noexcept;

// 놓을 때만 쓰는 필드라 다시 적용할 때 감추는 것이다.
Span<const StringView> FoliagePaintOnlyFields() noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
