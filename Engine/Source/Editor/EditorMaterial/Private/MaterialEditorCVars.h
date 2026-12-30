#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 머티리얼 편집기 CVar다(Docs/Design/MaterialEditor 15.5b·15.5c절). EditorMaterial 모듈이 설정을
// 올릴 때 함께 올린다. 다시 불러도 된다. 오류: 영역이나 변수 등록의 오류.
Result<void> RegisterMaterialEditorCVars(config::ConfigContext& context) noexcept;

// Platform Stats가 볼 파생 인스턴스의 한도다. 설정 문맥이 없으면 한도가 없다.
usize MaxMaterialDerivedInstances() noexcept;

// 인스턴스 창이 텍스처 줄을 검사하는가다(15.5c절). 설정 문맥이 없으면 참이다.
bool ChecksMaterialInstanceTextures() noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
