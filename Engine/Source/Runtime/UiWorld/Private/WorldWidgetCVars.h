#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

namespace ui {

// 월드 위젯 CVar(`ui.world_widget_z_order` — Docs/Design/UiToolkit 53.11.4절 2항)를 등록한다.
// RegisterInputIconSettings가 함께 부른다(UiWorld의 한 등록 입구).
Result<void> RegisterWorldWidgetCVars(config::ConfigContext& context) noexcept;

} // namespace ui

} // namespace rocks
