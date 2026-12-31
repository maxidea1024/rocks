#pragma once

#include <Core/Containers/Span.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <ShaderCompiler/ShaderSourceTree.h>

// 엔진 플러그인의 셰이더 폴더를 원문 트리에 연결한다(Docs/Design/ShaderSystem 16.9절 SSD117·
// SSD118): `<엔진>/Plugins/…/<이름>/Shaders`가 `/Plugin/<이름>`이 된다. 엔진 셰이더를 컴파일하는
// 곳은 MountEngineShaderSources 바로 뒤에서 둘 가운데 하나를 부른다. 플러그인은 폴더를 두기만 하면
// 되고 따로 등록하지 않는다.
//
// 두 함수의 공통 규칙이다.
// - 고른 플러그인이 기술자의 `plugins`로 기대는 플러그인도 연결한다. `Shaders` 폴더가 없는
//   플러그인은 건너뛴다.
// - 연결하지 않은 플러그인의 파일을 include하면 원문 트리의 UnknownMount 오류다.
// - 실패하면 problem이 영어 이유이고, 앞서 연결한 폴더는 트리에 남는다(호출자는 그 트리를 버린다).
//   성공하면 problem은 비어 있다.
// - 오류: 기술자를 읽지 못함(PluginCatalog::TryDiscover와 같은 코드), 기대는 플러그인이 없음
//   NotFound, 이미 연결한 이름 AlreadyExists, 폴더를 연결할 수 없음(Shaders/Generated가 있음 등)
//   InvalidArgument, 할당 실패 OutOfMemory.
namespace rocks::shader {

// 켜진 플러그인을 연결한다. modules는 이 실행 파일의 모듈 표(ModuleLoader::Table)이고, 표에 모듈이
// 하나라도 든 플러그인이 켜진 것이다. 표가 비면 아무것도 읽지 않고 성공한다.
//   engineDirectory: 엔진 디렉터리 절대 경로(UTF-8, 끝 구분자 없이).
//
// 사용 예:
//   String problem(allocator);
//   if (!MountBuiltPluginShaderSources(tree, engine, loader.Table(), problem)) {
//       // problem.View()
//   }
ROCKS_SHADERCOMPILER_API Result<void> MountBuiltPluginShaderSources(ShaderSourceTree& tree,
                                                                    StringView engineDirectory,
                                                                    ModuleTable modules,
                                                                    String& problem) noexcept;

// virtualPaths 가운데 `/Plugin/<이름>/…`인 것의 플러그인을 연결한다. 사람이 파일을 골라 컴파일하는
// 도구(shader-compile)가 쓴다: 그 플러그인의 모듈이 이 실행 파일에 없어도 된다. 다른 루트의 경로는
// 건너뛰고, 그런 경로뿐이면 아무것도 읽지 않고 성공한다. 이름이 없는 플러그인이면 NotFound다.
ROCKS_SHADERCOMPILER_API Result<void>
MountPluginShaderSourcesOf(ShaderSourceTree& tree, StringView engineDirectory,
                           Span<const StringView> virtualPaths, String& problem) noexcept;

} // namespace rocks::shader
