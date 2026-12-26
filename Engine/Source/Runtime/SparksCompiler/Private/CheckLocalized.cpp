#include <Localization/Loc.h>
#include <Localization/TextKey.h>
#include <Localization/TextPattern.h>
#include "CompilationChecker.h"
#include "LocLiteral.h"
#include "TypeChecker.h"

// `Loc("키", "원문", 이름: 값, Note: "…", MaxChars: n)`의 검사다(Docs/Design/ScriptRuntime 19장
// 23.2절 b-D1·b-D2, Localization 6.3절 — 키·원문·인자를 컴파일 때 대조한다).

namespace rocks::sparks::detail {

bool TypeChecker::IsPlainStringLiteral(uint32 module, uint32 node) const noexcept {
    return IsPlainStringNode(compilation_.trees_[module], node);
}

bool TypeChecker::DecodeLiteralText(uint32 module, uint32 node, Array<char>& out) noexcept {
    const StringView text = compilation_.sources_->Get(compilation_.modules_[module].source).Text();
    if (auto decoded = DecodeStringNode(text, compilation_.trees_[module], node, out); !decoded) {
        binder_.error_ = decoded.Error();
        return false;
    }

    return true;
}

ExpressionValue TypeChecker::CheckLoc(const CheckContext& context, uint32 node,
                                      Span<const uint32> arguments) noexcept {
    using K = ExpressionValue::Kind;
    const SyntaxTree& tree = compilation_.trees_[context.module];
    ExpressionValue result;
    const auto checkRest = [&](usize from) noexcept {
        for (usize index = from; index < arguments.Size(); ++index) {
            static_cast<void>(Check(context, tree.Child(arguments[index], 1), UnresolvedType));
        }
    };

    if (arguments.Size() < LocLeadingArguments) {
        Report(context, DiagnosticCode::ArgumentCount, node, LocCountMessage.message,
               LocCountMessage.explanation, LocCountMessage.fix);
        checkRest(0);
        return result;
    }

    // 키·원문: 이름 없는 보간 없는 문자열 리터럴이다.
    Array<char> key(allocator_);
    Array<char> source(allocator_);
    bool failed = false;
    for (usize at = 0; at < LocLeadingArguments; ++at) {
        const uint32 value = tree.Child(arguments[at], 1);
        if (tree.Child(arguments[at], 0) != NoNode ||
            !IsPlainStringLiteral(context.module, value)) {
            const LocFormMessage& form = at == 0 ? LocKeyFormMessage : LocSourceFormMessage;
            Report(context, DiagnosticCode::ValidatedLiteralForm,
                   value == NoNode ? arguments[at] : value, form.message, form.explanation,
                   form.fix);
            failed = true;
            if (value != NoNode) {
                static_cast<void>(Check(context, value, UnresolvedType));
            }

            continue;
        }

        Record(context, value, stringType_);
        if (!DecodeLiteralText(context.module, value, at == 0 ? key : source)) {
            return result; // 할당 실패(binder_.error_)
        }
    }

    if (failed) {
        checkRest(LocLeadingArguments);
        return result;
    }

    const StringView keyText(key.Data(), key.Size());
    const StringView sourceText(source.Data(), source.Size());
    const uint32 keyNode = tree.Child(arguments[0], 1);
    const uint32 sourceNode = tree.Child(arguments[1], 1);
    if (!IsValidTextKey(keyText)) {
        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("'{}' is not a text key.", keyText);
        StringBuilder<CompilationMessageInlineBytes> explanation(allocator_);
        explanation.AppendFormat("A key is segments of letters, digits and '_' joined by '.', at "
                                 "most {} bytes.",
                                 MaxTextKeyBytes);
        if (binder_.Succeeded(message) && binder_.Succeeded(explanation)) {
            Report(context, DiagnosticCode::LocSource, keyNode, message.View(), explanation.View(),
                   "Write it as in 'Hud.Title'.");
        }

        failed = true;
    }

    // 원문: 비지 않음, 상한, NUL 없음, 서식 문법(현지화와 같은 constexpr 파서), 예약 이름.
    ::rocks::detail::TextPatternArgumentSet pattern;
    bool patternReady = false;
    {
        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        bool hasNul = false;
        for (usize index = 0; index < sourceText.ByteCount(); ++index) {
            hasNul = hasNul || sourceText.Data()[index] == '\0';
        }

        if (sourceText.IsEmpty()) {
            message.Append("The source text of 'Loc' is empty.");
        } else if (sourceText.ByteCount() > MaxTextLiteralBytes) {
            message.AppendFormat("The source text of 'Loc' is longer than {} bytes.",
                                 MaxTextLiteralBytes);
        } else if (hasNul) {
            message.Append("The source text of 'Loc' contains a NUL character.");
        } else if (const TextPatternFailure failure = CheckTextPattern(sourceText, pattern);
                   failure.Failed()) {
            message.AppendFormat("The source text has a format error at byte {}: {}.",
                                 failure.offset, TextPatternErrorName(failure.error));
        } else {
            patternReady = true;
            for (uint32 index = 0; index < pattern.count; ++index) {
                const StringView name = pattern.Name(index);
                if (name == LocNoteLabel || name == LocMaxCharsLabel) {
                    message.AppendFormat("'{}' cannot be a format argument.", name);
                    patternReady = false;
                    break;
                }
            }
        }

        if (!message.View().IsEmpty() && binder_.Succeeded(message)) {
            Report(context, DiagnosticCode::LocSource, sourceNode, message.View(),
                   "The source text uses the format syntax: {Name}, {Count, plural, ...}, "
                   "{Name, select, ...} and {Name, josa, ...}; Note and MaxChars are notes for "
                   "translators, not arguments.",
                   "Fix the text; write a literal brace in single quotes, as in \"'{'\".");
            failed = true;
        }
    }

    // 이름 지정 인자: 원문 인자와 글자 그대로 같은 이름, 자리에 맞는 형식. Note·MaxChars는
    // 번역자용 값이다(실행에 넘기지 않는다 — 수집 API만 싣는다).
    Array<uint8> given(allocator_);
    if (auto resized = given.TryResize(pattern.count); !resized) {
        binder_.error_ = resized.Error();
        return result;
    }

    for (uint8& entry : given) {
        entry = 0;
    }

    Array<char> note(allocator_);
    uint32 maxChars = 0;
    bool positionalReported = false;
    for (usize index = LocLeadingArguments; index < arguments.Size(); ++index) {
        const uint32 nameNode = tree.Child(arguments[index], 0);
        const uint32 valueNode = tree.Child(arguments[index], 1);
        if (nameNode == NoNode) {
            if (!positionalReported) {
                Report(context, DiagnosticCode::ArgumentForm, arguments[index],
                       "The arguments after the source text of 'Loc' are named.",
                       "Each argument fills the place of the same name in the source text.",
                       "Write it as in 'Loc(\"Hud.Hp\", \"HP {Current}\", Current: hp)'.");
                positionalReported = true;
            }

            failed = true;
            static_cast<void>(Check(context, valueNode, UnresolvedType));
            continue;
        }

        const StringView argumentName = binder_.NodeText(context.module, nameNode);
        bool repeated = false;
        for (usize earlier = LocLeadingArguments; earlier < index; ++earlier) {
            const uint32 earlierName = tree.Child(arguments[earlier], 0);
            repeated = repeated || (earlierName != NoNode &&
                                    binder_.NodeText(context.module, earlierName) == argumentName);
        }

        if (repeated) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("Argument '{}' is given twice.", argumentName);
            if (binder_.Succeeded(message)) {
                Report(context, DiagnosticCode::ArgumentForm, nameNode, message.View(), "",
                       "Remove one of them.");
            }

            failed = true;
            static_cast<void>(Check(context, valueNode, UnresolvedType));
            continue;
        }

        if (argumentName == LocNoteLabel) {
            if (!IsPlainStringLiteral(context.module, valueNode)) {
                Report(context, DiagnosticCode::LocSource,
                       valueNode == NoNode ? nameNode : valueNode, LocNoteFormMessage.message,
                       LocNoteFormMessage.explanation, LocNoteFormMessage.fix);
                failed = true;
                if (valueNode != NoNode) {
                    static_cast<void>(Check(context, valueNode, UnresolvedType));
                }

                continue;
            }

            Record(context, valueNode, stringType_);
            if (!DecodeLiteralText(context.module, valueNode, note)) {
                return result;
            }

            continue;
        }

        if (argumentName == LocMaxCharsLabel) {
            const ExpressionValue value = Check(context, valueNode, intType_);
            const ConstantValue& constant = value.constant;
            const bool fits = constant.kind == ConstantValue::Kind::Integer && !constant.negative &&
                              constant.magnitude >= 1 && constant.magnitude <= MaxLocMaxChars;
            if (!fits) {
                if (value.kind != K::Error) {
                    StringBuilder<CompilationMessageInlineBytes> message(allocator_);
                    message.AppendFormat("'MaxChars' takes a positive integer constant up to {}.",
                                         MaxLocMaxChars);
                    if (binder_.Succeeded(message)) {
                        Report(context, DiagnosticCode::LocSource, valueNode, message.View(),
                               "It tells translators how long the text may be.",
                               "Write it as in 'MaxChars: 8'.");
                    }
                }

                failed = true;
                continue;
            }

            maxChars = static_cast<uint32>(constant.magnitude);
            continue;
        }

        const ExpressionValue value = Check(context, valueNode, NoType);
        if (value.kind == K::Error || !RequireValue(context, value, valueNode)) {
            failed = true;
            continue;
        }

        uint32 slot = pattern.count;
        for (uint32 entry = 0; entry < pattern.count; ++entry) {
            slot = slot == pattern.count && pattern.Name(entry) == argumentName ? entry : slot;
        }

        if (patternReady && slot == pattern.count) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("'{}' is not an argument of the source text.", argumentName);
            StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
            fix.Append("Add '{")
                .Append(argumentName)
                .Append("}' to the source text, or remove the argument.");
            if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
                Report(context, DiagnosticCode::LocArguments, nameNode, message.View(),
                       "Each named argument fills the place of the same name in the source text.",
                       fix.View());
            }

            failed = true;
            static_cast<void>(Materialize(context, value, valueNode));
            continue;
        }

        // 이름이 맞으면 받은 것이다(형식이 틀려도 "빠짐"을 더 알리지 않는다).
        if (slot < pattern.count) {
            given[slot] = 1;
        }

        const SyntaxKind valueKind = tree.Node(valueNode).kind;
        if (valueKind == SyntaxKind::String || valueKind == SyntaxKind::VerbatimString) {
            Report(context, DiagnosticCode::LocArguments, valueNode,
                   "A string literal in a text argument is not translated.",
                   "Words shown to the player belong in the source text, where translators see "
                   "them.",
                   "Write the words in the source text, or pass another Loc.");
            failed = true;
            static_cast<void>(Materialize(context, value, valueNode));
            continue;
        }

        const uint32 valueType = Materialize(context, value, valueNode);
        if (valueType == NoType) {
            failed = true;
            continue;
        }

        const TextArgumentUse use = slot < pattern.count ? pattern.Use(slot) : TextArgumentUse::Any;
        const bool optional = IsOptional(valueType);
        const bool number = !optional && Numeric(valueType).kind != NumericKind::None;
        const bool text = !optional && (IsLanguage(valueType, "Text") || valueType == stringType_);
        // 날짜·시각·기간·금액 자리에 넘길 값 타입이 언어에 없다(현지화 5.7절·5.8절).
        bool fits = false;
        StringView rule = "A date or time place takes a date, which scripts do not have yet.";
        if (use == TextArgumentUse::Number) {
            fits = number;
            rule = "A number place (number, plural, selectordinal) takes a number.";
        } else if (use == TextArgumentUse::Text) {
            fits = text;
            rule = "A select or josa place takes a Text or a string.";
        } else if (use == TextArgumentUse::Any) {
            fits = number || text;
            rule = "A place takes a number, a Text or a string.";
        } else if (use == TextArgumentUse::Duration) {
            rule = "A duration place takes a duration, which scripts do not have yet.";
        } else if (use == TextArgumentUse::Currency) {
            rule = "A currency place takes an amount of money, which scripts do not have yet.";
        }

        if (!fits) {
            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.Append("A value of type '");
            AppendDisplayType(message, valueType);
            message.AppendFormat("' cannot fill the argument '{}'.", argumentName);
            if (binder_.Succeeded(message)) {
                Report(context, DiagnosticCode::LocArguments, valueNode, message.View(), rule,
                       optional ? StringView("Check it for null first.")
                                : StringView("Pass a field of it, or a string such as "
                                             "\"${value}\"."));
            }

            failed = true;
        }
    }

    // 위치 인자가 있으면 빠진 이름을 더 알리지 않는다(그 인자가 어느 자리인지 모른다).
    if (patternReady && !positionalReported) {
        for (uint32 entry = 0; entry < pattern.count; ++entry) {
            if (given[entry] != 0) {
                continue;
            }

            StringBuilder<CompilationMessageInlineBytes> message(allocator_);
            message.AppendFormat("Argument '{}' of the source text is not given.",
                                 pattern.Name(entry));
            StringBuilder<CompilationMessageInlineBytes> fix(allocator_);
            fix.AppendFormat("Pass it, as in '{}: value'.", pattern.Name(entry));
            if (binder_.Succeeded(message) && binder_.Succeeded(fix)) {
                Report(context, DiagnosticCode::LocArguments, node, message.View(),
                       "Every place in the source text needs a value.", fix.View());
            }

            failed = true;
        }
    }

    if (failed) {
        return result;
    }

    if (!RecordLocText(context, node, keyText, sourceText, StringView(note.Data(), note.Size()),
                       maxChars)) {
        return result;
    }

    const uint64 language = SpaceKey(NameSpaceKind::Language, 0);
    result.kind = K::Typed;
    result.type = TypeOfSymbol(binder_.FindName(language, "Text"));
    return result;
}

bool TypeChecker::RecordLocText(const CheckContext& context, uint32 node, StringView key,
                                StringView source, StringView note, uint32 maxChars) noexcept {
    Compilation& c = compilation_;
    const uint32 offset = c.trees_[context.module].Node(node).span.begin;
    // 같은 식을 다시 검사해도(초기값 미리 정하기 등) 한 번만 싣는다. 같은 키의 다른 원문은
    // S0432다(같은 원문은 같은 문구의 재사용).
    usize position = c.locTexts_.Size();
    for (usize index = 0; index < c.locTexts_.Size(); ++index) {
        const Compilation::LocTextRef& entry = c.locTexts_[index];
        if (entry.module == context.module && entry.offset == offset) {
            return true;
        }

        if (position == c.locTexts_.Size() &&
            (entry.module > context.module ||
             (entry.module == context.module && entry.offset > offset))) {
            position = index;
        }
    }

    for (const Compilation::LocTextRef& entry : c.locTexts_) {
        if (c.Text(entry.key) != key || c.Text(entry.source) == source) {
            continue;
        }

        StringBuilder<CompilationMessageInlineBytes> message(allocator_);
        message.AppendFormat("Key '{}' already has another source text.", key);
        if (binder_.Succeeded(message)) {
            Report(context, DiagnosticCode::LocKeyConflict, node, message.View(),
                   "A key names one text; translations are kept by key.",
                   "Use another key, or the same source text.");
        }

        break;
    }

    const auto append = [&](StringView text, Compilation::TextRef& out) noexcept {
        out.offset = static_cast<uint32>(c.text_.Size());
        out.length = static_cast<uint32>(text.ByteCount());
        if (auto appended = c.text_.TryAppend(Span<const char>(text.Data(), text.ByteCount()));
            !appended) {
            binder_.error_ = appended.Error();
            return false;
        }

        return true;
    };
    Compilation::LocTextRef entry;
    entry.module = context.module;
    entry.offset = offset;
    entry.maxChars = maxChars;
    if (!append(key, entry.key) || !append(source, entry.source) || !append(note, entry.note)) {
        return false;
    }

    if (auto inserted = c.locTexts_.TryInsert(entry, position); !inserted) {
        binder_.error_ = inserted.Error();
        return false;
    }

    return true;
}

} // namespace rocks::sparks::detail

namespace rocks::sparks {

LocText Compilation::LocTextAt(uint32 index) const noexcept {
    const LocTextRef& entry = locTexts_[index];
    LocText out;
    out.module = entry.module;
    out.location = sources_->Get(modules_[entry.module].source).Locate(entry.offset);
    out.key = Text(entry.key);
    out.source = Text(entry.source);
    out.note = Text(entry.note);
    out.maxChars = entry.maxChars;
    return out;
}

} // namespace rocks::sparks
