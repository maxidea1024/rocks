#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderTypeRegistry.h>

// 열거한 셰이더 조합 하나를 컴파일 job으로 만든다. 라이브러리
// 쿠킹(Docs/Design/ShaderSystem 12.2.1절 SSD28)과 머티리얼 셰이더 통계(16.3절 SSD104)가 같은 job을
// 만들게 함께 쓴다.
namespace rocks::shader {

// 정의 값 문자열 byte 수(NUL 포함 — int32 최솟값 "-2147483648"보다 넉넉하다)다.
inline constexpr usize ShaderLibraryDefineValueBytes = 16;

// job 하나가 가리키는 정의 저장소다. 자기 배열을 가리키므로 만든 뒤 옮기지 않는다(Array를 미리
// 예약).
struct ShaderLibraryJobStorage {
    ShaderDefine defines[MaxShaderPermutationDimensions] = {};
    char values[MaxShaderPermutationDimensions][ShaderLibraryDefineValueBytes] = {};
    usize defineCount = 0;
    ContentHash signature{};
};

// plan의 job이다. 결과는 plan의 타입, format, registry, storage, materialSource를 빌린다.
// materialSource는 머티리얼 묶음의 생성 원문이다(엔진 셰이더는 빈 값). 머티리얼 job은 경고를 오류로
// 다루지 않는다(16.4절 SSD79). 오류: 퍼뮤테이션 도메인 위반.
Result<ShaderCompileJob> MakeShaderLibraryJob(const ShaderLibraryCombination& plan,
                                              const ShaderFormatSnapshot& format,
                                              const ShaderTypeRegistry& registry,
                                              StringView materialSource,
                                              ShaderLibraryJobStorage& storage) noexcept;

} // namespace rocks::shader
