// "Information" 줄의 값 칸(Docs/Design/Terrain 9.8.5절).
#include "TerrainInformationLabel.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

TerrainInformationLabel::TerrainInformationLabel(Allocator& allocator) noexcept
    : ui::Frame(allocator), allocator_(allocator) {
}

TerrainInformationLabel::~TerrainInformationLabel() noexcept = default;

Result<void> TerrainInformationLabel::Initialize(const SharedPtr<ui::TextShaper>& shaper,
                                                 float fontSize,
                                                 Delegate<Text()>&& source) noexcept {
    const ui::FontStyle font{.typeface = ui::Typeface::Bold, .size = fontSize};
    auto label = ui::MakeStyledLabel(allocator_, shaper, ui::BlankIfEmpty(source.Execute()), font);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto made = SetStyleBrush(ui::StyleBrush::None());
    if (made) {
        made = TryAddChild(label.Value());
    }

    if (made) {
        text_.Bind(label.Value(), shaper, font, Move(source));
    }

    return made;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
