#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <ShaderCompiler/ShaderBundleDropReason.h>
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

// 다시 만들기 한 번에서 빠진 머티리얼 묶음 전부다(Docs/Design/MaterialEditor 11.6절 MES13). 묶음
// 표(DevelopmentMaterialBundleTable)에 올린 뒤에는 바꾸지 않으므로 여러 스레드가 함께 읽는다.
//
// 사용 예(읽는 쪽 — 머티리얼 편집기):
//   const auto current = shader::DevelopmentMaterialBundles().Failures();
//   if (current.failures) {
//       const DevelopmentMaterialFailure* failed =
//           current.failures->Find(formatId, MaterialShaderBundleId(shaderSetId));
//   }
class ROCKS_SHADERCOMPILER_API DevelopmentMaterialFailures final {
public:
    explicit DevelopmentMaterialFailures(Allocator& allocator) noexcept : items_(allocator) {
    }

    DevelopmentMaterialFailures(const DevelopmentMaterialFailures&) = delete;
    DevelopmentMaterialFailures& operator=(const DevelopmentMaterialFailures&) = delete;

    // 실패 하나를 끝에 더한다(올리기 전에만). diagnostics는 옮겨 간다. 오류: 할당 실패.
    Result<void> Add(StringView formatId, uint64 bundleId, ShaderBundleDropReason reason,
                     Array<ShaderDiagnostic>&& diagnostics) noexcept;

    // (형식, 묶음 id)의 실패다(없으면 null). 이 객체가 사는 동안 유효하다.
    const DevelopmentMaterialFailure* Find(StringView formatId, uint64 bundleId) const noexcept;

    Span<const DevelopmentMaterialFailure> Items() const noexcept {
        return items_.View();
    }

private:
    Array<DevelopmentMaterialFailure> items_;
};

} // namespace rocks::shader
