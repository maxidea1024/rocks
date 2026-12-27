#include "DapExpressions.h"

#include <Base/NumericLimits.h>
#include <Core/Encoding/Base64.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Probe.h>
#include <SparksVm/BytecodeFile.h>

#include "LspText.h"
#include "Workspace.h"

namespace rocks::sparks::tools::detail {

namespace {

// 이만큼 쌓이면 처음부터 다시 모은다(창에 놓인 식은 보통 수십 개다).
constexpr usize MaxKnownExpressions = 256;
constexpr StringView UnclosedBrace = "The message has a '{' without its '}'";

// text[at]은 `{` 다음이다. 짝이 되는 `}`의 자리를 돌려준다(없으면 text의 끝). 문자열 안의 중괄호는
// 세지 않는다.
usize ExpressionEnd(StringView text, usize at) noexcept {
    const usize size = text.ByteCount();
    uint32 open = 0;
    bool quoted = false;
    for (; at < size; ++at) {
        const char value = text.Data()[at];
        if (quoted && value == '\\') {
            ++at;
        } else if (value == '"') {
            quoted = !quoted;
        } else if (!quoted && value == '{') {
            ++open;
        } else if (!quoted && value == '}') {
            if (open == 0) {
                return at;
            }

            --open;
        }
    }

    return size;
}

Result<void> Encode(Allocator& allocator, const BytecodeModule& module, String& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto written = WriteBytecodeFile(module, bytes); !written) {
        return written;
    }

    const auto size = Base64EncodedSize(bytes.Size());
    if (!size) {
        return Result<void>::Failure(size.Error());
    }

    Array<char> text(allocator);
    if (auto resized = text.TryResize(size.Value()); !resized) {
        return resized;
    }

    const auto encoded = TryBase64Encode(bytes.View(), Span<char>(text.Data(), text.Size()));
    return encoded ? out.TryAssign(StringView(text.Data(), encoded.Value()))
                   : Result<void>::Failure(encoded.Error());
}

// 식 안의 첫 진단을 쓴다. 없으면 원문이 이미 틀린 것이다.
void Explain(const SourceSet& sources, const DiagnosticList& diagnostics, StringView path,
             const ProbeSource& probe, StringBuilderBase& problem) noexcept {
    for (const Diagnostic& diagnostic : diagnostics.View()) {
        if (diagnostic.HasSpan() && sources.Get(diagnostic.Source()).Path() == path &&
            diagnostic.Span().begin >= probe.position && diagnostic.Span().begin <= probe.end) {
            problem.Append(diagnostic.Message());
            return;
        }
    }

    if (diagnostics.IsEmpty()) {
        problem.Append("The expression could not be compiled");
        return;
    }

    problem.AppendFormat("The sources do not compile, so expressions cannot be evaluated: {}: {}",
                         sources.Get(diagnostics[0].Source()).Path(), diagnostics[0].Message());
}

} // namespace

bool DapReadHitCondition(StringView text, DapHitCondition& out) noexcept {
    static constexpr StringView Tests[] = {"==", ">=", "<=", ">", "<", "%"};
    text = text.TrimAscii();
    out.test = "==";
    for (const StringView test : Tests) {
        if (text.StartsWith(test, StringComparison::CaseSensitive)) {
            out.test = test;
            text = text.SliceBytes(test.ByteCount(), text.ByteCount() - test.ByteCount());
            break;
        }
    }

    const auto count = TryParseUInt64(text.TrimAscii());
    // 게임에는 JSON 정수로 보낸다.
    constexpr uint64 Most = static_cast<uint64>(NumericLimits<int64>::Max());
    out.count = count && count.Value() <= Most ? count.Value() : 0;
    return out.count != 0;
}

bool DapReadLogMessage(StringView text, StringBuilderBase& out,
                       StringBuilderBase& problem) noexcept {
    const usize size = text.ByteCount();
    out.Append("\"");
    usize run = 0; // 아직 붙이지 않은 글자의 시작(글자 경계)
    usize at = 0;
    const auto flush = [&]() noexcept { out.Append(text.SliceBytes(run, at - run)); };
    while (at < size) {
        const char value = text.Data()[at];
        const bool brace =
            at + 1 < size && (text.Data()[at + 1] == '{' || text.Data()[at + 1] == '}');
        if (value == '\\' && brace) {
            flush();
            run = at + 1;
            at += 2;
        } else if (value == '"' || value == '\\' || value == '$') {
            flush();
            out.Append("\\");
            run = at++;
        } else if (value == '\n' || value == '\r') {
            flush();
            out.Append(value == '\n' ? StringView("\\n") : StringView());
            run = ++at;
        } else if (value == '{') {
            flush();
            const usize end = ExpressionEnd(text, at + 1);
            if (end == size) {
                problem.Append(UnclosedBrace);
                return false;
            }

            const StringView expression = text.SliceBytes(at + 1, end - at - 1).TrimAscii();
            if (expression.IsEmpty()) {
                problem.Append("The message has an empty '{}'");
                return false;
            }

            out.Append("${").Append(expression).Append("}");
            at = end + 1;
            run = at;
        } else {
            ++at;
        }
    }

    flush();
    out.Append("\"");
    return true;
}

Result<bool> DapExpressions::Compile(const DapSourceFile& file, SourceLocation place,
                                     StringView expression, ProbeKind kind, String& code,
                                     StringBuilderBase& problem) noexcept {
    for (const Known& known : known_) {
        if (known.kind != kind || known.place.line != place.line ||
            known.place.column != place.column || known.expression.View() != expression ||
            known.key.View() != file.key.View()) {
            continue;
        }

        if (!known.compiled) {
            problem.Append(known.text.View());
            return Result<bool>::Success(false);
        }

        auto copied = code.TryAssign(known.text.View());
        return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
    }

    StringBuilder<256> why(allocator_);
    auto compiled = CompileNew(file, place, expression, kind, code, why);
    if (!compiled) {
        return compiled;
    }

    problem.Append(why.View());
    Known known(allocator_);
    known.place = place;
    known.kind = kind;
    known.compiled = compiled.Value();
    // 기억하지 못하면 다음에 다시 컴파일할 뿐이다.
    if (known.key.TryAssign(file.key.View()) && known.expression.TryAssign(expression) &&
        known.text.TryAssign(known.compiled ? code.View() : why.View())) {
        if (known_.Size() >= MaxKnownExpressions) {
            known_.Clear();
        }

        static_cast<void>(known_.TryPushBack(Move(known)));
    }

    return compiled;
}

Result<bool> DapExpressions::CompileNew(const DapSourceFile& file, SourceLocation place,
                                        StringView expression, ProbeKind kind, String& code,
                                        StringBuilderBase& problem) noexcept {
    Workspace* const workspace = sources_.Snapshot();
    if (workspace == nullptr || file.index >= workspace->Files().Size()) {
        problem.Append("The Sparks sources could not be read");
        return Result<bool>::Success(false);
    }

    Array<char> original(allocator_);
    if (auto copied = original.TryAppend(workspace->Files()[file.index].text.View()); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    const StringView text(original.Data(), original.Size());
    ProbeSource probe(allocator_);
    if (auto inserted = InsertProbe(allocator_, text, place, expression, probe, problem);
        !inserted) {
        return inserted.Error() == ErrorCode::InvalidArgument
                   ? Result<bool>::Success(false)
                   : Result<bool>::Failure(inserted.Error());
    }

    const auto keyOf = [](StringView path, String& key) noexcept { return LspPathKey(path, key); };
    if (auto replaced = workspace->Overlay(file.key.View(), probe.text.View(), keyOf); !replaced) {
        return replaced;
    }

    SourceSet sources(allocator_);
    DiagnosticList diagnostics(allocator_);
    Compilation compilation(allocator_, sources);
    Array<uint32> modules(allocator_);
    Array<uint32> packages(allocator_);
    auto added = workspace->AddTo(sources, compilation, diagnostics, modules, packages);
    // 원래 글자는 식을 넣은 것보다 짧으므로 되돌리는 데 할당이 들지 않는다.
    if (auto restored = workspace->Overlay(file.key.View(), text, keyOf); !restored) {
        return restored;
    }

    if (added) {
        added = compilation.SetProbe(modules[file.index], probe.position, kind);
    }

    if (added) {
        added = compilation.Check(diagnostics);
    }

    if (!added) {
        return Result<bool>::Failure(added.Error());
    }

    const BytecodeModule* const module = compilation.ProbeBytecode();
    if (module == nullptr) {
        diagnostics.Sort(sources);
        Explain(sources, diagnostics, workspace->Files()[file.index].path.View(), probe, problem);
        return Result<bool>::Success(false);
    }

    auto encoded = Encode(allocator_, *module, code);
    return encoded ? Result<bool>::Success(true) : Result<bool>::Failure(encoded.Error());
}

} // namespace rocks::sparks::tools::detail
