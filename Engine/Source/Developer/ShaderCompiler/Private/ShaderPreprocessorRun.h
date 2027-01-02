#pragma once

#include "ShaderPreprocessorOutput.h"

namespace rocks::shader::preprocess_detail {

// 전처리 한 번을 끝까지 돌린다. positions가 있으면 출력 토큰마다 위치를 적는다(경로는
// context.persistent에 있다). 실패하면 false이고 context.status에 있다.
bool RunPreprocessor(Context& context, StringView entryPath, Span<const ShaderDefine> defines,
                     ShaderSourceLayout layout, PreprocessedShader& out,
                     Array<OutputPosition>* positions) noexcept;

} // namespace rocks::shader::preprocess_detail
