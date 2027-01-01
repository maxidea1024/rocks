#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks {

class FoliageTypeEditing;

// 고른 식생 타입의 필드를 도구에 맞게 보인다(Docs/Design/Foliage 11.11절 "세부 정보" — UE
// FFoliageTypePaintingCustomization). 다시 적용하는 도구면 그 항목만 상자와 함께 보인다.
//
// 사용 예:
//   layouts[0] = {.type = TypeIdOf<FoliageType>(),
//                 .customize = Delegate<Result<void>(editor::InspectorLayoutBuilder&)>::CreateRaw(
//                     &layout, &FoliageTypeDetailsLayout::Customize)};
//   layout.Update(tool == FoliageToolKind::Reapply);   // 도구나 값이 바뀔 때마다
//
// 수명: editing을 빌린다. 이 배치를 쓰는 보기보다 오래 산다.
class FoliageTypeDetailsLayout {
public:
    explicit FoliageTypeDetailsLayout(FoliageTypeEditing& editing) noexcept : editing_(editing) {
    }

    Result<void> Customize(editor::InspectorLayoutBuilder& layout) noexcept;
    // 보일 행이 달라졌으면 다시 짓게 한다.
    void Update(bool isReapplying) noexcept;

private:
    Result<void> ShowReapplyFields(editor::InspectorLayoutBuilder& layout) noexcept;

    FoliageTypeEditing& editing_;
    editor::InspectorRefreshRequest refresh_;
    bool isReapplying_ = false;
    // 축마다의 크기를 보이는지다.
    bool showsScales_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
