#include <SparksCompiler/LocCalls.h>

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <SparksCompiler/Literal.h>
#include "LocLiteral.h"
#include "StringLiteralReader.h"

namespace rocks::sparks {

namespace detail {

namespace {

// 진단 문장을 짓는 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize LocCallMessageBytes = 128;

// 파일 하나의 `Loc` 호출을 모은다.
class LocCallCollector final {
public:
    LocCallCollector(Allocator& allocator, const SourceSet& sources, const SyntaxTree& tree,
                     DiagnosticList& diagnostics, Array<LocCall>& out) noexcept
        : allocator_(allocator), tree_(tree), text_(sources.Get(tree.Source()).Text()),
          diagnostics_(diagnostics), out_(out), decoded_(allocator) {
    }

    // 자식 목록을 뒤에서부터 쌓아 앞 자식을 먼저 꺼낸다(원문 순 — 형제의 시작 위치는 순서대로다).
    Result<void> Run() noexcept {
        Array<uint32> pending(allocator_);
        if (auto pushed = pending.TryPushBack(tree_.Root()); !pushed) {
            return pushed;
        }

        while (!pending.IsEmpty()) {
            auto popped = pending.TryPopBack();
            if (!popped) {
                return Result<void>::Failure(popped.Error());
            }

            const uint32 node = popped.Value();
            if (IsLocCall(node)) {
                if (auto read = ReadCall(node); !read) {
                    return read;
                }
            }

            const Span<const uint32> children = tree_.Children(node);
            for (usize index = children.Size(); index > 0; --index) {
                if (children[index - 1] == NoNode) {
                    continue;
                }

                if (auto pushed = pending.TryPushBack(children[index - 1]); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    StringView TokenText(uint32 node) const noexcept {
        const uint32 token = tree_.Node(node).token;
        if (token == NoToken) {
            return StringView();
        }

        const SourceSpan span = tree_.Tokens()[token].span;
        return StringView(text_.Data() + span.begin, span.end - span.begin);
    }

    bool IsLocCall(uint32 node) const noexcept {
        if (tree_.Node(node).kind != SyntaxKind::Call) {
            return false;
        }

        uint32 callee = tree_.Child(node, 0);
        while (callee != NoNode && tree_.Node(callee).kind == SyntaxKind::Parenthesized) {
            callee = tree_.Child(callee, 0);
        }

        return callee != NoNode && tree_.Node(callee).kind == SyntaxKind::Identifier &&
               TokenText(callee) == LocCallName;
    }

    Result<void> Report(DiagnosticCode code, uint32 node, const LocFormMessage& form) noexcept {
        return diagnostics_.TryAdd(code, tree_.Source(), tree_.Node(node).span, form.message,
                                   form.explanation, form.fix);
    }

    Result<void> ReadString(uint32 node, String& value, SourceSpan& span) noexcept {
        span = tree_.Node(node).span;
        if (auto decoded = DecodeStringNode(text_, tree_, node, decoded_); !decoded) {
            return decoded;
        }

        return value.TryAssign(StringView(decoded_.Data(), decoded_.Size()));
    }

    Result<void> ReportRepeated(uint32 nameNode) noexcept {
        StringBuilder<LocCallMessageBytes> message(allocator_);
        if (auto formatted =
                message.TryAppendFormat("Argument '{}' is given twice.", TokenText(nameNode));
            !formatted) {
            return formatted;
        }

        return Report(DiagnosticCode::ArgumentForm, nameNode,
                      LocFormMessage{message.View(), "", "Remove one of them."});
    }

    Result<void> ReportMaxChars(uint32 node) noexcept {
        StringBuilder<LocCallMessageBytes> message(allocator_);
        if (auto formatted = message.TryAppendFormat(
                "'MaxChars' takes an integer literal from 1 to {}.", MaxLocMaxChars);
            !formatted) {
            return formatted;
        }

        return Report(DiagnosticCode::LocSource, node,
                      LocFormMessage{message.View(),
                                     "The translation tools read it from the source text, so a "
                                     "constant name does not work here.",
                                     "Write it as in 'MaxChars: 8'."});
    }

    // node가 1–MaxLocMaxChars의 정수 리터럴이면 그 값, 아니면 0이다.
    uint32 MaxCharsValue(uint32 node) const noexcept {
        if (node == NoNode || tree_.Node(node).kind != SyntaxKind::IntegerLiteral) {
            return 0;
        }

        auto value = TryDecodeIntegerLiteral(TokenText(node));
        return value && value.Value() <= MaxLocMaxChars ? static_cast<uint32>(value.Value()) : 0;
    }

    // 호출 하나를 읽어 out_에 더한다. 읽을 수 없는 꼴이면 진단 하나만 붙인다.
    Result<void> ReadCall(uint32 node) noexcept {
        const uint32 list = tree_.Child(node, 1);
        const Span<const uint32> arguments =
            list != NoNode ? tree_.Children(list) : Span<const uint32>();
        if (arguments.Size() < LocLeadingArguments) {
            return Report(DiagnosticCode::ArgumentCount, node, LocCountMessage);
        }

        LocCall call(allocator_);
        call.span = tree_.Node(node).span;
        for (usize at = 0; at < LocLeadingArguments; ++at) {
            const bool key = at == 0;
            const uint32 value = tree_.Child(arguments[at], 1);
            if (tree_.Child(arguments[at], 0) != NoNode || !IsPlainStringNode(tree_, value)) {
                return Report(DiagnosticCode::ValidatedLiteralForm,
                              value == NoNode ? arguments[at] : value,
                              key ? LocKeyFormMessage : LocSourceFormMessage);
            }

            if (auto read = ReadString(value, key ? call.key : call.source,
                                       key ? call.keySpan : call.sourceSpan);
                !read) {
                return read;
            }
        }

        for (usize index = LocLeadingArguments; index < arguments.Size(); ++index) {
            const uint32 nameNode = tree_.Child(arguments[index], 0);
            const uint32 value = tree_.Child(arguments[index], 1);
            if (nameNode == NoNode) {
                continue;
            }

            const StringView name = TokenText(nameNode);
            if (name == LocNoteLabel) {
                if (call.hasNote) {
                    return ReportRepeated(nameNode);
                }

                if (!IsPlainStringNode(tree_, value)) {
                    return Report(DiagnosticCode::LocSource, value == NoNode ? nameNode : value,
                                  LocNoteFormMessage);
                }

                call.hasNote = true;
                if (auto read = ReadString(value, call.note, call.noteSpan); !read) {
                    return read;
                }
            } else if (name == LocMaxCharsLabel) {
                if (call.maxChars != 0) {
                    return ReportRepeated(nameNode);
                }

                call.maxChars = MaxCharsValue(value);
                if (call.maxChars == 0) {
                    return ReportMaxChars(value == NoNode ? nameNode : value);
                }

                call.maxCharsSpan = tree_.Node(value).span;
            }
        }

        return out_.TryPushBack(Move(call));
    }

    Allocator& allocator_;
    const SyntaxTree& tree_;
    StringView text_;
    DiagnosticList& diagnostics_;
    Array<LocCall>& out_;
    Array<char> decoded_;
};

} // namespace

bool IsPlainStringNode(const SyntaxTree& tree, uint32 node) noexcept {
    if (node == NoNode) {
        return false;
    }

    const SyntaxNode& value = tree.Node(node);
    if (value.kind == SyntaxKind::VerbatimString) {
        return true;
    }

    if (value.kind != SyntaxKind::String) {
        return false;
    }

    for (const uint32 part : tree.Children(node)) {
        if (tree.Node(part).kind == SyntaxKind::Interpolation) {
            return false;
        }
    }

    return true;
}

Result<void> DecodeStringNode(StringView text, const SyntaxTree& tree, uint32 node,
                              Array<char>& out) noexcept {
    out.Clear();
    const auto tokenText = [&](uint32 owner) noexcept {
        const SourceSpan span = tree.Tokens()[tree.Node(owner).token].span;
        return StringView(text.Data() + span.begin, span.end - span.begin);
    };
    const auto drain = [&](StringLiteralReader& reader) noexcept -> Result<void> {
        uint8 byte = 0;
        while (reader.Next(byte)) {
            if (auto pushed = out.TryPushBack(static_cast<char>(byte)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    };
    if (tree.Node(node).kind == SyntaxKind::VerbatimString) {
        StringLiteralReader reader(tokenText(node));
        return drain(reader);
    }

    for (const uint32 part : tree.Children(node)) {
        StringLiteralReader reader = StringLiteralReader::ForPiece(tokenText(part));
        if (auto drained = drain(reader); !drained) {
            return drained;
        }
    }

    return Result<void>::Success();
}

} // namespace detail

LocCall::LocCall(Allocator& allocator) noexcept
    : key(allocator), source(allocator), note(allocator) {
}

Result<void> CollectLocCalls(Allocator& allocator, const SourceSet& sources, const SyntaxTree& tree,
                             DiagnosticList& diagnostics, Array<LocCall>& out) noexcept {
    out.Clear();
    if (tree.Root() == NoNode) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    detail::LocCallCollector collector(allocator, sources, tree, diagnostics, out);
    return collector.Run();
}

} // namespace rocks::sparks
