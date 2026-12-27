#include <ScriptRuntime/ScriptHost.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextKey.h>
#include <Localization/TextPattern.h>
#include <Platform/Memory.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>

// 내장 Text 공급자다(Docs/Design/ScriptRuntime/19-EI5b.ko.md 23.2절 b-D5–b-D8): `Loc(...)` 리터럴
// (bind는 글자 `키\n원문`과 인자 표를 현지화 규칙으로 다시 대조하고 패턴 Text를 만든다, make는
// `Text::Format`), `Text.Find`(스크립트 `Loc` 표 → C++ 코드 문구),
// `Text.ToUpper`·`ToLower`(23.15절), VM Text 버퍼의 host 값(host allocator의 엔진 Text — 해제
// hook이 놓는다).
namespace rocks {

namespace {

constexpr LogCategory LogScriptHostTexts{"ScriptHost"};
constexpr uint8 LocBufBank = static_cast<uint8>(sparks::BytecodeBank::Buf);

// 내장 Text 함수다. 번호가 묶음 값이다. 서술자는 SparksVm 6a절의 글자다(`s` string, `zb1` `Text`,
// `?<zb1>` `Text?`).
constexpr uint64 TextFindFunction = 0;
constexpr uint64 TextUpperFunction = 1;
constexpr uint64 TextLowerFunction = 2;

struct TextFunctionShape {
    StringView name;
    StringView descriptor;
    uint64 function;
};

constexpr TextFunctionShape TextFunctionShapes[] = {
    {"Text.Find", "s>?<zb1>", TextFindFunction},
    {"Text.ToUpper", "zb1>zb1", TextUpperFunction},
    {"Text.ToLower", "zb1>zb1", TextLowerFunction},
};

// 인자 표 항목의 쓰임 글자(SparksBytecode NEWLIT — bank 글자 뒤)다.
struct LocKindCode {
    char bank;
    StringView code;
    uint8 kind; // ScriptHost::LocArgumentKind
};

// LocArgumentKind 순서(Signed·Unsigned·Real·String·Text)의 번호다.
constexpr uint8 LocSigned = 0;
constexpr uint8 LocUnsigned = 1;
constexpr uint8 LocReal = 2;
constexpr uint8 LocString = 3;
constexpr uint8 LocText = 4;

constexpr LocKindCode LocKindCodes[] = {
    {'s', "i8", LocSigned},    {'s', "i16", LocSigned},   {'s', "i32", LocSigned},
    {'s', "i64", LocSigned},   {'s', "u8", LocUnsigned},  {'s', "u16", LocUnsigned},
    {'s', "u32", LocUnsigned}, {'s', "u64", LocUnsigned}, {'s', "f32", LocReal},
    {'s', "f64", LocReal},     {'b', "s", LocString},     {'b', "t", LocText},
};

// 서식 자리 쓰임과 넘긴 값 종류가 맞는지다(23.2절 b-D2 — 컴파일러 S0431과 같은 규칙).
bool LocKindFits(TextArgumentUse use, uint8 kind) noexcept {
    if (use == TextArgumentUse::Number) {
        return kind == LocSigned || kind == LocUnsigned || kind == LocReal;
    }

    if (use == TextArgumentUse::Text) {
        return kind == LocString || kind == LocText;
    }

    // 날짜·시각·기간·금액 자리에 넘길 스크립트 값 타입이 없다(현지화 5.7절·5.8절).
    return use == TextArgumentUse::Any;
}

// 함수의 결과 문구를 창의 첫 Buf 자리에 놓는다(빈 Text는 null). 할당 실패는 call의 오류다.
sparks::VmFaultKind PutTextResult(ScriptHost& host, sparks::VmHostCall& call,
                                  const Text& text) noexcept {
    auto made = host.TextBufferOf(call.Execution(), text);
    if (!made) {
        if (made.Error() == ErrorCode::OutOfMemory) {
            call.Fail(ErrorCode::OutOfMemory);
            return sparks::VmFaultKind::None;
        }

        return sparks::VmFaultKind::ContractViolation;
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

} // namespace

ScriptHost::~ScriptHost() noexcept {
    for (LocPattern& pattern : locPatterns_) {
        if (pattern.text != nullptr) {
            pattern.text->~Text();
            static_cast<void>(allocator_->Deallocate(pattern.text));
            pattern.text = nullptr;
        }
    }
}

void ScriptHost::ReleaseTextValue(void* context, uint64 value) noexcept {
    // NewText에 준 값만 온다(VM 계약 — 0이 아니다).
    ScriptHost& host = *static_cast<ScriptHost*>(context);
    Text* text = reinterpret_cast<Text*>(static_cast<usize>(value));
    text->~Text();
    static_cast<void>(host.allocator_->Deallocate(text));
}

Result<sparks::VmBuffer*> ScriptHost::TextBufferOf(sparks::VmExecution& execution,
                                                   const Text& text) noexcept {
    using Out = Result<sparks::VmBuffer*>;
    // 보일 글자가 없는 Text는 null 하나다(b-D5 — 빈 Text·`Text?` 없음이 같다).
    if (!text.IsValid() || text.IsEmpty()) {
        return Out::Success(nullptr);
    }

    auto memory = allocator_->Allocate(sizeof(Text), alignof(Text));
    if (!memory) {
        return Out::Failure(memory.Error());
    }

    Text* held = ::new (memory.Value()) Text(text.Clone());
    auto made = execution.NewText(static_cast<uint64>(reinterpret_cast<usize>(held)));
    if (!made) {
        held->~Text();
        static_cast<void>(allocator_->Deallocate(held));
        if (made.Error() == ErrorCode::WrongContext) {
            Log::Error(LogScriptHostTexts,
                       "A Sparks Text value cannot be made: the VM execution has no Text release "
                       "hook (VmExecution::SetHostValueHooks with ScriptHost::ReleaseTextValue)");
        }

        return Out::Failure(made.Error());
    }

    return Out::Success(made.Value());
}

bool ScriptHost::SameTextValue(void*, uint64 left, uint64 right) noexcept {
    // 값 같음은 엔진 Text의 이력 구조 같음이다(UE FText::IdenticalTo — 23.11절).
    const Text& first = *reinterpret_cast<const Text*>(static_cast<usize>(left));
    const Text& second = *reinterpret_cast<const Text*>(static_cast<usize>(right));
    return first.IsIdentical(second);
}

bool ScriptHost::TextOfBuffer(const sparks::VmBuffer* buffer, const Text*& out) noexcept {
    if (buffer == nullptr) {
        out = nullptr;
        return true;
    }

    if (buffer->kind != sparks::VmBufferKind::Text) {
        return false;
    }

    out = reinterpret_cast<const Text*>(static_cast<usize>(sparks::VmTextValue(buffer)));
    return true;
}

Result<uint32> ScriptHost::LocPatternOf(StringView key, StringView source,
                                        StringBuilderBase& reason) noexcept {
    using Out = Result<uint32>;
    if (const uint32* found = locKeys_.Find(key);
        found != nullptr && locPatterns_[*found].source.View() == source) {
        return Out::Success(*found);
    }

    auto pattern = Text::ScriptCode(key, source);
    if (!pattern) {
        if (pattern.Error() == ErrorCode::InvalidArgument) {
            reason.Append("the key or the source text breaks the localization rules");
        }

        return Out::Failure(pattern.Error());
    }

    LocPattern entry(*allocator_);
    if (!entry.key.TryAssign(key) || !entry.source.TryAssign(source)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    auto memory = allocator_->Allocate(sizeof(Text), alignof(Text));
    if (!memory) {
        return Out::Failure(memory.Error());
    }

    entry.text = ::new (memory.Value()) Text(Move(pattern.Value()));
    const uint32 index = static_cast<uint32>(locPatterns_.Size());
    if (auto pushed = locPatterns_.TryPushBack(Move(entry)); !pushed) {
        entry.text->~Text();
        static_cast<void>(allocator_->Deallocate(entry.text));
        return Out::Failure(pushed.Error());
    }

    // 키 색인은 최신 패턴이다(원문이 바뀐 reload — C++ intern 키 색인과 같은 규칙). 옛 패턴은
    // 그것을 묶은 리터럴이 계속 쓴다.
    String keyCopy(*allocator_);
    if (!keyCopy.TryAssign(key)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    if (auto set = locKeys_.InsertOrAssign(Move(keyCopy), index); !set) {
        return Out::Failure(set.Error());
    }

    return Out::Success(index);
}

Result<ScriptLiteralValue> ScriptHost::BindLocLiteral(void* context,
                                                      const ScriptLiteralRequest& request,
                                                      StringBuilderBase& reason) noexcept {
    using Out = Result<ScriptLiteralValue>;
    ScriptHost& host = *static_cast<ScriptHost*>(context);
    // 글자 `키\n원문`(b-D3 — 키 문법에 줄바꿈이 없어 첫 줄바꿈에서 가른다). 바이트코드를 믿지
    // 않는다.
    const StringView glyph = request.text;
    usize split = 0;
    while (split < glyph.ByteCount() && glyph.Data()[split] != '\n') {
        ++split;
    }

    if (split == glyph.ByteCount()) {
        reason.Append("the Loc literal has no source text");
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const StringView key(glyph.Data(), split);
    const StringView source(glyph.Data() + split + 1, glyph.ByteCount() - split - 1);
    if (!IsValidTextKey(key)) {
        reason.AppendFormat("the Loc key '{}' breaks the key rule", key);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    detail::TextPatternArgumentSet parsed;
    if (const TextPatternFailure failure = CheckTextPattern(source, parsed); failure.Failed()) {
        reason.AppendFormat("the source text of '{}' has a format error at byte {}: {}", key,
                            failure.offset, TextPatternErrorName(failure.error));
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 인자 표(`이름=bank 글자 쓰임;…` — 창의 순서)를 읽고 원문 인자와 이름·쓰임을 대조한다.
    LocLiteral literal(*host.allocator_);
    const StringView table = request.namedArguments;
    usize at = 0;
    while (at < table.ByteCount()) {
        usize end = at;
        while (end < table.ByteCount() && table.Data()[end] != ';') {
            ++end;
        }

        const StringView entry(table.Data() + at, end - at);
        usize equals = 0;
        while (equals < entry.ByteCount() && entry.Data()[equals] != '=') {
            ++equals;
        }

        const StringView name(entry.Data(), equals);
        const char bank = equals + 1 < entry.ByteCount() ? entry.Data()[equals + 1] : '\0';
        const StringView code =
            equals + 2 <= entry.ByteCount()
                ? StringView(entry.Data() + equals + 2, entry.ByteCount() - equals - 2)
                : StringView();
        const LocKindCode* kind = nullptr;
        for (const LocKindCode& candidate : LocKindCodes) {
            if (candidate.bank == bank && candidate.code == code) {
                kind = &candidate;
            }
        }

        if (kind == nullptr || name.IsEmpty()) {
            reason.AppendFormat("the Loc argument table entry '{}' is malformed", entry);
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        uint32 place = parsed.count;
        for (uint32 index = 0; index < parsed.count; ++index) {
            place = parsed.Name(index) == name ? index : place;
        }

        if (place == parsed.count) {
            reason.AppendFormat("the Loc argument '{}' is not in the source text of '{}'", name,
                                key);
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        if (!LocKindFits(parsed.Use(place), kind->kind)) {
            reason.AppendFormat("the Loc argument '{}' of '{}' does not fit its place in the "
                                "source text",
                                name, key);
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        for (const LocArgument& before : literal.arguments) {
            if (before.name.View() == name) {
                reason.AppendFormat("the Loc argument '{}' of '{}' is given twice", name, key);
                return Out::Failure(ErrorCode::InvalidArgument);
            }
        }

        LocArgument argument(*host.allocator_);
        if (!argument.name.TryAssign(name)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        argument.kind = static_cast<LocArgumentKind>(kind->kind);
        if (auto pushed = literal.arguments.TryPushBack(Move(argument)); !pushed) {
            return Out::Failure(pushed.Error());
        }

        at = end + 1;
    }

    if (literal.arguments.Size() != parsed.count) {
        for (uint32 index = 0; index < parsed.count; ++index) {
            bool given = false;
            for (const LocArgument& argument : literal.arguments) {
                given = given || argument.name.View() == parsed.Name(index);
            }

            if (!given) {
                reason.AppendFormat("the Loc argument '{}' of '{}' is not given",
                                    parsed.Name(index), key);
                break;
            }
        }

        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto pattern = host.LocPatternOf(key, source, reason);
    if (!pattern) {
        return Out::Failure(pattern.Error());
    }

    literal.pattern = pattern.Value();
    const uint64 value = host.locLiterals_.Size();
    if (auto pushed = host.locLiterals_.TryPushBack(Move(literal)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    ScriptLiteralValue out;
    out.value = value;
    out.bank = LocBufBank;
    out.slots = 1;
    return Out::Success(out);
}

sparks::VmFaultKind ScriptHost::MakeLocLiteral(void* context, uint64 value,
                                               sparks::VmHostCall& call) noexcept {
    ScriptHost& host = *static_cast<ScriptHost*>(context);
    if (value >= host.locLiterals_.Size() || call.Buffers().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const LocLiteral& literal = host.locLiterals_[value];
    const Text& pattern = *host.locPatterns_[literal.pattern].text;
    Text result;
    if (literal.arguments.IsEmpty()) {
        result = pattern.Clone();
    } else {
        // 인자 값(창의 bank별 순서)을 Format 인자로 바꾼다(b-D7). Text 인자는 holders가 Format 동안
        // 쥔다(미리 잡아 옮기지 않는다 — TextArgument가 주소를 빌린다).
        Array<Text> holders(*host.allocator_);
        Array<TextArgument> arguments(*host.allocator_);
        if (!holders.TryReserve(literal.arguments.Size()) ||
            !arguments.TryReserve(literal.arguments.Size())) {
            call.Fail(ErrorCode::OutOfMemory);
            return sparks::VmFaultKind::None;
        }

        usize scalar = 0;
        usize buffer = 0;
        for (const LocArgument& argument : literal.arguments) {
            const StringView name = argument.name.View();
            if (argument.kind == LocArgumentKind::Signed ||
                argument.kind == LocArgumentKind::Unsigned ||
                argument.kind == LocArgumentKind::Real) {
                if (scalar >= call.Scalars().Size()) {
                    return sparks::VmFaultKind::ContractViolation;
                }

                const uint64 bits = call.Scalars()[scalar++];
                const bool pushed =
                    argument.kind == LocArgumentKind::Signed
                        ? static_cast<bool>(
                              arguments.TryPushBack(TextArgument{name, static_cast<int64>(bits)}))
                    : argument.kind == LocArgumentKind::Unsigned
                        ? static_cast<bool>(arguments.TryPushBack(TextArgument{name, bits}))
                        : static_cast<bool>(arguments.TryPushBack(
                              TextArgument{name, platform::BitCast<double>(bits)}));
                if (!pushed) {
                    call.Fail(ErrorCode::OutOfMemory);
                    return sparks::VmFaultKind::None;
                }

                continue;
            }

            if (buffer >= call.Buffers().Size()) {
                return sparks::VmFaultKind::ContractViolation;
            }

            const sparks::VmBuffer* slot = call.Buffers()[buffer++];
            Text held;
            if (argument.kind == LocArgumentKind::String) {
                if (slot != nullptr && slot->kind != sparks::VmBufferKind::String) {
                    return sparks::VmFaultKind::ContractViolation;
                }

                const StringView text = sparks::VmStringOf(slot);
                if (text.ByteCount() > MaxTextSourceBytes) {
                    Log::Error(LogScriptHostTexts,
                               "Sparks Loc argument '{Name}' is a string of {Bytes} bytes, past "
                               "the Text limit {Limit}",
                               name, text.ByteCount(), MaxTextSourceBytes);
                    return sparks::VmFaultKind::ContractViolation;
                }

                held = Text::FromValue(text);
            } else {
                const Text* text = nullptr;
                if (!TextOfBuffer(slot, text)) {
                    return sparks::VmFaultKind::ContractViolation;
                }

                // 빈 Text(null)는 보일 글자 없는 값으로 넘긴다(Format은 빈 Text 인자가 Fatal —
                // b-D7).
                held = text != nullptr ? text->Clone() : Text::FromValue(StringView());
            }

            if (!holders.TryPushBack(Move(held)) ||
                !arguments.TryPushBack(TextArgument{name, holders[holders.Size() - 1]})) {
                call.Fail(ErrorCode::OutOfMemory);
                return sparks::VmFaultKind::None;
            }
        }

        result = Text::Format(pattern, arguments.View());
        if (!result.IsValid()) {
            call.Fail(ErrorCode::OutOfMemory);
            return sparks::VmFaultKind::None;
        }
    }

    return PutTextResult(host, call, result);
}

bool ScriptHost::IsTextFunction(StringView name) noexcept {
    for (const TextFunctionShape& shape : TextFunctionShapes) {
        if (shape.name == name) {
            return true;
        }
    }

    return false;
}

Result<uint64> ScriptHost::BindTextFunction(void*, StringView name, StringView descriptor, TypeId,
                                            StringBuilderBase& reason) noexcept {
    for (const TextFunctionShape& shape : TextFunctionShapes) {
        if (shape.name == name && shape.descriptor == descriptor) {
            return Result<uint64>::Success(shape.function);
        }
    }

    reason.AppendFormat("unknown Text function shape '{}'", descriptor);
    return Result<uint64>::Failure(ErrorCode::InvalidArgument);
}

sparks::VmFaultKind ScriptHost::CallTextFunction(void* context, uint64 function,
                                                 sparks::VmHostCall& call) noexcept {
    ScriptHost& host = *static_cast<ScriptHost*>(context);
    if (call.Buffers().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const sparks::VmBuffer* argument = call.Buffers()[0];
    if (function == TextUpperFunction || function == TextLowerFunction) {
        // `text.ToUpper()`·`text.ToLower()`: 글자로 풀지 않고 바꾸어 보이는 문구를 만든다(b-D10).
        const Text* text = nullptr;
        if (!TextOfBuffer(argument, text)) {
            return sparks::VmFaultKind::ContractViolation;
        }

        if (text == nullptr) {
            return PutTextResult(host, call, Text());
        }

        return PutTextResult(host, call,
                             function == TextUpperFunction ? text->ToUpper() : text->ToLower());
    }

    // `Text.Find(key): Text?` — 스크립트 `Loc` 표의 최신 패턴, 없으면 C++ 코드 문구(b-D8). 키 문법
    // 밖·없는 키는 없음(null)이다(Warning 없이 — 실행 중 문자열 조회).
    if (argument != nullptr && argument->kind != sparks::VmBufferKind::String) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const StringView key = sparks::VmStringOf(argument);
    Text found;
    if (const uint32* index = host.locKeys_.Find(key); index != nullptr) {
        found = host.locPatterns_[*index].text->Clone();
    } else if (auto code = Text::FindCodeText(key); code) {
        found = Move(code.Value());
    } else if (code.Error() == ErrorCode::OutOfMemory) {
        call.Fail(ErrorCode::OutOfMemory);
        return sparks::VmFaultKind::None;
    }

    return PutTextResult(host, call, found);
}

} // namespace rocks
