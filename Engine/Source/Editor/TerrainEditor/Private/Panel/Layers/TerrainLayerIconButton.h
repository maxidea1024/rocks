#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

class Allocator;

namespace ui {

class Button;
class TextShaper;

} // namespace ui

// Target Layers의 그림만 있는 단추를 만든다(Docs/Design/Terrain 8.10.5절). 오류: 할당 실패, 툴팁의
// 셰이핑 오류.
Result<SharedPtr<ui::Button>> MakeTerrainLayerIconButton(Allocator& allocator,
                                                         const SharedPtr<ui::TextShaper>& shaper,
                                                         ui::VectorImageKey icon,
                                                         const Text& toolTip) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
