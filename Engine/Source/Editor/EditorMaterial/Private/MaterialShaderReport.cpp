#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialShaderReport.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCompiler/ShaderDiagnostics.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::editor {

namespace {

// 힙 없이 담는 글의 크기다(넘으면 allocator에서 늘린다).
constexpr usize ShaderErrorInlineCapacity = 256;

const material::MaterialSourceLocation*
FindSourceLocation(Span<const material::MaterialSourceLocation> locations, uint32 line) noexcept {
    for (const material::MaterialSourceLocation& location : locations) {
        if (location.line == line) {
            return &location;
        }
    }

    return nullptr;
}

// 진단 하나의 노드와 글을 정한다(MES15·MES16).
Result<void> DescribeShaderError(const shader::ShaderDiagnostic& diagnostic,
                                 Span<const material::MaterialSourceLocation> locations,
                                 StringBuilderBase& text, Guid& node,
                                 MaterialCodeMark& mark) noexcept {
    const StringView path = diagnostic.virtualPath.View();
    const StringView message = diagnostic.message.View();
    const bool isGenerated = path == shader::MaterialGeneratedIncludePath;
    if (isGenerated && diagnostic.line != 0) {
        mark.line = diagnostic.line;
        mark.column = diagnostic.column;
        if (auto copied = mark.message.TryAssign(message); !copied) {
            return copied;
        }
    }

    const material::MaterialSourceLocation* place =
        isGenerated ? FindSourceLocation(locations, diagnostic.line) : nullptr;
    if (place != nullptr) {
        node = place->node;
        return place->codeLine != 0 ? text.TryAppendFormat("line {}: {}", place->codeLine, message)
                                    : text.TryAppend(message);
    }

    if (path.IsEmpty()) {
        return text.TryAppend(message);
    }

    // 생성 원문의 줄 번호는 다른 노드를 고쳐도 바뀌어 같은 오류가 새 오류로 보인다(MES16).
    return diagnostic.line != 0 && !isGenerated
               ? text.TryAppendFormat("{}({}): {}", path, diagnostic.line, message)
               : text.TryAppendFormat("{}: {}", path, message);
}

// 같은 줄이 없으면 더한다(줄 0은 원문의 줄이 아니다).
Result<void> AddCodeMark(MaterialCodeMark&& mark, Array<MaterialCodeMark>& out) noexcept {
    if (mark.line == 0) {
        return Result<void>::Success();
    }

    for (const MaterialCodeMark& seen : out) {
        if (seen.line == mark.line) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(Move(mark));
}

// 정점 입력과 순열마다 되풀이되는 같은 오류는 하나만 남긴다. 원문의 줄이 다르면 줄만 더한다.
Result<void> AddShaderError(StringView text, Guid node, MaterialCodeMark&& mark,
                            Array<MaterialErrorLine>& out) noexcept {
    for (MaterialErrorLine& seen : out) {
        if (seen.node == node && seen.message.View() == text) {
            return AddCodeMark(Move(mark), seen.marks);
        }
    }

    MaterialErrorLine error(out.GetAllocator());
    error.node = node;
    if (auto marked = AddCodeMark(Move(mark), error.marks); !marked) {
        return marked;
    }

    if (auto copied = error.message.TryAssign(text); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(error));
}

Result<void> AddFailure(const shader::DevelopmentMaterialFailure& failure,
                        Span<const material::MaterialSourceLocation> locations,
                        MaterialShaderReport& out) noexcept {
    const Result<bool> explained =
        AppendMaterialShaderErrors(failure.diagnostics.View(), locations, out.errors);
    if (!explained) {
        return Result<void>::Failure(explained.Error());
    }

    if (explained.Value()) {
        return Result<void>::Success();
    }

    StringBuilder<ShaderErrorInlineCapacity> text(out.errors.GetAllocator());
    // 컴파일러 글이 없는 실패도 알린다(도구를 찾지 못함, 묶음 충돌).
    if (auto written = text.TryAppendFormat(
            "The material shaders could not be compiled ({}). See the Output Log",
            shader::ShaderBundleDropReasonName(failure.reason));
        !written) {
        return written;
    }

    return AddShaderError(text.View(), Guid{}, MaterialCodeMark(out.errors.GetAllocator()),
                          out.errors);
}

} // namespace

Result<bool> AppendMaterialShaderErrors(Span<const shader::ShaderDiagnostic> diagnostics,
                                        Span<const material::MaterialSourceLocation> locations,
                                        Array<MaterialErrorLine>& out) noexcept {
    StringBuilder<ShaderErrorInlineCapacity> text(out.GetAllocator());
    bool hasErrors = false;
    for (const shader::ShaderDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity != shader::ShaderDiagnosticSeverity::Error) {
            continue;
        }

        text.Clear();
        Guid node{};
        MaterialCodeMark mark(out.GetAllocator());
        Result<void> added = DescribeShaderError(diagnostic, locations, text, node, mark);
        if (added) {
            added = AddShaderError(text.View(), node, Move(mark), out);
        }

        if (!added) {
            return Result<bool>::Failure(added.Error());
        }

        hasErrors = true;
    }

    return Result<bool>::Success(hasErrors);
}

Result<void> ReadMaterialShaderReport(const shader::DevelopmentMaterialBundleTable& table,
                                      StringView source,
                                      Span<const material::MaterialSourceLocation> locations,
                                      MaterialShaderReport& out) noexcept {
    // 결과를 먼저 읽는다. 그 사이 새 snapshot이 올라오면 세대가 모자라 Pending으로 남는다.
    const shader::DevelopmentMaterialResultsCurrent judged = table.Results();
    const shader::DevelopmentMaterialBundleCurrent current = table.Current();
    if (!judged.results || !current.snapshot) {
        return Result<void>::Success();
    }

    bool known = false;
    bool failed = false;
    uint32 shaderCount = 0;
    for (const SharedPtr<const shader::DevelopmentMaterialBundle>& bundle :
         current.snapshot->Bundles()) {
        if (!(bundle->source.View() == source)) {
            continue;
        }

        known = true;
        const StringView format = bundle->formatId.View();
        const uint64 id = shader::MaterialShaderBundleId(bundle->shaderSetId);
        const uint32 shaders = judged.results->ShaderCount(format, id);
        shaderCount = shaders > shaderCount ? shaders : shaderCount;
        const shader::DevelopmentMaterialFailure* failure = judged.results->FindFailure(format, id);
        // 켠 정점 입력이 없어 셰이더가 없는 것은 오류가 아니다.
        if (failure == nullptr || failure->reason == shader::ShaderBundleDropReason::NoShaders) {
            continue;
        }

        failed = true;
        if (auto added = AddFailure(*failure, locations, out); !added) {
            return added;
        }
    }

    if (failed) {
        out.verdict = MaterialShaderVerdict::Failed;
    } else if (known && judged.generation >=
                            current.GenerationOf(shader::DevelopmentMaterialChannel::Materials)) {
        out.verdict = MaterialShaderVerdict::Compiled;
    }

    // 다른 머티리얼의 새 묶음이 컴파일되는 동안에도 이 원문의 셰이더는 그대로다.
    out.shaderCount = failed ? 0 : shaderCount;

    return Result<void>::Success();
}

bool SameMaterialErrorLines(Span<const MaterialErrorLine> left,
                            Span<const MaterialErrorLine> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index].node == right[index].node) ||
            !(left[index].message.View() == right[index].message.View())) {
            return false;
        }
    }

    return true;
}

Result<void> CopyMaterialCodeMarks(Span<const MaterialCodeMark> marks,
                                   Array<MaterialCodeMark>& out) noexcept {
    for (const MaterialCodeMark& mark : marks) {
        MaterialCodeMark copy(out.GetAllocator());
        copy.line = mark.line;
        copy.column = mark.column;
        if (auto copied = copy.message.TryAssign(mark.message.View()); !copied) {
            return copied;
        }

        if (auto added = out.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool SameMaterialCodeMarks(Span<const MaterialCodeMark> left,
                           Span<const MaterialCodeMark> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].line != right[index].line || left[index].column != right[index].column ||
            !(left[index].message.View() == right[index].message.View())) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
