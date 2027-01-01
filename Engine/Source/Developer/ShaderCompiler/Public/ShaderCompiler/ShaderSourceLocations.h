#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <ShaderCompiler/ShaderPreprocessor.h>

// 컴파일러 진단의 위치를 원래 파일·줄·열로 되돌린다(Docs/Design/ShaderSystem 16.10절 SSD125, UE
// RemapErrors 대응). Compact 꼴로 컴파일한 셰이더의 진단은 CompactShaderSourcePath와 그 글의
// 줄·열을 말한다. 같은 입력을 두 꼴로 다시 전처리하면 토큰의 순서와 수가 같으므로, Compact의 토큰과
// 같은 번호인 SourceLines의 토큰이 원래 자리다. 표는 진단이 있을 때만 만든다.
//
// - 바꾸는 꼴: <경로>(<줄>), <경로>(<줄>,<열>), <경로>(<줄>,<열>-<열>), <경로>:<줄>,
//   <경로>:<줄>:<열>. 한 줄에 여럿이면 모두 바꾼다.
// - 토큰의 처음이 아닌 열은 그 앞에서 시작하는 가장 가까운 토큰에서 떨어진 만큼을 더한다.
// - 글의 끝보다 뒤인 위치는 마지막 토큰의 다음 줄이다.
// - 도구가 붙이는 원문 줄과 '^' 줄은 그대로 둔다.
// - 바꾸지 못한 위치가 있으면 그 까닭을 진단 끝에 한 줄로 적는다.
//
// 사용 예:
//   if (HasCompactShaderLocations(diagnostics.View())) {
//       ShaderLocationSource source;
//       source.tree = &tree;
//       source.entryPath = "/Engine/Private/Sample.rsf";
//       source.defines = defines.Defines();
//       source.textHash = compiledTextHash;
//       (void)RestoreShaderLocations(source, diagnostics);
//   }
//
// 스레드: 전역 상태가 없다.
namespace rocks::shader {

// 진단이 나온 전처리의 입력이다(PreprocessShader에 준 것과 같아야 한다). 빌린 값이다.
struct ShaderLocationSource {
    const ShaderSourceTree* tree = nullptr;
    StringView entryPath;
    Span<const ShaderDefine> defines;
    Span<const ShaderGeneratedInclude> generated;
    ShaderPreprocessLimits limits;
    // 컴파일한 Compact 글의 해시다. 다시 만든 글이 이와 다르면(그사이 파일이 바뀜) 위치를 바꾸지
    // 않는다.
    ContentHash textHash{};
    // 컴파일에 쓴 원문 캐시다. 주면 그사이 파일을 고쳤어도 컴파일한 글의 위치가 나온다.
    ShaderSourceCache* cache = nullptr;
};

// diagnostics에 되돌릴 위치가 있는가.
ROCKS_SHADERCOMPILER_API bool HasCompactShaderLocations(StringView diagnostics) noexcept;

// diagnostics 안의 위치를 되돌린다. 되돌릴 위치가 없으면 아무것도 하지 않는다. 오류: tree가 없으면
// InvalidArgument, 할당 실패 OutOfMemory(diagnostics는 그대로다). 다시 전처리하지 못하거나 글이
// 달라졌으면 성공이고 진단 끝에 그 사실이 남는다.
ROCKS_SHADERCOMPILER_API Result<void> RestoreShaderLocations(const ShaderLocationSource& source,
                                                             String& diagnostics) noexcept;

} // namespace rocks::shader
