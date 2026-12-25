#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <ShaderCompiler/ShaderBundleDropReason.h>
#include <ShaderCompiler/ShaderBundleShaderCount.h>
#include <ShaderCompiler/ShaderDiagnostics.h>

namespace rocks::shader {

// 개발 실행이 셰이더를 만들지 못한 머티리얼 묶음 하나다.
struct DevelopmentMaterialFailure {
    explicit DevelopmentMaterialFailure(Allocator& allocator) noexcept
        : formatId(allocator), diagnostics(allocator) {
    }

    String formatId;
    uint64 bundleId = 0;
    ShaderBundleDropReason reason = ShaderBundleDropReason::JobFailed;
    // 그 묶음의 컴파일러 진단이다(같은 것은 하나로 합쳤다). JobFailed가 아니면 비었다.
    Array<ShaderDiagnostic> diagnostics;
};

// 다시 만들기 한 번의 머티리얼 묶음별 결과다(Docs/Design/MaterialEditor 11.6절 MES13, 12.5절
// MED33): 빠진 묶음의 까닭과 컴파일한 묶음의 셰이더 수. 묶음 표(DevelopmentMaterialBundleTable)에
// 올린 뒤에는 바꾸지 않으므로 여러 스레드가 함께 읽는다.
//
// 사용 예(읽는 쪽 — 머티리얼 편집기):
//   const auto current = shader::DevelopmentMaterialBundles().Results();
//   if (current.results) {
//       const uint64 bundle = MaterialShaderBundleId(shaderSetId);
//       const DevelopmentMaterialFailure* failed = current.results->FindFailure(formatId, bundle);
//       const uint32 shaders = current.results->ShaderCount(formatId, bundle);
//   }
class ROCKS_SHADERCOMPILER_API DevelopmentMaterialResults final {
public:
    explicit DevelopmentMaterialResults(Allocator& allocator) noexcept
        : failures_(allocator), compiled_(allocator) {
    }

    DevelopmentMaterialResults(const DevelopmentMaterialResults&) = delete;
    DevelopmentMaterialResults& operator=(const DevelopmentMaterialResults&) = delete;

    // 실패 하나를 끝에 더한다(올리기 전에만). diagnostics는 옮겨 간다. 오류: 할당 실패.
    Result<void> AddFailure(StringView formatId, uint64 bundleId, ShaderBundleDropReason reason,
                            Array<ShaderDiagnostic>&& diagnostics) noexcept;

    // 형식 하나에서 컴파일한 묶음들의 셰이더 수를 더한다(올리기 전에만, 형식마다 한 번). counts는
    // 옮겨 간다. 오류: 할당 실패.
    Result<void> AddCompiled(StringView formatId, Array<ShaderBundleShaderCount>&& counts) noexcept;

    // (형식, 묶음 id)의 실패다(없으면 null). 이 객체가 사는 동안 유효하다.
    const DevelopmentMaterialFailure* FindFailure(StringView formatId,
                                                  uint64 bundleId) const noexcept;

    // (형식, 묶음 id)로 컴파일한 셰이더 수다. 컴파일하지 않았으면 0이다.
    uint32 ShaderCount(StringView formatId, uint64 bundleId) const noexcept;

    Span<const DevelopmentMaterialFailure> Failures() const noexcept {
        return failures_.View();
    }

private:
    struct CompiledFormat {
        explicit CompiledFormat(Allocator& allocator) noexcept
            : formatId(allocator), counts(allocator) {
        }

        String formatId;
        Array<ShaderBundleShaderCount> counts;
    };

    Array<DevelopmentMaterialFailure> failures_;
    Array<CompiledFormat> compiled_;
};

} // namespace rocks::shader
