#include "FakeHost.h"

#include <Core/Text/NumberText.h>

// 가짜 host의 구현이다(Docs/Design/SparksVm.ko.md 6.3절). 서술자는 schema 타입 표기에서 따로
// 만들어 컴파일러가 실은 서술자와 글자로 대조한다(같은 규칙의 독립 구현 — 6.1절 서술자 대조).

namespace rocks::sparks::conformance::detail {

namespace {

constexpr uint32 FakeHandleShift = 32;
constexpr uint64 FakeGenerationMask = NumericLimits<uint32>::Max();
constexpr uint8 FakeScalarBank = 0;
constexpr uint8 FakeRefBank = 1;
constexpr uint8 FakeBufBank = 2;
constexpr uint32 FakeMaxSlots = 32;
constexpr uint32 FakeMaxBaseDepth = 64;

struct FakeLetter {
    StringView name;
    StringView code;
};

constexpr FakeLetter FakeLetters[] = {
    {"bool", "b"},     {"int8", "i8"},    {"int16", "i16"},   {"int32", "i32"},
    {"int64", "i64"},  {"int", "i64"},    {"uint8", "u8"},    {"uint16", "u16"},
    {"uint32", "u32"}, {"uint64", "u64"}, {"float32", "f32"}, {"float64", "f64"},
    {"float", "f64"},  {"vec2", "v2"},    {"vec3", "v3"},     {"vec4", "v4"},
    {"quat", "q"},     {"Rotator", "r"},  {"Color", "c"},     {"Transform", "t"},
    {"mat4", "m"},     {"string", "s"},   {"Tag", "n"},       {"Clock", "e"}};

// 서술자 단순 글자의 배치다(긴 것 먼저 찾는다).
struct FakeCode {
    StringView code;
    uint8 bank;
    uint8 slots;
};

constexpr FakeCode FakeCodes[] = {
    {"b", 0, 1},   {"i8", 0, 1},  {"i16", 0, 1}, {"i32", 0, 1}, {"i64", 0, 1}, {"u8", 0, 1},
    {"u16", 0, 1}, {"u32", 0, 1}, {"u64", 0, 1}, {"f32", 0, 1}, {"f64", 0, 1}, {"e", 0, 1},
    {"n", 0, 1},   {"v2", 0, 2},  {"v3", 0, 3},  {"v4", 0, 4},  {"q", 0, 4},   {"r", 0, 3},
    {"c", 0, 4},   {"t", 0, 10},  {"m", 0, 16},  {"s", 2, 1},   {"st", 2, 1},  {"x", 1, 1},
    {"w", 1, 1},   {"void", 0, 0}};

// 서술자 text[at]부터 타입 하나를 읽는다(끝 위치·bank·slot 수). 틀리면 false.
bool FakeReadType(StringView text, usize& at, uint8& bank, uint8& slots) noexcept {
    const usize size = text.ByteCount();
    const char head = at < size ? text.Data()[at] : '\0';
    if ((head == 'A' || head == 'S' || head == 'M' || head == 'R' || head == '?') &&
        at + 1 < size && text.Data()[at + 1] == '<') {
        at += 2;
        uint8 innerBank = 0;
        uint8 innerSlots = 0;
        if (!FakeReadType(text, at, innerBank, innerSlots)) {
            return false;
        }

        if (head == 'M') {
            uint8 valueBank = 0;
            uint8 valueSlots = 0;
            if (at >= size || text.Data()[at] != ',' ||
                !FakeReadType(text, ++at, valueBank, valueSlots)) {
                return false;
            }
        }

        if (at >= size || text.Data()[at] != '>') {
            return false;
        }

        ++at;
        const bool scalar = innerBank == FakeScalarBank;
        if (head == 'R' || head == '?') {
            bank = head == '?' && !scalar ? innerBank : scalar ? FakeScalarBank : FakeBufBank;
            slots = static_cast<uint8>(scalar ? 1 + innerSlots : 1);
            return slots <= FakeMaxSlots;
        }

        bank = FakeBufBank;
        slots = 1;
        return true;
    }

    const FakeCode* best = nullptr;
    for (const FakeCode& code : FakeCodes) {
        if (at + code.code.ByteCount() <= size &&
            StringView(text.Data() + at, code.code.ByteCount()) == code.code &&
            (best == nullptr || code.code.ByteCount() > best->code.ByteCount())) {
            best = &code;
        }
    }

    if (best == nullptr) {
        return false;
    }

    at += best->code.ByteCount();
    bank = best->bank;
    slots = best->slots;
    return true;
}

StringView FakeTrim(StringView text) noexcept {
    usize begin = 0;
    usize end = text.ByteCount();
    while (begin < end && text.Data()[begin] == ' ') {
        ++begin;
    }

    while (end > begin && text.Data()[end - 1] == ' ') {
        --end;
    }

    return StringView(text.Data() + begin, end - begin);
}

// `Owner.Member<…>`에서 타입 인자를 뗀다.
StringView FakeBaseName(StringView name) noexcept {
    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (name.Data()[index] == '<') {
            return StringView(name.Data(), index);
        }
    }

    return name;
}

// `Owner.Member`를 둘로 나눈다(점이 없으면 owner가 비었다).
void FakeSplit(StringView name, StringView& owner, StringView& member) noexcept {
    for (usize index = name.ByteCount(); index > 0; --index) {
        if (name.Data()[index - 1] == '.') {
            owner = StringView(name.Data(), index - 1);
            member = StringView(name.Data() + index, name.ByteCount() - index);
            return;
        }
    }

    owner = StringView();
    member = name;
}

// schema 타입 이름 name을 찾는다.
const SchemaType* FakeFindType(const Compilation& compilation, StringView name,
                               const BindingSchema** schemaOut) noexcept {
    for (uint32 index = 0; index < compilation.SchemaCount(); ++index) {
        if (!compilation.SchemaIsValid(index)) {
            continue;
        }

        const BindingSchema& schema = compilation.Schema(index);
        for (const SchemaType& type : schema.Types()) {
            if (schema.Text(type.name) == name) {
                *schemaOut = &schema;
                return &type;
            }
        }
    }

    return nullptr;
}

// owner 타입의 엔진 함수다. 다른 파일이 `extends`로 더한 함수는 심볼의 schema가 타입의 schema와
// 다르므로 심볼로 찾는다.
const SchemaFunction* FakeFindFunction(const Compilation& compilation, StringView owner,
                                       StringView member,
                                       const BindingSchema** schemaOut) noexcept {
    for (const Symbol& symbol : compilation.Symbols()) {
        if (symbol.kind == SymbolKind::EngineFunction && symbol.name == member &&
            compilation.Symbols()[symbol.owner].name == owner) {
            *schemaOut = &compilation.Schema(symbol.index);
            return &(*schemaOut)->Functions()[symbol.item];
        }
    }

    return nullptr;
}

} // namespace

FakeHost::FakeHost(Allocator& allocator, const Compilation& compilation) noexcept
    : allocator_(&allocator), compilation_(compilation), bindings_(allocator), objects_(allocator),
      names_(allocator), texts_(allocator), trace_(allocator) {
    // 묶음 번호 0은 비워 둔다(AppendName의 type 0은 Name·Tag다).
    if (!bindings_.TryPushBack(FakeBinding(allocator))) {
        outOfMemory_ = true;
    }
}

// schema 타입 표기 text의 서술자를 out에 쓴다(타입 매개변수 이름은 `x`). 모르는 타입은 false.
static bool FakeDescribe(const Compilation& compilation, StringView text,
                         Span<const StringView> typeParameters, StringBuilderBase& out) noexcept {
    text = FakeTrim(text);
    if (text.IsEmpty()) {
        out.Append("void");
        return true;
    }

    if (text.EndsWith("?")) {
        out.Append("?<");
        const bool inner = FakeDescribe(compilation, StringView(text.Data(), text.ByteCount() - 1),
                                        typeParameters, out);
        out.Append(">");
        return inner;
    }

    for (const StringView parameter : typeParameters) {
        if (parameter == text) {
            out.Append("x");
            return true;
        }
    }

    for (const FakeLetter& letter : FakeLetters) {
        if (letter.name == text) {
            out.Append(letter.code);
            return true;
        }
    }

    // 묶음 타입: Array<T>·Set<T>·Map<K, V>·Result<T>와 표준 복제 컨테이너.
    struct Generic {
        StringView prefix;
        StringView code;
    };
    constexpr Generic Generics[] = {{"Array<", "A<"},  {"Set<", "S<"},      {"Map<", "M<"},
                                    {"Result<", "R<"}, {"NetArray<", "N<"}, {"NetList<", "N<"},
                                    {"NetSet<", "S<"}, {"NetMap<", "M<"}};
    for (const Generic& generic : Generics) {
        if (!text.StartsWith(generic.prefix) || !text.EndsWith(">")) {
            continue;
        }

        const StringView inner(text.Data() + generic.prefix.ByteCount(),
                               text.ByteCount() - generic.prefix.ByteCount() - 1);
        out.Append(generic.code);
        usize depth = 0;
        usize begin = 0;
        bool ok = true;
        for (usize index = 0; index <= inner.ByteCount(); ++index) {
            const char c = index < inner.ByteCount() ? inner.Data()[index] : ',';
            depth += c == '<' ? 1 : 0;
            depth -= c == '>' && depth > 0 ? 1 : 0;
            if (c == ',' && depth == 0) {
                ok =
                    ok && FakeDescribe(compilation, StringView(inner.Data() + begin, index - begin),
                                       typeParameters, out);
                if (index < inner.ByteCount()) {
                    out.Append(",");
                }

                begin = index + 1;
            }
        }

        out.Append(">");
        return ok;
    }

    const BindingSchema* schema = nullptr;
    const SchemaType* type = FakeFindType(compilation, text, &schema);
    if (type == nullptr) {
        return false;
    }

    out.Append(type->kind == SchemaTypeKind::Enum     ? "e"
               : type->kind == SchemaTypeKind::Struct ? "st"
                                                      : "x");
    return true;
}

Result<VmHostBinding> FakeHost::Bind(const VmBindRequest& original,
                                     StringBuilderBase& reason) noexcept {
    // 엔진 함수의 기반 구현 호출(`base.F` — ScriptRuntime 41장 33.8.2)은 엔진 함수와 같이 묶고
    // 부른다(가짜 host에는 C++ 기반 구현이 따로 없다 — 엔진 함수 호출과 같은 결과).
    // 주의: 가짜 host가 엔진 가상 호출을 Sparks 재정의로 보내게 되면(EI10d·e) 이 치환을 그대로 두면
    // `base.F`가 재정의로 돌아와 끝없이 되부른다. 그때는 binding에 기반 호출 표지를 두고 dispatch를
    // 건너뛴다(41장 33.8.10 리뷰 S3).
    VmBindRequest request = original;
    if (request.kind == BytecodeRefKind::NativeBaseFunction) {
        request.kind = BytecodeRefKind::NativeFunction;
    }

    // 엔진 Event(ScriptRuntime 13장 d1-D2): 묶음 번호와 정규 key만 준다. key 글자는 참조 이름
    // 그대로다(모듈 문자열 표 — 실행기가 모듈을 시험 끝까지 쥔다). 연결 통지는 받지 않는다(golden의
    // `emit #n.Event(...)`는 Emit으로 들어온다). 번호는 0이 아니어야 하므로 표 번호 + 1이다.
    if (request.kind == BytecodeRefKind::Event) {
        FakeBinding event(*allocator_);
        event.kind = request.kind;
        if (!event.name.TryAssign(request.name) ||
            !bindings_.TryPushBack(static_cast<FakeBinding&&>(event))) {
            return Result<VmHostBinding>::Failure(ErrorCode::OutOfMemory);
        }

        VmHostBinding result;
        result.id = bindings_.Size();
        result.eventKey.name = request.name;
        return Result<VmHostBinding>::Success(result);
    }

    // host 언어 함수(`Tag.Find`·`TagSet.Has` 등 — ScriptRuntime 22절 a-D3): 묶되 부르면
    // ContractViolation이다(가짜 host는 엔진 사전이 없다 — golden 실행기의 기존 동작).
    if (request.kind == BytecodeRefKind::LanguageFunction) {
        FakeBinding language(*allocator_);
        language.kind = request.kind;
        if (!language.name.TryAssign(request.name) ||
            !language.descriptor.TryAssign(request.descriptor) ||
            !bindings_.TryPushBack(static_cast<FakeBinding&&>(language))) {
            return Result<VmHostBinding>::Failure(ErrorCode::OutOfMemory);
        }

        VmHostBinding result;
        result.id = bindings_.Size() - 1;
        return Result<VmHostBinding>::Success(result);
    }

    FakeBinding binding(*allocator_);
    binding.kind = request.kind;
    StringView owner;
    StringView member;
    FakeSplit(FakeBaseName(request.name), owner, member);
    StringBuilder<256> expected(*allocator_);
    StringView resultType;
    switch (request.kind) {
    case BytecodeRefKind::NativeFunction: {
        const BindingSchema* schema = nullptr;
        const SchemaFunction* function = FakeFindFunction(compilation_, owner, member, &schema);
        if (function == nullptr) {
            reason.AppendFormat("no engine function '{}'", request.name);
            return Result<VmHostBinding>::Failure(ErrorCode::NotFound);
        }

        StringView parameters[8];
        uint32 parameterCount = 0;
        for (uint32 index = 0; index < function->typeParameterCount && index < 8; ++index) {
            parameters[parameterCount++] =
                schema->Text(schema->TypeParameters()[function->firstTypeParameter + index].name);
        }

        const Span<const StringView> typeParameters(parameters, parameterCount);
        bool ok = true;
        bool first = function->isStatic;
        if (!first) {
            expected.Append("x");
        }

        for (uint32 index = 0; index < function->parameterCount; ++index) {
            expected.Append(first ? "" : ",");
            first = false;
            ok =
                ok && FakeDescribe(
                          compilation_,
                          schema->Text(schema->Parameters()[function->firstParameter + index].type),
                          typeParameters, expected);
        }

        expected.Append(">");
        StringView returns = schema->Text(function->returns);
        ok = ok && FakeDescribe(compilation_, returns, typeParameters, expected);
        if (!ok) {
            reason.AppendFormat(
                "the engine function '{}' uses a type the fake host cannot describe", request.name);
            return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
        }

        binding.destroys = member == "RequestDestroy";
        binding.optional = returns.EndsWith("?");
        resultType =
            binding.optional ? StringView(returns.Data(), returns.ByteCount() - 1) : returns;
        for (const StringView parameter : typeParameters) {
            if (parameter == resultType) {
                resultType = request.typeArgument; // 타입 인자를 단 호출의 실제 타입
            }
        }

        if (function->isAsync) {
            binding.slots = 0; // 대기 handle — LC6(호출하면 ContractViolation)
            binding.bank = FakeRefBank;
            binding.literal = 1;
        }

        break;
    }
    case BytecodeRefKind::Field: {
        const BindingSchema* schema = nullptr;
        const SchemaType* type = FakeFindType(compilation_, owner, &schema);
        if (type == nullptr) {
            // Sparks 클래스 필드: schema가 없으므로 서술자의 배치를 그대로 받는다.
            expected.Append(request.descriptor);
            binding.optional = request.descriptor.StartsWith(">?<");
            break;
        }

        const SchemaField* field = nullptr;
        for (uint32 index = 0; index < type->fieldCount; ++index) {
            const SchemaField& candidate = schema->Fields()[type->firstField + index];
            if (schema->Text(candidate.name) == member) {
                field = &candidate;
            }
        }

        if (field == nullptr) {
            reason.AppendFormat("no engine field '{}'", request.name);
            return Result<VmHostBinding>::Failure(ErrorCode::NotFound);
        }

        expected.Append(">");
        const StringView text = schema->Text(field->type);
        if (!FakeDescribe(compilation_, text, Span<const StringView>(), expected)) {
            reason.AppendFormat("the engine field '{}' uses a type the fake host cannot describe",
                                request.name);
            return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
        }

        binding.optional = text.EndsWith("?");
        resultType = binding.optional ? StringView(text.Data(), text.ByteCount() - 1) : text;
        break;
    }
    case BytecodeRefKind::Context:
        expected.Append(">x");
        resultType = request.name;
        break;
    case BytecodeRefKind::Literal: {
        if (request.literal.IsEmpty()) {
            reason.Append("an empty literal");
            return Result<VmHostBinding>::Failure(ErrorCode::InvalidArgument);
        }

        // Tag·Soft<T>는 이름(Scalar), Text(`Loc` — 글자 `키\n원문`)는 Buf, 하드 참조는 객체(Ref)다.
        const bool named = request.name == "Tag" || request.name.StartsWith("Soft<");
        const bool loc = request.name == "Text";
        if (loc) {
            bool split = false;
            for (usize at = 0; at < request.literal.ByteCount() && !split; ++at) {
                split = request.literal.Data()[at] == '\n';
            }

            if (!split) {
                reason.Append("a Loc literal without a source text");
                return Result<VmHostBinding>::Failure(ErrorCode::InvalidArgument);
            }

            if (!binding.arguments.TryAssign(request.namedArguments)) {
                return Result<VmHostBinding>::Failure(ErrorCode::OutOfMemory);
            }
        }

        expected.Append(named ? ">n" : loc ? ">s" : ">x");
        resultType = request.name;
        String text(*allocator_);
        if (!text.TryAssign(request.literal) || !names_.TryPushBack(static_cast<String&&>(text))) {
            return Result<VmHostBinding>::Failure(ErrorCode::OutOfMemory);
        }

        binding.literal = names_.Size();
        break;
    }
    case BytecodeRefKind::VirtualFunction: {
        // Sparks open·override·interface 메서드(schema interface 메서드는 같은 규칙의 서술자).
        expected.Append(request.descriptor);
        break;
    }
    case BytecodeRefKind::Type: {
        // TYPE 없는 Type: 엔진 타입(struct는 bank별 배치) 또는 Sparks 클래스·interface.
        const BindingSchema* schema = nullptr;
        const SchemaType* type = FakeFindType(compilation_, FakeBaseName(request.name), &schema);
        binding.schema = schema;
        binding.schemaType = type;
        if (type != nullptr && type->kind == SchemaTypeKind::Struct) {
            for (uint32 index = 0; index < type->fieldCount; ++index) {
                StringBuilder<64> field(*allocator_);
                const SchemaField& entry = schema->Fields()[type->firstField + index];
                usize at = 0;
                uint8 bank = 0;
                uint8 slots = 0;
                if (!FakeDescribe(compilation_, schema->Text(entry.type), Span<const StringView>(),
                                  field) ||
                    !FakeReadType(field.View(), at, bank, slots)) {
                    reason.AppendFormat("the engine struct '{}' has a field type the fake host "
                                        "cannot describe",
                                        request.name);
                    return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
                }

                binding.structSlots[bank] = static_cast<uint16>(binding.structSlots[bank] + slots);
            }
        }

        expected.Append(">x"); // 값 배치는 쓰지 않는다(아래에서 struct 배치를 돌려준다)
        resultType = request.name;
        break;
    }
    case BytecodeRefKind::StructField: {
        // 엔진 struct 필드: 선언 순으로 bank 묶음(Scalar·Ref·Buf) 안 위치를 매긴다.
        const BindingSchema* schema = nullptr;
        const SchemaType* type = FakeFindType(compilation_, owner, &schema);
        if (type == nullptr || type->kind != SchemaTypeKind::Struct) {
            reason.AppendFormat("no engine struct '{}'", owner);
            return Result<VmHostBinding>::Failure(ErrorCode::NotFound);
        }

        uint16 groups[BytecodeBankCount] = {};
        uint16 within[BytecodeBankCount] = {};
        bool found = false;
        uint8 fieldBank = 0;
        for (uint32 index = 0; index < type->fieldCount; ++index) {
            const SchemaField& entry = schema->Fields()[type->firstField + index];
            StringBuilder<64> field(*allocator_);
            usize at = 0;
            uint8 bank = 0;
            uint8 slots = 0;
            if (!FakeDescribe(compilation_, schema->Text(entry.type), Span<const StringView>(),
                              field) ||
                !FakeReadType(field.View(), at, bank, slots)) {
                reason.AppendFormat(
                    "the engine field '{}' uses a type the fake host cannot describe",
                    request.name);
                return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
            }

            if (schema->Text(entry.name) == member) {
                found = true;
                fieldBank = bank;
                within[bank] = groups[bank];
                expected.Append(">").Append(field.View());
            }

            groups[bank] = static_cast<uint16>(groups[bank] + slots);
        }

        if (!found) {
            reason.AppendFormat("no engine field '{}'", request.name);
            return Result<VmHostBinding>::Failure(ErrorCode::NotFound);
        }

        binding.offset = static_cast<uint16>(within[fieldBank] + (fieldBank >= 1 ? groups[0] : 0) +
                                             (fieldBank >= 2 ? groups[1] : 0));
        break;
    }
    default:
        reason.Append("the fake host does not bind this kind");
        return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
    }

    if (expected.HasFailed()) {
        return Result<VmHostBinding>::Failure(expected.Status().Error());
    }

    if ((request.kind == BytecodeRefKind::NativeFunction ||
         request.kind == BytecodeRefKind::Field || request.kind == BytecodeRefKind::StructField) &&
        expected.View() != request.descriptor) {
        reason.AppendFormat("descriptor '{}' does not match the engine signature '{}'",
                            request.descriptor, expected.View());
        return Result<VmHostBinding>::Failure(ErrorCode::InvalidArgument);
    }

    // 값 배치: 필드·문맥·리터럴은 `>` 뒤 타입, native는 결과(호출 때 쓴다).
    usize at = 0;
    const StringView text = expected.View();
    while (at < text.ByteCount() && text.Data()[at] != '>') {
        ++at;
    }

    // native 서술자의 피연산자 사이 `>`는 없다(`>`는 묶음 닫힘과 겹치므로 top-level만 본다).
    if (request.kind == BytecodeRefKind::NativeFunction ||
        request.kind == BytecodeRefKind::VirtualFunction) {
        usize depth = 0;
        for (at = 0; at < text.ByteCount(); ++at) {
            const char c = text.Data()[at];
            if (c == '<') {
                ++depth;
            } else if (c == '>' && depth > 0) {
                --depth;
            } else if (c == '>') {
                break;
            }
        }
    }

    ++at;
    uint8 bank = 0;
    uint8 slots = 0;
    if (!FakeReadType(text, at, bank, slots)) {
        reason.AppendFormat("cannot read the descriptor '{}'", text);
        return Result<VmHostBinding>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 literal = binding.literal;
    binding.bank = bank;
    binding.slots = slots;
    binding.literal = request.kind == BytecodeRefKind::Literal ? literal : 0;
    binding.createsObject = bank == FakeRefBank && literal == 0;
    if (!binding.name.TryAssign(FakeBaseName(request.name)) ||
        !binding.descriptor.TryAssign(text) || !binding.resultType.TryAssign(resultType) ||
        !bindings_.TryPushBack(static_cast<FakeBinding&&>(binding))) {
        return Result<VmHostBinding>::Failure(ErrorCode::OutOfMemory);
    }

    // async native는 링크하되 부르면 ContractViolation이다(대기는 LC6).
    if (request.kind == BytecodeRefKind::NativeFunction && literal == 1) {
        bindings_[bindings_.Size() - 1].slots = 0;
        bindings_[bindings_.Size() - 1].literal = 1;
    }

    VmHostBinding result;
    result.id = bindings_.Size() - 1;
    result.bank = bank;
    result.slots = slots;
    const FakeBinding& stored = bindings_[bindings_.Size() - 1];
    if (request.kind == BytecodeRefKind::Type) {
        result.bank = 0;
        result.slots = 0;
        for (uint32 group = 0; group < BytecodeBankCount; ++group) {
            result.structSlots[group] = stored.structSlots[group];
        }
    }

    result.offset = stored.offset;
    return Result<VmHostBinding>::Success(result);
}

uint64 FakeHost::HandleOf(uint32 index) const noexcept {
    return (uint64(index + 1) << FakeHandleShift) | objects_[index].generation;
}

FakeObject* FakeHost::Find(uint64 handle) noexcept {
    const uint64 number = handle >> FakeHandleShift;
    if (number == 0 || number > objects_.Size()) {
        return nullptr;
    }

    FakeObject& object = objects_[number - 1];
    return object.alive && object.generation == (handle & FakeGenerationMask) ? &object : nullptr;
}

bool FakeHost::IsAlive(uint64 handle) noexcept {
    return Find(handle) != nullptr;
}

bool FakeHost::IsHeldType(StringView type) const noexcept {
    if (type.EndsWith("?")) {
        type = StringView(type.Data(), type.ByteCount() - 1);
    }

    for (uint32 schema = 0; schema < compilation_.SchemaCount(); ++schema) {
        if (!compilation_.SchemaIsValid(schema)) {
            continue;
        }

        const BindingSchema& entry = compilation_.Schema(schema);
        for (const SchemaType& declared : entry.Types()) {
            if (declared.held && entry.Text(declared.name) == type) {
                return true;
            }
        }
    }

    return false;
}

uint32 FakeHost::HeldLive() const noexcept {
    uint32 count = 0;
    for (const FakeObject& object : objects_) {
        count += object.held ? 1 : 0;
    }

    return count;
}

void FakeHost::ReleaseHeld(uint64 handle) noexcept {
    for (FakeLoad& load : loads_) {
        load.released = load.released || load.request == handle;
    }

    // 기록 글자는 바꾸기 전 handle 상태로 만든다(살아 있던 `#n`).
    StringBuilder<64> text(*allocator_);
    text.Append("release ");
    FormatHandle(text, handle);
    // 장부를 기록보다 먼저 바꾼다(기록 할당이 실패해도 장부는 맞다 — LC6e 리뷰 6).
    FakeObject* target = Find(handle);
    if (target == nullptr || !target->held) {
        ++releaseAnomalies_; // held가 아니거나 이미 멈춘·죽은 handle
    } else {
        target->alive = false;
        target->held = false;
        ++target->generation;
    }

    if (text.HasFailed()) {
        outOfMemory_ = true;
        return;
    }

    Record(text.View());
}

uint64 FakeHost::NewLoadRequest() noexcept {
    const uint64 request = NewObject("LoadRequest");
    if (FakeObject* made = Find(request)) {
        made->held = true; // 로드 요청은 유지 자원이다
    }

    FakeLoad load;
    load.request = request;
    if (request == 0 || !loads_.TryPushBack(load)) {
        outOfMemory_ = true;
        return 0;
    }

    return request;
}

uint64 FakeHost::StartLoadAll(const VmBuffer* list) noexcept {
    const uint64 request = NewLoadRequest();
    if (request == 0) {
        return 0;
    }

    // 원소는 `Soft<T>`의 두 Scalar slot이다(null 목록은 빈 목록).
    StringBuilder<128> text(*allocator_);
    text.Append("loadall [");
    const uint32 count = list == nullptr ? 0 : list->count;
    const uint64* slots =
        list == nullptr ? nullptr : reinterpret_cast<const uint64*>(list->Bytes());
    for (uint32 element = 0; element < count; ++element) {
        text.AppendFormat("{}{}:{}", element == 0 ? "" : ", ", slots[uint64(element) * 2],
                          slots[uint64(element) * 2 + 1]);
    }

    text.Append("] -> ");
    FormatHandle(text, request);
    if (text.HasFailed()) {
        outOfMemory_ = true;
        return request;
    }

    Record(text.View());
    return request;
}

uint64 FakeHost::StartLoad(uint64 assetLo, uint64 assetHi) noexcept {
    const uint64 request = NewLoadRequest();
    if (request == 0) {
        return 0;
    }

    StringBuilder<64> text(*allocator_);
    text.AppendFormat("load {}:{} -> ", assetLo, assetHi);
    FormatHandle(text, request);
    if (text.HasFailed()) {
        outOfMemory_ = true;
        return request;
    }

    Record(text.View());
    return request;
}

VmFaultKind FakeHost::CallSaves(VmHostCall& call, StringView name) noexcept {
    constexpr StringView Prefix = "Saves.";
    const StringView function = FakeBaseName(name);
    const bool creates = function == "Saves.New";
    const bool forgets = function == "Saves.SaveAndForget";
    const bool captures = function == "Saves.CaptureWorld";
    const bool world = captures || function == "Saves.RestoreWorld";
    const bool writes = forgets || function == "Saves.Save" || world;
    const bool named = !creates && function != "Saves.List" && !world;
    if ((!forgets || writes) && call.Refs().Size() < 1) {
        return VmFaultKind::ContractViolation;
    }

    StringBuilder<128> text(*allocator_);
    text.Append("saves ")
        .Append(StringView(name.Data() + Prefix.ByteCount(), name.ByteCount() - Prefix.ByteCount()))
        .Append("(");
    if (writes) {
        if (!IsAlive(call.Refs()[0])) {
            return VmFaultKind::ContractViolation;
        }

        FormatHandle(text, call.Refs()[0]);
        text.Append(named ? ", " : "");
    }

    if (named) {
        if (call.Buffers().Size() < 1 || call.Buffers()[0] == nullptr) {
            return VmFaultKind::ContractViolation;
        }

        text.Append("\"").Append(VmStringOf(call.Buffers()[0])).Append("\"");
    }

    text.Append(") -> ");
    if (forgets) {
        text.Append("void");
    } else if (captures) {
        // `Result<void>`는 Scalar 1칸(코드)이다. 가짜는 늘 성공한다.
        if (call.Scalars().Size() < 1) {
            return VmFaultKind::ContractViolation;
        }

        call.Scalars()[0] = 0;
        text.Append("ok");
    } else {
        // `New<HeroSave>`의 결과 타입은 타입 인자다.
        const usize open = function.ByteCount() + 1;
        const uint64 made =
            creates ? NewObject(name.ByteCount() > open
                                    ? StringView(name.Data() + open, name.ByteCount() - open - 1)
                                    : StringView())
                    : NewLoadRequest();
        if (made == 0) {
            call.Fail(ErrorCode::OutOfMemory);
            return VmFaultKind::None;
        }

        call.Refs()[0] = made;
        FormatHandle(text, made);
    }

    if (text.HasFailed()) {
        outOfMemory_ = true;
        return VmFaultKind::None;
    }

    Record(text.View());
    return VmFaultKind::None;
}

VmHost::LoadState FakeHost::WatchLoad(uint64 request, bool take, VmLoadOutcome& out) noexcept {
    for (FakeLoad& load : loads_) {
        if (load.request == request && !load.released) {
            if (take && load.taken) {
                return LoadState::Taken;
            }

            load.taken = load.taken || take;
            out.value = load.value;
            out.buffer = load.buffer;
            out.error = load.error;
            out.kind = load.kind;
            return load.done ? LoadState::Ready : LoadState::Pending;
        }
    }

    return LoadState::NotRequest;
}

bool FakeHost::CompleteLoad(uint64 request, const VmLoadOutcome& outcome) noexcept {
    for (FakeLoad& load : loads_) {
        if (load.request == request && load.buffer == nullptr) {
            load.done = true;
            load.value = outcome.value;
            load.buffer = outcome.buffer;
            load.error = outcome.error;
            load.kind = outcome.kind;
            return true;
        }
    }

    return false;
}

uint64 FakeHost::NewObject(StringView type) noexcept {
    FakeObject object{String(*allocator_), 1, true, false, Array<FakeFieldValue>(*allocator_)};
    if (!object.type.TryAssign(type) || !objects_.TryPushBack(static_cast<FakeObject&&>(object))) {
        outOfMemory_ = true;
        return 0;
    }

    return HandleOf(static_cast<uint32>(objects_.Size() - 1));
}

uint64 FakeHost::ObjectArgument(uint32 number, StringView type) noexcept {
    if (number == 0) {
        return 0;
    }

    while (objects_.Size() < number) {
        if (NewObject(type) == 0) {
            return 0;
        }
    }

    return HandleOf(number - 1);
}

void FakeHost::FormatHandle(StringBuilderBase& out, uint64 handle) const noexcept {
    const uint64 number = handle >> FakeHandleShift;
    if (handle == 0) {
        out.Append("none");
        return;
    }

    const bool alive = number != 0 && number <= objects_.Size() && objects_[number - 1].alive &&
                       objects_[number - 1].generation == (handle & FakeGenerationMask);
    out.AppendFormat("{}#{}", alive ? "" : "dead", number);
}

FakeFieldValue* FakeHost::FieldOf(FakeObject& object, uint64 binding,
                                  VmExecution& execution) noexcept {
    for (FakeFieldValue& value : object.fields) {
        if (value.binding == binding) {
            return &value;
        }
    }

    FakeFieldValue value;
    value.binding = binding;
    if (!object.fields.TryPushBack(value)) {
        outOfMemory_ = true;
        return nullptr;
    }

    FakeFieldValue& added = object.fields[object.fields.Size() - 1];
    const FakeBinding& field = bindings_[binding];
    if (field.createsObject && !field.optional) {
        // non-null 객체 필드는 처음 읽을 때 그 타입의 하위 객체를 만든다(6.3절). NewObject가
        // objects_를 다시 할당해도 added는 그 객체의 fields 저장소(따로 할당)를 가리켜 그대로다.
        StringBuilder<64> name(*allocator_);
        name.Append(field.resultType.View());
        added.slots[0] = NewObject(name.View());
    }

    // 혼자 도는 프로그램이다: 모든 객체에 권한이 있다(SL 14.2절의 권한 구역이 돈다).
    if (field.kind == BytecodeRefKind::Field && field.name.View().EndsWith(".HasAuthority")) {
        added.slots[0] = 1;
    }

    // non-null 문자열·컨테이너 필드는 그 타입의 0 값(빈 글자·빈 컨테이너 — SL 3.2절)에서
    // 시작한다(필드 기본값 식은 instance 생성 — LC6).
    const StringView descriptor = field.descriptor.View();
    if (field.kind == BytecodeRefKind::Field && field.bank == FakeBufBank && !field.optional &&
        descriptor.ByteCount() > 1) {
        const StringView type(descriptor.Data() + 1, descriptor.ByteCount() - 1);
        VmBuffer* zero = nullptr;
        if (type == "s") {
            auto made = execution.NewString("");
            zero = made ? made.Value() : nullptr;
            outOfMemory_ = outOfMemory_ || !made;
        } else if (type.StartsWith("A<") || type.StartsWith("N<") || type.StartsWith("S<") ||
                   type.StartsWith("M<")) {
            usize at = 2;
            uint8 firstBank = 0;
            uint8 firstSlots = 0;
            uint8 secondBank = 0;
            uint8 secondSlots = 0;
            const bool map = type.StartsWith("M<");
            if (FakeReadType(type, at, firstBank, firstSlots) &&
                (!map || (at < type.ByteCount() && type.Data()[at] == ',' &&
                          FakeReadType(type, ++at, secondBank, secondSlots)))) {
                const uint32 marker =
                    map ? EncodeContainerMarker(secondBank, secondSlots, firstBank, firstSlots)
                        : EncodeContainerMarker(firstBank, firstSlots, 0, 0);
                auto made = execution.NewContainer(type.StartsWith("A<")   ? VmBufferKind::Array
                                                   : type.StartsWith("N<") ? VmBufferKind::NetArray
                                                   : type.StartsWith("S<") ? VmBufferKind::Set
                                                                           : VmBufferKind::Map,
                                                   marker, Span<const uint64>());
                zero = made ? made.Value() : nullptr;
                outOfMemory_ = outOfMemory_ || (!made && made.Error() == ErrorCode::OutOfMemory);
            }
        }

        added.buffer = zero;
    }

    return &added;
}

void FakeHost::Record(StringView text) noexcept {
    String entry(*allocator_);
    if (!entry.TryAssign(text) || !trace_.TryPushBack(static_cast<String&&>(entry))) {
        outOfMemory_ = true;
    }
}

VmFaultKind FakeHost::GetContext(VmHostCall& call) noexcept {
    FakeBinding& binding = bindings_[call.Binding()];
    if (binding.literal == 0) {
        const uint64 created = NewObject(binding.resultType.View());
        if (created == 0) {
            call.Fail(ErrorCode::OutOfMemory);
            return VmFaultKind::None;
        }

        bindings_[call.Binding()].literal = created; // 문맥 객체 handle을 기억한다
    }

    if (call.Refs().Size() < 1) {
        return VmFaultKind::ContractViolation;
    }

    call.Refs()[0] = bindings_[call.Binding()].literal;
    return VmFaultKind::None;
}

VmFaultKind FakeHost::GetField(VmHostCall& call, uint64 object) noexcept {
    FakeObject* target = Find(object);
    if (target == nullptr) {
        return VmFaultKind::ContractViolation;
    }

    FakeFieldValue* value = FieldOf(*target, call.Binding(), call.Execution());
    if (value == nullptr) {
        call.Fail(ErrorCode::OutOfMemory);
        return VmFaultKind::None;
    }

    const FakeBinding& field = bindings_[call.Binding()];
    if (field.bank == FakeBufBank) {
        call.Execution().Retain(value->buffer);
        call.PutBuffer(0, value->buffer);
        return VmFaultKind::None;
    }

    Span<uint64> out = field.bank == FakeScalarBank ? call.Scalars() : call.Refs();
    for (uint32 slot = 0; slot < field.slots && slot < out.Size(); ++slot) {
        out[slot] = value->slots[slot];
    }

    return VmFaultKind::None;
}

VmFaultKind FakeHost::SetField(VmHostCall& call, uint64 object) noexcept {
    FakeObject* target = Find(object);
    if (target == nullptr) {
        return VmFaultKind::ContractViolation;
    }

    FakeFieldValue* value = FieldOf(*target, call.Binding(), call.Execution());
    if (value == nullptr) {
        call.Fail(ErrorCode::OutOfMemory);
        return VmFaultKind::None;
    }

    const FakeBinding& field = bindings_[call.Binding()];
    if (field.bank == FakeBufBank) {
        VmBuffer* next = call.Buffers()[0];
        call.Execution().Retain(next);
        call.Execution().Release(value->buffer);
        value->buffer = next;
        return VmFaultKind::None;
    }

    const Span<uint64> in = field.bank == FakeScalarBank ? call.Scalars() : call.Refs();
    for (uint32 slot = 0; slot < field.slots && slot < in.Size(); ++slot) {
        value->slots[slot] = in[slot];
    }

    return VmFaultKind::None;
}

VmFaultKind FakeHost::CallNative(VmHostCall& call) noexcept {
    const FakeBinding& binding = bindings_[call.Binding()];
    // 로드 요청(ScriptRuntime 29.5절 a1-D2 — 수신자 Soft<T>의 두 slot).
    if (binding.kind == BytecodeRefKind::LanguageFunction &&
        FakeBaseName(binding.name.View()) == "Soft.Load") {
        if (call.Scalars().Size() < 2 || call.Refs().Size() < 1) {
            return VmFaultKind::ContractViolation;
        }

        const uint64 request = StartLoad(call.Scalars()[0], call.Scalars()[1]);
        if (request == 0) {
            call.Fail(ErrorCode::OutOfMemory);
            return VmFaultKind::None;
        }

        call.Refs()[0] = request;
        return VmFaultKind::None;
    }

    // 여러 에셋 로드(25장 29.11절 a3a-D2 — 인자 `Array<Soft<T>>` Buf 1, 결과 요청 Ref 1).
    if (binding.kind == BytecodeRefKind::LanguageFunction &&
        FakeBaseName(binding.name.View()) == "Assets.LoadAll") {
        if (call.Buffers().Size() < 1 || call.Refs().Size() < 1) {
            return VmFaultKind::ContractViolation;
        }

        // 원소는 Scalar 2 slot이다. VM은 버퍼의 모양을 보지 않으므로 host가 본다.
        const VmBuffer* const list = call.Buffers()[0];
        if (list != nullptr && list->count != 0 &&
            (list->kind != VmBufferKind::Array || list->valueBank != 0 || list->valueSlots != 2)) {
            return VmFaultKind::ContractViolation;
        }

        const uint64 request = StartLoadAll(list);
        if (request == 0) {
            call.Fail(ErrorCode::OutOfMemory);
            return VmFaultKind::None;
        }

        call.Refs()[0] = request;
        return VmFaultKind::None;
    }

    if (binding.kind == BytecodeRefKind::LanguageFunction &&
        FakeBaseName(binding.name.View()).StartsWith("Saves.")) {
        return CallSaves(call, binding.name.View());
    }

    // 로드 진행(a3a-D3 — 가짜는 원소를 세지 않는다: 끝났으면 1, 아니면 0).
    if (binding.kind == BytecodeRefKind::LanguageFunction &&
        FakeBaseName(binding.name.View()) == "LoadRequest.Progress") {
        if (call.Refs().Size() < 1 || call.Scalars().Size() < 1) {
            return VmFaultKind::ContractViolation;
        }

        for (const FakeLoad& load : loads_) {
            if (load.request == call.Refs()[0]) {
                call.Scalars()[0] = platform::BitCast<uint64>(load.done ? 1.0 : 0.0);
                return VmFaultKind::None;
            }
        }

        return VmFaultKind::ContractViolation; // 요청이 아니다
    }

    if (binding.literal == 1 || binding.kind == BytecodeRefKind::LanguageFunction) {
        return VmFaultKind::ContractViolation; // async native(대기 — LC6), host 언어 함수(22절)
    }

    // spawn 범위 생성(25장 29.18절 b-D5 — `.run` `spawns`가 클래스를 정했을 때).
    if (spawnSession_ != nullptr && binding.name.View() == "World.Spawn") {
        return Spawn(call);
    }

    // 인자 표기: 서술자의 피연산자마다 창의 값을 읽는다.
    StringBuilder<256> text(*allocator_);
    text.Append(binding.name.View()).Append("(");
    const StringView descriptor = binding.descriptor.View();
    usize at = 0;
    uint32 cursor[3] = {};
    uint64 receiver = 0;
    bool first = true;
    while (at < descriptor.ByteCount() && descriptor.Data()[at] != '>') {
        const usize begin = at;
        uint8 bank = 0;
        uint8 slots = 0;
        if (!FakeReadType(descriptor, at, bank, slots)) {
            return VmFaultKind::ContractViolation;
        }

        const StringView code(descriptor.Data() + begin, at - begin);
        text.Append(first ? "" : ", ");
        const uint32 offset = cursor[bank];
        cursor[bank] += slots;
        if (bank == FakeRefBank) {
            const uint64 handle = offset < call.Refs().Size() ? call.Refs()[offset] : 0;
            receiver = first ? handle : receiver;
            FormatHandle(text, handle);
        } else if (bank == FakeBufBank) {
            const VmBuffer* buffer =
                offset < call.Buffers().Size() ? call.Buffers()[offset] : nullptr;
            if (code == "s" && buffer != nullptr) {
                text.Append("\"").Append(VmStringOf(buffer)).Append("\"");
            } else {
                text.Append(buffer == nullptr ? "none" : "...");
            }
        } else if (offset < call.Scalars().Size()) {
            const uint64 bits = call.Scalars()[offset];
            if (code == "b") {
                text.Append(bits != 0 ? "true" : "false");
            } else if (code == "f32" || code == "f64") {
                text.AppendFormat("{}", platform::BitCast<double>(bits));
            } else if (code.StartsWith("i")) {
                text.AppendFormat("{}", static_cast<int64>(bits));
            } else {
                text.AppendFormat("{}", bits);
            }
        }

        first = false;
        if (at < descriptor.ByteCount() && descriptor.Data()[at] == ',') {
            ++at;
        }
    }

    text.Append(") -> ");
    // 창이 결과를 담지 못하면 계약 위반이다(6.2절 — 링크가 먼저 막지만 host도 쓰기 전에 본다).
    const usize room = binding.bank == FakeRefBank   ? call.Refs().Size()
                       : binding.bank == FakeBufBank ? call.Buffers().Size()
                                                     : call.Scalars().Size();
    if (binding.slots > room) {
        return VmFaultKind::ContractViolation;
    }

    // 객체 수신자(서술자 첫 피연산자 `x`)가 죽었으면 계약 위반이다(SL 8.4절 — thunk가 non-null·
    // 생존을 본다).
    if (descriptor.StartsWith("x") && !IsAlive(receiver)) {
        return VmFaultKind::ContractViolation;
    }

    // 결과: 객체는 새 객체, Buf는 빈 값(문자열은 빈 글자), Scalar는 0.
    if (binding.slots == 0) {
        text.Append("void");
    } else if (binding.bank == FakeRefBank) {
        const uint64 created = NewObject(binding.resultType.View());
        if (created == 0) {
            call.Fail(ErrorCode::OutOfMemory);
            return VmFaultKind::None;
        }

        if (IsHeldType(binding.resultType.View())) {
            Find(created)->held = true; // 획득한 유지 자원(G1 장부 — 실패 출구는 아래에서 지운다)
        }

        call.Refs()[0] = created;
        FormatHandle(text, created);
    } else if (binding.bank == FakeBufBank) {
        const StringView result(descriptor.Data() + at + 1, descriptor.ByteCount() - at - 1);
        VmBuffer* made = nullptr;
        if (result == "s") {
            auto created = call.Execution().NewString("");
            if (!created) {
                call.Fail(created.Error());
                return VmFaultKind::None;
            }

            made = created.Value();
        }

        call.PutBuffer(0, made);
        text.Append(made == nullptr ? "none" : "\"\"");
    } else {
        for (uint32 slot = 0; slot < binding.slots; ++slot) {
            call.Scalars()[slot] = 0;
        }

        const StringView result(descriptor.Data() + at + 1, descriptor.ByteCount() - at - 1);
        text.Append(result == "b" ? "false" : "0");
    }

    if (binding.destroys) {
        if (FakeObject* target = Find(receiver)) {
            target->alive = false;
            ++target->generation;
        }
    }

    if (text.HasFailed()) {
        // 호출이 실패로 끝나면 획득도 없다(장부를 되돌린다 — LC6e 리뷰 6).
        if (binding.bank == FakeRefBank && binding.slots != 0 && !call.Refs().IsEmpty()) {
            if (FakeObject* made = Find(call.Refs()[0])) {
                made->held = false;
            }
        }

        call.Fail(text.Status().Error());
        return VmFaultKind::None;
    }

    Record(text.View());
    if (outOfMemory_) {
        call.Fail(ErrorCode::OutOfMemory);
    }

    return VmFaultKind::None;
}

VmFaultKind FakeHost::Spawn(VmHostCall& call) noexcept {
    if (call.Refs().IsEmpty()) {
        return VmFaultKind::ContractViolation;
    }

    VmSession& session = *spawnSession_;
    auto scope = session.BeginSpawn();
    if (!scope) {
        // 깊이 상한은 부른 조각의 예산 초과다(29.18절 b-D3).
        Record("spawn -> nesting limit");
        return scope.Error() == ErrorCode::CapacityExceeded ? VmFaultKind::BudgetExceeded
                                                            : VmFaultKind::ContractViolation;
    }

    const uint64 handle = NewObject(spawnType_.View());
    uint64 spawned = 0;
    StringBuilder<128> text(*allocator_);
    text.Append("spawn ");
    FormatHandle(text, handle);
    text.Append(" -> ");
    if (handle == 0) {
        call.Fail(ErrorCode::OutOfMemory);
    } else if (auto attached = session.AttachInstance(handle, *spawnModule_, spawnClass_, nullptr);
               !attached) {
        call.Fail(attached.Error());
    } else {
        const uint32 instance = attached.Value();
        // `$init` → Awake → Enable(spawning). 첫 fault에서 멈추고 뗀다.
        const char* stage = "init";
        auto ran = session.RunInit(instance);
        if (ran && ran.Value().outcome == VmOutcome::Returned) {
            stage = "awake";
            ran = session.RunLifecycleHook(instance, BytecodeHookKind::Awake, true, {});
        }

        if (ran && ran.Value().outcome == VmOutcome::Returned) {
            stage = "enable";
            ran = session.RunLifecycleHook(instance, BytecodeHookKind::Enable, true, {});
        }

        if (!ran) {
            call.Fail(ran.Error());
            static_cast<void>(session.Detach(instance));
        } else if (ran.Value().outcome != VmOutcome::Returned) {
            text.AppendFormat("{} fault {} (null)", stage, VmFaultKindName(ran.Value().fault.kind));
            if (auto detached = session.Detach(instance); !detached) {
                call.Fail(detached.Error());
            }

            if (FakeObject* object = Find(handle)) {
                object->alive = false;
                ++object->generation;
            }
        } else {
            spawned = handle;
            text.Append("ok");
        }
    }

    if (auto ended = session.EndSpawn(scope.Value()); !ended) {
        call.Fail(ended.Error());
    }

    call.Refs()[0] = spawned;
    if (text.HasFailed()) {
        call.Fail(text.Status().Error());
    } else if (call.Error() == ErrorCode::None) {
        Record(text.View());
    }

    return VmFaultKind::None;
}

VmFaultKind FakeHost::MakeLiteral(VmHostCall& call) noexcept {
    const FakeBinding& binding = bindings_[call.Binding()];
    if (binding.resultType.View() == "Text") {
        return MakeText(call, binding);
    }

    if ((binding.bank == FakeScalarBank ? call.Scalars().Size() : call.Refs().Size()) < 1) {
        return VmFaultKind::ContractViolation;
    }

    if (binding.bank == FakeScalarBank) {
        call.Scalars()[0] = binding.literal;
        return VmFaultKind::None;
    }

    const uint64 created = NewObject(binding.resultType.View());
    if (created == 0) {
        call.Fail(ErrorCode::OutOfMemory);
        return VmFaultKind::None;
    }

    call.Refs()[0] = created;
    return VmFaultKind::None;
}

VmFaultKind FakeHost::MakeText(VmHostCall& call, const FakeBinding& binding) noexcept {
    const StringView glyph = names_[binding.literal - 1].View();
    usize split = 0;
    while (glyph.Data()[split] != '\n') {
        ++split;
    }

    const StringView source(glyph.Data() + split + 1, glyph.ByteCount() - split - 1);
    const StringView table = binding.arguments.View();
    StringBuilder<128> text(*allocator_);
    // 원문의 `{이름}`(이름은 글자·숫자만)을 인자 표에서 찾아 값으로 바꾼다. 결과 글자가 비어도
    // null이 아니다(엔진 `Loc`은 푼 뒤에야 비었는지 안다 — ScriptRuntime 23.9절). 인자 표 순서가
    // 창의 bank별 순서다(SparksBytecode NEWLIT).
    auto append = [&](StringView name) noexcept {
        uint32 scalar = 0;
        uint32 buffer = 0;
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

            if (equals + 1 >= entry.ByteCount()) {
                return false;
            }

            const char bank = entry.Data()[equals + 1];
            const StringView kind(entry.Data() + equals + 2, entry.ByteCount() - equals - 2);
            if (StringView(entry.Data(), equals) == name) {
                if (bank == 's') {
                    if (scalar >= call.Scalars().Size() || kind.IsEmpty()) {
                        return false;
                    }

                    const uint64 bits = call.Scalars()[scalar];
                    if (kind.Data()[0] == 'i') {
                        text.AppendFormat("{}", static_cast<int64>(bits));
                    } else if (kind.Data()[0] == 'u') {
                        text.AppendFormat("{}", bits);
                    } else {
                        text.AppendFormat("{}", platform::BitCast<double>(bits));
                    }

                    return true;
                }

                if (bank != 'b' || buffer >= call.Buffers().Size()) {
                    return false;
                }

                const VmBuffer* value = call.Buffers()[buffer];
                if (kind == "s" && (value == nullptr || value->kind == VmBufferKind::String)) {
                    text.Append(VmStringOf(value));
                    return true;
                }

                StringView inner;
                if (kind == "t" && (value == nullptr || (value->kind == VmBufferKind::Text &&
                                                         TextOf(VmTextValue(value), inner)))) {
                    text.Append(inner);
                    return true;
                }

                return false;
            }

            scalar += bank == 's' ? 1 : 0;
            buffer += bank == 'b' ? 1 : 0;
            at = end + 1;
        }

        return false;
    };
    usize plain = 0;
    for (usize at = 0; at < source.ByteCount(); ++at) {
        if (source.Data()[at] != '{') {
            continue;
        }

        usize end = at + 1;
        while (end < source.ByteCount() &&
               ((source.Data()[end] >= 'A' && source.Data()[end] <= 'Z') ||
                (source.Data()[end] >= 'a' && source.Data()[end] <= 'z') ||
                (source.Data()[end] >= '0' && source.Data()[end] <= '9'))) {
            ++end;
        }

        if (end == at + 1 || end >= source.ByteCount() || source.Data()[end] != '}') {
            continue;
        }

        text.Append(StringView(source.Data() + plain, at - plain));
        if (!append(StringView(source.Data() + at + 1, end - at - 1))) {
            return VmFaultKind::ContractViolation;
        }

        plain = end + 1;
        at = end;
    }

    text.Append(StringView(source.Data() + plain, source.ByteCount() - plain));
    if (text.HasFailed()) {
        call.Fail(ErrorCode::OutOfMemory);
        return VmFaultKind::None;
    }

    FakeText entry{String(*allocator_), true};
    if (!entry.text.TryAssign(text.View()) || !texts_.TryPushBack(static_cast<FakeText&&>(entry))) {
        call.Fail(ErrorCode::OutOfMemory);
        return VmFaultKind::None;
    }

    auto made = call.Execution().NewText(texts_.Size());
    if (!made) {
        texts_[texts_.Size() - 1].live = false;
        if (made.Error() == ErrorCode::OutOfMemory) {
            call.Fail(ErrorCode::OutOfMemory);
            return VmFaultKind::None;
        }

        return VmFaultKind::ContractViolation;
    }

    return call.PutBuffer(0, made.Value()) ? VmFaultKind::None : VmFaultKind::ContractViolation;
}

void FakeHost::ReleaseTextValue(void* context, uint64 value) noexcept {
    FakeHost& host = *static_cast<FakeHost*>(context);
    if (value == 0 || value > host.texts_.Size() || !host.texts_[value - 1].live) {
        ++host.releaseAnomalies_;
        return;
    }

    host.texts_[value - 1].live = false;
}

bool FakeHost::SameTextValue(void* context, uint64 left, uint64 right) noexcept {
    const FakeHost& host = *static_cast<const FakeHost*>(context);
    StringView first;
    StringView second;
    return host.TextOf(left, first) && host.TextOf(right, second) && first == second;
}

uint32 FakeHost::LiveTexts() const noexcept {
    uint32 count = 0;
    for (const FakeText& text : texts_) {
        count += text.live ? 1 : 0;
    }

    return count;
}

bool FakeHost::TextOf(uint64 value, StringView& out) const noexcept {
    if (value == 0 || value > texts_.Size() || !texts_[value - 1].live) {
        return false;
    }

    out = texts_[value - 1].text.View();
    return true;
}

StringView FakeHost::BaseOf(StringView type) const noexcept {
    for (const Symbol& symbol : compilation_.Symbols()) {
        if (symbol.kind == SymbolKind::Class && symbol.name == type && symbol.base != NoSymbol) {
            return compilation_.Symbols()[symbol.base].name;
        }
    }

    const BindingSchema* schema = nullptr;
    const SchemaType* entry = FakeFindType(compilation_, type, &schema);
    return entry == nullptr ? StringView() : schema->Text(entry->base);
}

bool FakeHost::Derives(StringView type, StringView ancestor) const noexcept {
    // 기반 사슬(첫 기반)과 Sparks 클래스가 구현한 interface(기반 목록)를 본다.
    // 기반 사슬은 FakeMaxBaseDepth까지만 따라간다(schema base 순환 방어).
    uint32 depth = 0;
    for (StringView current = type; !current.IsEmpty() && depth < FakeMaxBaseDepth;
         current = BaseOf(current), ++depth) {
        if (current == ancestor) {
            return true;
        }

        for (const Symbol& symbol : compilation_.Symbols()) {
            if (symbol.kind != SymbolKind::Class || symbol.name != current) {
                continue;
            }

            for (uint32 index = 0; index < symbol.baseCount; ++index) {
                const uint32 base = compilation_.SymbolBases()[symbol.firstBase + index];
                if (compilation_.Symbols()[base].name == ancestor) {
                    return true;
                }
            }
        }
    }

    return false;
}

bool FakeHost::IsA(uint64 handle, uint64 type) noexcept {
    const FakeObject* object = Find(handle);
    return object != nullptr && Derives(object->type.View(), bindings_[type].resultType.View());
}

VmFaultKind FakeHost::ResolveVirtual(VmHostCall& call, uint64 receiver,
                                     VmVirtualTarget& target) noexcept {
    // 수신자 타입부터 기반 쪽으로 모든 모듈의 `<타입>.<메서드>` Sparks 함수를 찾는다(가장 가까운
    // override — 같은 단계에서는 실행 단위 순).
    const FakeObject* object = Find(receiver);
    if (object == nullptr || modules_.IsEmpty()) {
        return VmFaultKind::ContractViolation;
    }

    StringView owner;
    StringView member;
    FakeSplit(bindings_[call.Binding()].name.View(), owner, member);
    uint32 depth = 0;
    for (StringView current = object->type.View(); !current.IsEmpty() && depth < FakeMaxBaseDepth;
         current = BaseOf(current), ++depth) {
        for (const VmLinkedModule* linked : modules_) {
            const BytecodeModule& module = linked->Module();
            for (uint32 index = 0; index < module.functions.Size(); ++index) {
                StringView name = module.String(module.functions[index].name);
                if (name.ByteCount() == current.ByteCount() + 1 + member.ByteCount() &&
                    name.StartsWith(current) && name.Data()[current.ByteCount()] == '.' &&
                    name.EndsWith(member)) {
                    target.module = linked;
                    target.function = index;
                    return VmFaultKind::None;
                }
            }
        }
    }

    return VmFaultKind::ContractViolation;
}

bool FakeHost::AppendName(uint64 value, StringBuilderBase& out) noexcept {
    // Name·Tag: 리터럴 이름 표(번호 + 1), 0은 없음(None — 빈 글자).
    if (value > names_.Size()) {
        return false;
    }

    out.Append(value == 0 ? StringView() : names_[value - 1].View());
    return true;
}

bool FakeHost::AppendEnumName(uint64 type, uint64 value, StringBuilderBase& out) noexcept {
    const FakeBinding& binding = bindings_[type];
    if (binding.schemaType == nullptr || binding.schemaType->kind != SchemaTypeKind::Enum ||
        value >= binding.schemaType->caseCount) {
        return false;
    }

    out.Append(
        binding.schema->Text(binding.schema->Cases()[binding.schemaType->firstCase + value].name));
    return true;
}

uint64 FakeHost::HeldBuffers() const noexcept {
    // 같은 버퍼를 여러 필드가 쥘 수 있으므로 서로 다른 버퍼 수다.
    uint64 count = 0;
    for (usize object = 0; object < objects_.Size(); ++object) {
        for (usize field = 0; field < objects_[object].fields.Size(); ++field) {
            const VmBuffer* buffer = objects_[object].fields[field].buffer;
            if (buffer == nullptr) {
                continue;
            }

            bool seen = false;
            for (usize before = 0; before <= object && !seen; ++before) {
                const usize end = before == object ? field : objects_[before].fields.Size();
                for (usize at = 0; at < end && !seen; ++at) {
                    seen = objects_[before].fields[at].buffer == buffer;
                }
            }

            count += seen ? 0 : 1;
        }
    }

    return count;
}

void FakeHost::ReleaseAll(VmExecution& execution) noexcept {
    for (FakeObject& object : objects_) {
        for (FakeFieldValue& value : object.fields) {
            execution.Release(value.buffer);
            value.buffer = nullptr;
        }
    }

    for (FakeLoad& load : loads_) {
        execution.Release(load.buffer);
        load.buffer = nullptr;
    }
}

} // namespace rocks::sparks::conformance::detail
