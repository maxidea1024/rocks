#include "LspServer.h"

#include <Core/Algorithms.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/LiteralDictionary.h>
#include <SparksCompiler/Token.h>

// 검증 리터럴 인자의 언어 서버 기능이다(Docs/Design/ScriptRuntime/24-EI5h.ko.md 28.8절 h3-D1–D3,
// 25-EI4-Plan.ko.md 29.34절 c5-D6): 이름·에셋 경로 자동완성과 태그 redirect 수정. 리터럴 호출
// 판정·사전·`@cvar` 표·redirect 기록은 컴파일러 공개 질의다(사본 판정 없음 — T13).

namespace rocks::sparks::tools::detail {

namespace {

// 리터럴 이름 후보의 LSP CompletionItemKind(value)다(h3-D2).
constexpr uint8 LspLiteralItemKind = 12;

// 기대 타입 이름(`float` 등)의 인라인 byte다.
constexpr usize LspLiteralTypeInlineBytes = 64;

// `CVarRef<T>`의 T가 될 수 있는 값 타입이다.
constexpr LiteralValueType LspLiteralValueTypes[] = {LiteralValueType::Bool, LiteralValueType::Int,
                                                     LiteralValueType::Float,
                                                     LiteralValueType::String};

// tokens에서 span.begin이 offset인 토큰 번호다(없으면 NoToken). 토큰은 원문 순이다.
uint32 LspLiteralTokenAt(Span<const Token> tokens, uint32 offset) noexcept {
    usize low = 0;
    usize high = tokens.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (tokens[middle].span.begin < offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < tokens.Size() && tokens[low].span.begin == offset ? static_cast<uint32>(low)
                                                                   : NoToken;
}

// 문자열 노드 value의 따옴표 안 원문 범위다. 보간이 있거나 모양을 모르면 거짓이다.
bool LspLiteralContent(const SyntaxTree& tree, StringView text, uint32 value, uint32& begin,
                       uint32& end) noexcept {
    const SyntaxNode& node = tree.Node(value);
    const Span<const Token> tokens = tree.Tokens();
    const uint32 first = LspLiteralTokenAt(tokens, node.span.begin);
    if (first == NoToken) {
        return false;
    }

    if (node.kind == SyntaxKind::VerbatimString &&
        tokens[first].kind == TokenKind::VerbatimString) {
        // `@"` 뒤부터 닫는 `"` 앞까지(닫히지 않았으면 토큰 끝까지).
        const SourceSpan span = tokens[first].span;
        begin = span.begin + 2;
        end = span.end;
        if (end > begin && end <= text.ByteCount() && text.Data()[end - 1] == '"') {
            --end;
        }

        return begin <= end;
    }

    if (node.kind != SyntaxKind::String || tokens[first].kind != TokenKind::StringBegin) {
        return false;
    }

    for (uint32 at = first + 1; at < tokens.Size(); ++at) {
        if (tokens[at].kind == TokenKind::InterpolationBegin) {
            return false;
        }

        if (tokens[at].kind == TokenKind::StringEnd) {
            begin = tokens[first].span.end;
            end = tokens[at].span.begin; // 닫히지 않았으면 빈 StringEnd(줄 끝)
            return begin <= end;
        }
    }

    return false;
}

// 리터럴 이름 하나를 후보로 둔다(접두 — 11.6절과 같은 비교).
bool LspAddLiteralName(Array<LspCompletionItem>& items, StringView prefix, StringView name,
                       LspCompletionSource source, StringView type) noexcept {
    if (name.IsEmpty() || !name.StartsWith(prefix)) {
        return true;
    }

    LspCompletionItem item;
    item.label = name;
    item.text = type;
    item.kind = LspLiteralItemKind;
    item.source = source;
    item.order = static_cast<uint32>(items.Size());
    return static_cast<bool>(items.TryPushBack(item));
}

// 에셋 경로 후보다(c5-D6): 대표 타입이 호출의 기대 타입에 맞는 사전 경로. 타입 판정은 이름마다 한
// 번이다(Compilation::AssetTypeFits는 심볼 수에 비례한다).
Result<void> LspAddAssetPaths(Allocator& allocator, const Compilation& compilation, uint32 module,
                              const LspLiteralArgument& argument,
                              const LiteralDictionary& dictionary, StringView prefix,
                              Array<LspCompletionItem>& items) noexcept {
    struct Judged {
        StringView type;
        bool fits = false;
    };

    const uint32 expected = compilation.ExpressionType(module, argument.call);
    Array<Judged> judged(allocator);
    for (usize at = 0; at < dictionary.Count(LiteralKind::Asset); ++at) {
        const StringView type = dictionary.AssetTypeAt(at);
        const Judged* known = nullptr;
        for (const Judged& entry : judged) {
            known = known == nullptr && entry.type == type ? &entry : known;
        }

        if (known == nullptr) {
            if (auto pushed =
                    judged.TryPushBack(Judged{type, compilation.AssetTypeFits(expected, type)});
                !pushed) {
                return pushed;
            }

            known = &judged[judged.Size() - 1];
        }

        if (known->fits &&
            !LspAddLiteralName(items, prefix, dictionary.NameAt(LiteralKind::Asset, at),
                               LspCompletionSource::Asset, type)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> LspCollectLiteralArguments(const Compilation& compilation, const SourceSet& sources,
                                        uint32 module,
                                        Array<LspLiteralArgument>& arguments) noexcept {
    const SyntaxTree* tree = compilation.ModuleTree(module);
    if (tree == nullptr) {
        return Result<void>::Success();
    }

    const StringView text = sources.Get(compilation.ModuleSource(module)).Text();
    for (uint32 node = 0; node < tree->NodeCount(); ++node) {
        LspLiteralArgument argument;
        if (!compilation.LiteralCallKind(module, node, argument.kind)) {
            continue;
        }

        // 첫 인자(이름 없는 인자)의 보간 없는 문자열이다.
        const uint32 list = tree->Child(node, 1);
        if (list == NoNode || tree->Node(list).kind != SyntaxKind::List ||
            tree->Children(list).IsEmpty()) {
            continue;
        }

        const uint32 first = tree->Children(list)[0];
        argument.call = node;
        argument.value = tree->Child(first, 1);
        if (tree->Child(first, 0) != NoNode || argument.value == NoNode ||
            !LspLiteralContent(*tree, text, argument.value, argument.contentBegin,
                               argument.contentEnd)) {
            continue;
        }

        if (auto pushed = arguments.TryPushBack(argument); !pushed) {
            return pushed;
        }
    }

    algo::Sort(arguments.View(),
               [](const LspLiteralArgument& left, const LspLiteralArgument& right) noexcept {
                   return left.contentBegin < right.contentBegin;
               });
    return Result<void>::Success();
}

Result<bool> LspCollectLiteralCompletions(Allocator& allocator, const Compilation& compilation,
                                          uint32 module, const LspLiteralArgument& argument,
                                          StringView prefix,
                                          Array<LspCompletionItem>& items) noexcept {
    const LiteralDictionary* dictionary = compilation.DictionaryFor(argument.kind);
    // CVar: 기대 타입 `CVarRef<T>`가 정해졌으면 값 타입이 T인 것만(h3-D2).
    LiteralValueType wanted = LiteralValueType::None;
    if (argument.kind == LiteralKind::CVar) {
        const uint32 type = compilation.ExpressionType(module, argument.call);
        const Span<const TypeEntry> types = compilation.Types();
        if (type != NoType && type < types.Size() && types[type].argumentCount == 1) {
            const uint32 value = compilation.TypeArguments()[types[type].firstArgument];
            StringBuilder<LspLiteralTypeInlineBytes> name(allocator);
            if (auto appended = compilation.AppendTypeText(name, value); !appended) {
                return Result<bool>::Failure(appended.Error());
            }

            for (const LiteralValueType candidate : LspLiteralValueTypes) {
                if (LiteralValueTypeName(candidate) == name.View()) {
                    wanted = candidate;
                }
            }
        }

        // 같은 컴파일의 `@cvar`가 먼저다(대조와 같은 순서 — 같은 이름은 이것 하나).
        for (usize at = 0; at < compilation.ScriptCVarCount(); ++at) {
            const Compilation::ScriptCVarInfo cvar = compilation.ScriptCVarAt(at);
            if ((wanted == LiteralValueType::None || cvar.type == wanted) &&
                !LspAddLiteralName(items, prefix, cvar.name, LspCompletionSource::ScriptCVar,
                                   LiteralValueTypeName(cvar.type))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    // 에셋: 기대 타입에 맞는 경로(c5-D6). 아래 이름 사전 루프는 건너뛴다.
    if (argument.kind == LiteralKind::Asset && dictionary != nullptr) {
        if (auto added = LspAddAssetPaths(allocator, compilation, module, argument, *dictionary,
                                          prefix, items);
            !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    const usize scripted = items.Size();
    const LspCompletionSource source = argument.kind == LiteralKind::Tag ? LspCompletionSource::Tag
                                       : argument.kind == LiteralKind::Action
                                           ? LspCompletionSource::Action
                                           : LspCompletionSource::EngineCVar;
    const bool names = argument.kind != LiteralKind::Asset && dictionary != nullptr;
    for (usize at = 0; names && at < dictionary->Count(argument.kind); ++at) {
        const StringView name = dictionary->NameAt(argument.kind, at);
        const LiteralValueType type = argument.kind == LiteralKind::CVar
                                          ? dictionary->CVarTypeAt(at)
                                          : LiteralValueType::None;
        if (wanted != LiteralValueType::None && type != wanted) {
            continue;
        }

        bool defined = false;
        for (usize script = 0; script < scripted; ++script) {
            defined = defined || items[script].label == name;
        }

        if (!defined &&
            !LspAddLiteralName(items, prefix, name, source, LiteralValueTypeName(type))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 이름 byte 순(h3-D2), 상한은 11.6절과 같다.
    algo::Sort(items.View(),
               [](const LspCompletionItem& left, const LspCompletionItem& right) noexcept {
                   return StringView::CompareBytes(left.label, right.label) < 0;
               });
    const bool incomplete = items.Size() > MaxLspCompletionItems;
    while (items.Size() > MaxLspCompletionItems) {
        static_cast<void>(items.TryPopBack());
    }

    return Result<bool>::Success(incomplete);
}

Result<void> LspCollectRedirectFixes(Allocator& allocator, const Compilation& compilation,
                                     const SourceSet& sources, uint32 module, uint32 begin,
                                     uint32 last, Array<LspFix>& fixes) noexcept {
    Array<LspLiteralArgument> arguments(allocator);
    if (auto collected = LspCollectLiteralArguments(compilation, sources, module, arguments);
        !collected) {
        return collected;
    }

    const SyntaxTree& tree = *compilation.ModuleTree(module);
    for (const LspLiteralArgument& argument : arguments) {
        const StringView target = compilation.LiteralRedirectOf(module, argument.value);
        const SourceSpan span = tree.Node(argument.value).span;
        // 겹침은 11.11절과 같다(빈 범위는 담거나 경계에 닿는 것, 아니면 반열린 구간).
        const bool overlaps = begin == last ? span.begin <= begin && begin <= span.end
                                            : span.begin < last && begin < span.end;
        if (argument.kind != LiteralKind::Tag || target.IsEmpty() || !overlaps) {
            continue;
        }

        LspFix fix(allocator);
        fix.begin = argument.contentBegin;
        fix.end = argument.contentEnd;
        if (!fix.title.TryAppend("Change to '") || !fix.title.TryAppend(target) ||
            !fix.title.TryAppend("'") || !fix.text.TryAppend(target)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto pushed = fixes.TryPushBack(Move(fix)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::sparks::tools::detail
