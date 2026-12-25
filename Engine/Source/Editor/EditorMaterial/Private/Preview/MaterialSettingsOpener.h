#pragma once

#include <Core/Delegate.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 셸 설정에서 머티리얼 편집기의 절(MaterialEditorSettings)을 여는 함수다(Docs/Design/MaterialEditor
// 12.5c절 MED58). 실패한 까닭은 여는 쪽이 남긴다.
using MaterialSettingsOpener = Delegate<void(config::ConfigContext&)>;

} // namespace rocks::editor
