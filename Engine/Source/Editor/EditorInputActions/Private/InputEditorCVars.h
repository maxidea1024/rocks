#pragma once

#include <Core/Result.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 입력 편집기의 CVar를 올린다. 모듈의 RegisterSettings가 부른다. 오류: 등록의 오류.
Result<void> RegisterInputEditorCVars(config::ConfigContext& context) noexcept;

// 매핑 이름이 겹치는지 검사할지다(input.editor.validate_mapping_names). 설정 문맥이 없으면
// 기본값(참)이다.
bool ValidatesMappingNames() noexcept;

} // namespace rocks::editor
