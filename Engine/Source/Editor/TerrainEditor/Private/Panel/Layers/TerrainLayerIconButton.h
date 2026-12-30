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

// 지형 패널의 목록에 있는 그림만 있는 단추를 만든다(Docs/Design/Terrain 8.10.5절). 오류: 할당 실패,
// 툴팁의 셰이핑 오류.
Result<SharedPtr<ui::Button>> MakeTerrainLayerIconButton(Allocator& allocator,
                                                         const SharedPtr<ui::TextShaper>& shaper,
                                                         ui::VectorImageKey icon,
                                                         const Text& toolTip) noexcept;

// MakeTerrainLayerIconButton이 만든 단추의 그림을 바꾼다. 꺼진 상태는 opacity를 낮춰 보인다. 다른
// 단추면 InvalidArgument다.
Result<void> SetTerrainLayerButtonIcon(ui::Button& button, ui::VectorImageKey icon,
                                       float opacity = 1.0f) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
