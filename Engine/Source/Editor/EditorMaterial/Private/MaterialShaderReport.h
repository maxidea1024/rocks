#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialSourceLocation.h>

namespace rocks::shader {

struct ShaderDiagnostic;
class DevelopmentMaterialBundleTable;

} // namespace rocks::shader

namespace rocks::editor {

// 생성 원문 하나를 개발 셰이더 공급자가 어떻게 끝냈는지다.
enum class MaterialShaderVerdict : uint8 {
    // 아직 컴파일이 끝나지 않았거나 그 원문의 묶음이 없다.
    Pending,
    Compiled,
    Failed
};

// 생성 원문에서 셰이더 오류가 난 한 줄이다. HLSL Code 탭이 쓴다(MED94).
struct MaterialCodeMark {
    explicit MaterialCodeMark(Allocator& allocator) noexcept : message(allocator) {
    }

    // 1부터다.
    uint32 line = 0;
    // 1부터다(모르면 0).
    uint32 column = 0;
    // 컴파일러가 쓴 글 그대로다.
    String message;
};

// 목록에 보일 오류 한 줄이다.
struct MaterialErrorLine {
    explicit MaterialErrorLine(Allocator& allocator) noexcept
        : message(allocator), marks(allocator) {
    }

    // 셰이더 오류의 글은 MES16의 모양이다.
    String message;
    // 오류 줄의 값을 낸 노드다(찾지 못했으면 0).
    Guid node{};
    // 생성 원문에서 같은 오류가 난 줄들이다. 컴파일러가 알린 순서이고 줄마다 하나다(그 밖의
    // 파일이거나 줄을 모르면 비었다).
    Array<MaterialCodeMark> marks;
};

struct MaterialShaderReport {
    explicit MaterialShaderReport(Allocator& allocator) noexcept : errors(allocator) {
    }

    MaterialShaderVerdict verdict = MaterialShaderVerdict::Pending;
    // Failed면 하나 이상이다. 같은 노드의 같은 글은 하나다.
    Array<MaterialErrorLine> errors;
    // 이 원문으로 컴파일해 둔 셰이더 수다(모르면 0). 원문이 같은 묶음이 여럿이면 가장 큰
    // 수다(12.5절 MED33).
    uint32 shaderCount = 0;
};

// source로 만든 셰이더의 컴파일 결과를 table에서 읽는다(Docs/Design/MaterialEditor 11.6절
// MES14–MES16). 원문이 같은 묶음만 보므로 편집 뒤 아직 컴파일하지 않은 동안은 Pending이다. out은
// 갓 만든 빈 값이어야 한다. 오류: 할당 실패.
//
// 사용 예:
//   MaterialShaderReport report(allocator);
//   auto read = ReadMaterialShaderReport(shader::DevelopmentMaterialBundles(), source.text.View(),
//                                        source.locations.View(), report);
//   if (read && report.verdict == MaterialShaderVerdict::Failed) { Show(report.errors); }
Result<void> ReadMaterialShaderReport(const shader::DevelopmentMaterialBundleTable& table,
                                      StringView source,
                                      Span<const material::MaterialSourceLocation> locations,
                                      MaterialShaderReport& out) noexcept;

// 컴파일러의 진단 가운데 오류를 out 뒤에 더한다(같은 노드의 같은 글은 하나다). 하나라도 있으면
// 참이다. 오류: 할당 실패.
//
// 사용 예:
//   Array<shader::ShaderDiagnostic> found(allocator);
//   (void)shader::ParseShaderDiagnostics(text, found);
//   auto added = AppendMaterialShaderErrors(found.View(), locations, errors);
Result<bool> AppendMaterialShaderErrors(Span<const shader::ShaderDiagnostic> diagnostics,
                                        Span<const material::MaterialSourceLocation> locations,
                                        Array<MaterialErrorLine>& out) noexcept;

// 두 목록이 같은 순서의 같은 오류인지다. 원문의 줄은 다른 노드를 고쳐도 밀리므로 보지 않는다.
bool SameMaterialErrorLines(Span<const MaterialErrorLine> left,
                            Span<const MaterialErrorLine> right) noexcept;

// marks를 out 뒤에 복사한다. 오류: 할당 실패.
Result<void> CopyMaterialCodeMarks(Span<const MaterialCodeMark> marks,
                                   Array<MaterialCodeMark>& out) noexcept;
bool SameMaterialCodeMarks(Span<const MaterialCodeMark> left,
                           Span<const MaterialCodeMark> right) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
