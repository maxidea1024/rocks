#include <World/CheatSystem.h>

#include "CheatConsoleText.h"

#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectAccessContext.h>
#include <Platform/Fatal.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextValue.h>
#include <World/CheatSet.generated.h>
#include <World/WorldLog.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::CheatSystem)

// 치트 집합 인스턴스·치트 콘솔 명령·인자 읽기다
// (Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.4절).
namespace rocks {

namespace {

using cheat_console::CheatsDisabledProblem;
using cheat_console::IsSpace;
using cheat_console::ToView;
using cheat_console::WriteLine;
using reflection_text::AssignmentTarget;
using reflection_text::TextAssignment;
using reflection_text::TextCodecContext;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostic;
using reflection_text::TextDiagnostics;
using reflection_text::TextScalarType;
using reflection_text::TextSource;

// 치트 명령의 cvar.find 분류다.
constexpr StringView CheatCategory = "cheat";
// Authority 치트를 Client 역할에서 부를 때의 사유다(CV8-D6).
constexpr StringView AuthorityProblem = "needs server authority";

constexpr bool IsAsciiUpper(char letter) noexcept {
    return letter >= 'A' && letter <= 'Z';
}

constexpr bool IsAsciiLower(char letter) noexcept {
    return letter >= 'a' && letter <= 'z';
}

constexpr bool IsAsciiDigit(char letter) noexcept {
    return letter >= '0' && letter <= '9';
}

// 함수의 실효 이름(도구 이름, 없으면 C++ 이름)이다.
StringView EffectiveName(const FunctionSchema& function) noexcept {
    return function.toolName.Size() != 0 ? ToView(function.toolName) : ToView(function.name);
}

// 한정 이름의 마지막 마디다(`rocks::Team` -> `Team`).
StringView LastSegment(StringView name) noexcept {
    const char* data = name.Data();
    usize start = 0;
    for (usize index = 0; index + 1 < name.ByteCount(); ++index) {
        if (data[index] == ':' && data[index + 1] == ':') {
            start = index + 2;
        }
    }

    return name.SliceBytes(start, name.ByteCount() - start);
}

bool CheatSystemShouldCreate(const void* owner) noexcept {
    if constexpr (IsReleaseBuild) {
        static_cast<void>(owner);
        return false;
    } else {
        return WorldSubsystemGameOnly(owner);
    }
}

// 단일 값 형식의 usage 표기다(enum·struct·ClassRef는 도구 이름).
Result<void> AppendTypeName(TypeRegistry& types, const ParameterSchema& parameter,
                            StringBuilderBase& out) noexcept {
    switch (parameter.value.kind) {
    case ValueKind::Bool:
        return out.TryAppend("bool");
    case ValueKind::Int8:
        return out.TryAppend("int8");
    case ValueKind::Int16:
        return out.TryAppend("int16");
    case ValueKind::Int32:
        return out.TryAppend("int32");
    case ValueKind::Int64:
        return out.TryAppend("int64");
    case ValueKind::UInt8:
        return out.TryAppend("uint8");
    case ValueKind::UInt16:
        return out.TryAppend("uint16");
    case ValueKind::UInt32:
        return out.TryAppend("uint32");
    case ValueKind::UInt64:
        return out.TryAppend("uint64");
    case ValueKind::Float32:
        return out.TryAppend("float");
    case ValueKind::Float64:
        return out.TryAppend("double");
    case ValueKind::Utf8String:
        return out.TryAppend("String");
    case ValueKind::Name:
        return out.TryAppend("Name");
    case ValueKind::Text:
        return out.TryAppend("Text");
    case ValueKind::Guid:
        return out.TryAppend("Guid");
    case ValueKind::AssetId:
        return out.TryAppend("AssetId");
    case ValueKind::Enum: {
        auto lease = types.AcquireValueType(parameter.value.type, TypeKind::Enum);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        return out.TryAppend(LastSegment(ToView(lease.Value().Enum().name)));
    }
    case ValueKind::Struct: {
        auto lease = types.AcquireValueType(parameter.value.type, TypeKind::Struct);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const TypeSchema& schema = lease.Value().Schema();
        return out.TryAppend(schema.toolName.Size() != 0 ? ToView(schema.toolName)
                                                         : LastSegment(ToView(schema.name)));
    }
    case ValueKind::ClassReference: {
        static_cast<void>(out.TryAppend("ClassRef<"));
        if (parameter.value.type == TypeId{}) {
            static_cast<void>(out.TryAppend("Object"));
        } else {
            auto lease = types.Acquire(parameter.value.type);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            const TypeSchema& schema = lease.Value().Schema();
            static_cast<void>(out.TryAppend(schema.toolName.Size() != 0
                                                ? ToView(schema.toolName)
                                                : LastSegment(ToView(schema.name))));
        }

        return out.TryAppend(">");
    }
    default:
        return out.TryAppend("?");
    }
}

// 따옴표 문자열 `"…"`·괄호 `(…)`·공백까지 토큰 하나를 읽는다. 반환은 문제 문구(빈 view면 성공).
StringView ReadToken(StringView text, usize& position, StringView& token) noexcept {
    const char* data = text.Data();
    const usize size = text.ByteCount();
    const usize start = position;
    usize at = position;
    if (data[at] == '"') {
        ++at;
        bool closed = false;
        while (at < size) {
            if (data[at] == '\\' && at + 1 < size) {
                at += 2;
                continue;
            }

            if (data[at] == '"') {
                closed = true;
                ++at;
                break;
            }

            ++at;
        }

        if (!closed) {
            return "has an unclosed quote";
        }
    } else if (data[at] == '(') {
        uint32 depth = 0;
        bool closed = false;
        while (at < size && !closed) {
            const char letter = data[at];
            if (letter == '"') {
                // 따옴표 안의 괄호·쉼표는 건너뛴다.
                ++at;
                while (at < size && data[at] != '"') {
                    at += data[at] == '\\' && at + 1 < size ? 2 : 1;
                }

                if (at >= size) {
                    return "has an unclosed quote";
                }
            } else if (letter == '(') {
                ++depth;
            } else if (letter == ')') {
                --depth;
                closed = depth == 0;
            }

            ++at;
        }

        if (!closed) {
            return "has an unclosed parenthesis";
        }
    } else {
        while (at < size && !IsSpace(data[at])) {
            ++at;
        }
    }

    if (at < size && !IsSpace(data[at])) {
        return "has a malformed argument";
    }

    position = at;
    token = StringView(data + start, at - start);
    return {};
}

usize SkipSpaces(StringView text, usize position) noexcept {
    while (position < text.ByteCount() && IsSpace(text.Data()[position])) {
        ++position;
    }

    return position;
}

// 인자 텍스트를 매개변수마다 토큰 하나로 나눈다(마지막 String 매개변수는 줄의 나머지). 반환은 문제
// 문구(빈 view면 성공).
Result<StringView> SplitArguments(StringView text, Span<const ParameterSchema> parameters,
                                  Array<StringView>& tokens) noexcept {
    tokens.Clear();
    const StringView trimmed = text.TrimAscii();
    const usize size = trimmed.ByteCount();
    usize position = 0;
    for (usize index = 0; index < parameters.Size(); ++index) {
        position = SkipSpaces(trimmed, position);
        const bool last = index + 1 == parameters.Size();
        if (last && parameters[index].value.kind == ValueKind::Utf8String) {
            if (auto pushed = tokens.TryPushBack(trimmed.SliceBytes(position, size - position));
                !pushed) {
                return Result<StringView>::Failure(pushed.Error());
            }

            return Result<StringView>::Success(StringView{});
        }

        if (position >= size) {
            return Result<StringView>::Success("has too few arguments");
        }

        StringView token;
        if (const StringView problem = ReadToken(trimmed, position, token); !problem.IsEmpty()) {
            return Result<StringView>::Success(problem);
        }

        if (auto pushed = tokens.TryPushBack(token); !pushed) {
            return Result<StringView>::Failure(pushed.Error());
        }
    }

    if (SkipSpaces(trimmed, position) < size) {
        return Result<StringView>::Success("has too many arguments");
    }

    return Result<StringView>::Success(StringView{});
}

// 따옴표 토큰의 escape(`\"`·`\\`)를 푼다(따옴표가 아니면 그대로).
Result<void> Unquote(StringView token, String& out) noexcept {
    out.Clear();
    if (token.ByteCount() < 2 || token.Data()[0] != '"') {
        return out.TryAssign(token);
    }

    const char* data = token.Data();
    const usize end = token.ByteCount() - 1;
    usize runStart = 1;
    for (usize at = 1; at < end; ++at) {
        if (data[at] == '\\' && at + 1 < end && (data[at + 1] == '"' || data[at + 1] == '\\')) {
            if (auto appended = out.TryAppend(StringView(data + runStart, at - runStart));
                !appended) {
                return appended;
            }

            runStart = at + 1;
            ++at;
        }
    }

    return out.TryAppend(StringView(data + runStart, end - runStart));
}

// struct 괄호 안을 최상위 `,`로 나눠 `<경로>=<값>` 대입 텍스트로 편다(안쪽 괄호 값은 경로를 붙여
// 다시 편다, `()`는 `{}`). 따옴표 값은 따옴표를 풀어 그대로 넘긴다(쉼표·괄호를 담은 String 값 —
// 괄호로 시작해도 struct로 펴지 않는다). depth는 최상위 struct가 1이고 리플렉션 struct 깊이
// 상한(MaxStructDepth)을 넘으면 거부한다. 반환은 문제 문구.
Result<StringView> FlattenStruct(StringView inner, StringView prefix, uint32 depth,
                                 Array<String>& out, Allocator& allocator) noexcept {
    if (depth > MaxStructDepth) {
        return Result<StringView>::Success("nests structs too deeply");
    }

    const StringView body = inner.TrimAscii();
    if (body.IsEmpty()) {
        return Result<StringView>::Success(StringView{});
    }

    const char* data = body.Data();
    const usize size = body.ByteCount();
    usize pieceStart = 0;
    int32 nesting = 0;
    for (usize at = 0; at <= size; ++at) {
        if (at < size) {
            const char letter = data[at];
            if (letter == '"') {
                ++at;
                while (at < size && data[at] != '"') {
                    at += data[at] == '\\' && at + 1 < size ? 2 : 1;
                }

                continue;
            }

            if (letter == '(' || letter == '[' || letter == '{') {
                ++nesting;
                continue;
            }

            if (letter == ')' || letter == ']' || letter == '}') {
                --nesting;
                continue;
            }

            if (letter != ',' || nesting != 0) {
                continue;
            }
        }

        const StringView piece = StringView(data + pieceStart, at - pieceStart).TrimAscii();
        pieceStart = at + 1;
        if (piece.IsEmpty()) {
            return Result<StringView>::Success("has an empty struct member assignment");
        }

        StringView path;
        StringView value;
        if (!reflection_text::SplitTextAssignment(piece, path, value)) {
            return Result<StringView>::Success("has a struct member assignment without '='");
        }

        path = path.TrimAscii();
        value = value.TrimAscii();
        String full(allocator);
        Result<void> built = Result<void>::Success();
        if (!prefix.IsEmpty()) {
            built = full.TryAppend(prefix);
            if (built) {
                built = full.TryAppend(".");
            }
        }

        if (built) {
            built = full.TryAppend(path);
        }

        if (!built) {
            return Result<StringView>::Failure(built.Error());
        }

        const usize valueSize = value.ByteCount();
        if (valueSize >= 2 && value.Data()[0] == '(' && value.Data()[valueSize - 1] == ')') {
            const StringView nested = value.SliceBytes(1, valueSize - 2);
            if (!nested.TrimAscii().IsEmpty()) {
                auto flattened = FlattenStruct(nested, full.View(), depth + 1, out, allocator);
                if (!flattened || !flattened.Value().IsEmpty()) {
                    return flattened;
                }

                continue;
            }

            value = "{}";
        }

        // 따옴표로 시작한 값은 닫는 따옴표가 값의 끝이어야 한다(`"a"b`는 최상위 토큰처럼 거부).
        if (valueSize != 0 && value.Data()[0] == '"') {
            usize close = 1;
            while (close < valueSize && value.Data()[close] != '"') {
                close += value.Data()[close] == '\\' && close + 1 < valueSize ? 2 : 1;
            }

            if (close + 1 != valueSize) {
                return Result<StringView>::Success("has a malformed argument");
            }
        }

        Result<void> joined = full.TryAppend("=");
        if (joined && valueSize >= 2 && value.Data()[0] == '"') {
            String unquoted(allocator);
            joined = Unquote(value, unquoted);
            if (joined) {
                joined = full.TryAppend(unquoted.View());
            }
        } else if (joined) {
            joined = full.TryAppend(value);
        }

        if (joined) {
            joined = out.TryPushBack(Move(full));
        }

        if (!joined) {
            return Result<StringView>::Failure(joined.Error());
        }
    }

    return Result<StringView>::Success(StringView{});
}

// 진단마다 `<이름> <매개변수>[.<경로>]: <문구>` 줄을 쓴다.
Result<void> WriteDiagnostics(const cvar::CommandContext& context, Allocator& allocator,
                              StringView name, StringView parameter,
                              const TextDiagnostics& diagnostics) noexcept {
    for (usize index = 0; index < diagnostics.Count(); ++index) {
        const TextDiagnostic item = diagnostics.Get(index);
        const bool member = !item.path.IsEmpty() && item.path != parameter;
        auto written =
            member ? WriteLine(context, allocator, "{} {}.{}: {}", name, parameter, item.path,
                               item.message)
                   : WriteLine(context, allocator, "{} {}: {}", name, parameter, item.message);
        if (!written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// 인자 하나를 읽어 호출 칸에 넣는다. 반환: 참이면 넣었다, 거짓이면 사유를 썼다.
struct ArgumentReader {
    const cvar::CommandContext& context;
    Allocator& allocator;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    StringView name;
    FunctionCall& call;

    Result<bool> Read(usize index, StringView token, bool rest) noexcept {
        const ParameterSchema& parameter = call.Function().Schema().parameters[index];
        if (parameter.value.kind == ValueKind::Struct) {
            return ReadStruct(index, parameter, token);
        }

        return ReadScalar(index, parameter, token, rest);
    }

    Result<bool> ReadScalar(usize index, const ParameterSchema& parameter, StringView token,
                            bool rest) noexcept {
        const StringView parameterName = ToView(parameter.name);
        String text(allocator);
        if (auto unquoted = rest ? text.TryAssign(token) : Unquote(token, text); !unquoted) {
            return Result<bool>::Failure(unquoted.Error());
        }

        TypeRegistry& types = registry.Types();
        TextScalarType scalar{parameter.value, nullptr};
        TypeLease enumLease;
        StringView input = text.View();
        if (parameter.value.kind == ValueKind::Enum) {
            auto lease = types.AcquireValueType(parameter.value.type, TypeKind::Enum);
            if (!lease) {
                return Result<bool>::Failure(lease.Error());
            }

            enumLease = Move(lease.Value());
            scalar.enumSchema = &enumLease.Enum();
            // enum은 수도 받는다(ReflectionText enum 표기는 이름뿐이라 열거자 이름으로 바꾼다).
            if (auto number = TryParseInt64(input); number) {
                StringView named;
                for (const EnumeratorSchema& enumerator : scalar.enumSchema->values) {
                    if (enumerator.value == number.Value()) {
                        named = enumerator.toolName.Size() != 0 ? ToView(enumerator.toolName)
                                                                : ToView(enumerator.name);
                    }
                }

                if (named.IsEmpty()) {
                    auto written = WriteLine(context, allocator, "{} {}: {} is not an enum value",
                                             name, parameterName, input);
                    return written ? Result<bool>::Success(false)
                                   : Result<bool>::Failure(written.Error());
                }

                input = named;
            }
        }

        TextDiagnostics diagnostics(allocator);
        TextCodecOptions options;
        options.names = registry.Names();
        TextCodecContext codec(types, options, diagnostics, allocator);
        FieldValue value(allocator);
        auto parsed = reflection_text::ParseTextScalar(
            codec, scalar, input, TextSource::Assignment(static_cast<uint32>(index)), parameterName,
            value);
        if (!parsed) {
            return Result<bool>::Failure(parsed.Error());
        }

        if (!parsed.Value()) {
            auto written = WriteDiagnostics(context, allocator, name, parameterName, diagnostics);
            return written ? Result<bool>::Success(false) : Result<bool>::Failure(written.Error());
        }

        if (auto set = call.SetArgument(registry, access, index, value); !set) {
            if (set.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(set.Error());
            }

            auto written = WriteLine(context, allocator, "{} {}: the value is not accepted ({})",
                                     name, parameterName, ErrorCodeName(set.Error()));
            return written ? Result<bool>::Success(false) : Result<bool>::Failure(written.Error());
        }

        return Result<bool>::Success(true);
    }

    Result<bool> ReadStruct(usize index, const ParameterSchema& parameter,
                            StringView token) noexcept {
        const StringView parameterName = ToView(parameter.name);
        const usize size = token.ByteCount();
        if (size < 2 || token.Data()[0] != '(' || token.Data()[size - 1] != ')') {
            auto written = WriteLine(context, allocator,
                                     "{} {}: a struct argument is written as (member=value,...)",
                                     name, parameterName);
            return written ? Result<bool>::Success(false) : Result<bool>::Failure(written.Error());
        }

        Array<String> texts(allocator);
        auto flattened = FlattenStruct(token.SliceBytes(1, size - 2), {}, 1, texts, allocator);
        if (!flattened) {
            return Result<bool>::Failure(flattened.Error());
        }

        if (!flattened.Value().IsEmpty()) {
            auto written =
                WriteLine(context, allocator, "{} {}: {}", name, parameterName, flattened.Value());
            return written ? Result<bool>::Success(false) : Result<bool>::Failure(written.Error());
        }

        TypeRegistry& types = registry.Types();
        auto lease = types.AcquireValueType(parameter.value.type, TypeKind::Struct);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        void* slot = call.StructArgument(index, lease.Value());
        if (slot == nullptr) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        if (texts.IsEmpty()) {
            return Result<bool>::Success(true); // `()`는 기본값(Prepare가 만든 칸 그대로)
        }

        // 대입 텍스트가 모두 만들어진 뒤 view를 만든다(배열이 자라면 String이 옮겨진다).
        Array<TextAssignment> assignments(allocator);
        if (auto reserved = assignments.TryReserve(texts.Size()); !reserved) {
            return Result<bool>::Failure(reserved.Error());
        }

        for (usize position = 0; position < texts.Size(); ++position) {
            TextAssignment assignment;
            if (!reflection_text::MakeTextAssignment(texts[position].View(),
                                                     static_cast<uint32>(position), assignment)) {
                return Result<bool>::Failure(
                    ErrorCode::InvalidArgument); // FlattenStruct가 `=`를 넣었다
            }

            static_cast<void>(assignments.TryPushBack(assignment)); // 예약했다
        }

        TextDiagnostics diagnostics(allocator);
        TextCodecOptions options;
        options.names = registry.Names();
        options.validateStructHooks = true;
        const AssignmentTarget target =
            AssignmentTarget::Value(registry, access, lease.Value(), slot, allocator);
        auto prepared =
            reflection_text::PrepareAssignments(target, assignments.View(), options, diagnostics);
        if (prepared) {
            auto published = prepared.Value().Publish();
            if (published) {
                return Result<bool>::Success(true);
            }

            if (diagnostics.Count() == 0) {
                return Result<bool>::Failure(published.Error());
            }
        } else if (diagnostics.Count() == 0) {
            if (prepared.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(prepared.Error());
            }

            auto written = WriteLine(context, allocator, "{} {}: the value is not accepted ({})",
                                     name, parameterName, ErrorCodeName(prepared.Error()));
            return written ? Result<bool>::Success(false) : Result<bool>::Failure(written.Error());
        }

        auto written = WriteDiagnostics(context, allocator, name, parameterName, diagnostics);
        return written ? Result<bool>::Success(false) : Result<bool>::Failure(written.Error());
    }
};

} // namespace

Result<void> CheatConsoleName(StringView toolName, String& out) noexcept {
    out.Clear();
    if (auto prefixed = out.TryAppend("cheat."); !prefixed) {
        return prefixed;
    }

    const char* data = toolName.Data();
    const usize size = toolName.ByteCount();
    for (usize index = 0; index < size; ++index) {
        const char letter = data[index];
        if (IsAsciiUpper(letter) && index != 0) {
            const char previous = data[index - 1];
            const bool nextLower = index + 1 < size && IsAsciiLower(data[index + 1]);
            if (IsAsciiLower(previous) || IsAsciiDigit(previous) ||
                (IsAsciiUpper(previous) && nextLower)) {
                if (auto appended = out.TryAppend("_"); !appended) {
                    return appended;
                }
            }
        }

        const char lowered = IsAsciiUpper(letter) ? static_cast<char>(letter - 'A' + 'a') : letter;
        if (auto appended = out.TryAppend(StringView(&lowered, 1)); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

CheatSystem::CheatSystem(Allocator& allocator) noexcept
    : allocator_(&allocator), instances_(allocator), commands_(allocator) {
}

// World 생성 되돌림도 초기화한 Subsystem의 Deinitialize를 부르므로 보통 여기서는 이미 비어 있다.
// 소멸자의 Release는 그 밖의 경로를 위한 안전망이다(설정 문맥은 World보다 오래 산다 — WorldDesc
// settings 계약).
CheatSystem::~CheatSystem() noexcept {
    Release();
}

WorldSubsystemType CheatSystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<CheatSystem>();
    type.name = "Cheat";
    type.shouldCreate = &CheatSystemShouldCreate;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<CheatSystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

ObjectHandle CheatSystem::CheatSetAt(usize index) const noexcept {
    return index < instances_.Size() ? instances_[index].root.Handle() : ObjectHandle{};
}

StringView CheatSystem::CommandName(usize index) const noexcept {
    return index < commands_.Size() ? commands_[index].name.View() : StringView{};
}

StringView CheatSystem::CommandUsage(usize index) const noexcept {
    return index < commands_.Size() ? commands_[index].usage.View() : StringView{};
}

Result<void> CheatSystem::Initialize(World& world) noexcept {
    world_ = &world;
    config::ConfigContext* config = world.Settings();
    // 설정 문맥이 없거나 출시 규칙이면 치트가 없다(24.6절).
    if (config == nullptr || config->UsesReleaseRules()) {
        return Result<void>::Success();
    }

    config_ = config;
    TypeRegistry& types = world.Objects().Types();
    if (auto created = CreateInstances(types); !created) {
        Release();
        return created;
    }

    if (auto collected = CollectCommands(types); !collected) {
        Release();
        return collected;
    }

    if (auto added = AddObjectCommands(); !added) {
        Release();
        return added;
    }

    return Result<void>::Success();
}

void CheatSystem::Deinitialize(World&) noexcept {
    Release();
    world_ = nullptr;
}

Result<void> CheatSystem::CreateInstances(TypeRegistry& types) noexcept {
    Array<TypeVersionEntry> entries(*allocator_);
    if (auto listed = types.ListTypeVersions(entries); !listed) {
        return listed;
    }

    // 추상이 아닌 CheatSet 파생 클래스다(TypeId 순서).
    const TypeId base = TypeIdOf<CheatSet>();
    Array<TypeId> concrete(*allocator_);
    for (const TypeVersionEntry& entry : entries) {
        if (entry.kind != TypeKind::Class || entry.type == base) {
            continue;
        }

        auto derived = types.IsA(entry.type, base);
        if (!derived) {
            return Result<void>::Failure(derived.Error());
        }

        if (!derived.Value()) {
            continue;
        }

        auto lease = types.Acquire(entry.type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if ((lease.Value().Schema().flags & static_cast<uint32>(TypeFlags::Abstract)) != 0) {
            continue;
        }

        if (auto pushed = concrete.TryPushBack(entry.type); !pushed) {
            return pushed;
        }
    }

    // 다른 구체 CheatSet 클래스의 기반이면 만들지 않는다(가장 파생된 클래스만 — CV8-D7).
    for (const TypeId type : concrete) {
        bool isBase = false;
        for (const TypeId other : concrete) {
            if (other == type) {
                continue;
            }

            auto derived = types.IsA(other, type);
            if (!derived) {
                return Result<void>::Failure(derived.Error());
            }

            isBase = isBase || derived.Value();
        }

        if (isBase) {
            continue;
        }

        auto made = world_->Objects().NewObject<CheatSet>(world_->Access(), type);
        if (!made) {
            if (made.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(made.Error());
            }

            Log::Warning(LogWorld, "Cheat set {Type} could not be created ({Error}); skipped", type,
                         ErrorCodeName(made.Error()));
            continue;
        }

        {
            auto borrowed =
                world_->Objects().Resolve<CheatSet>(world_->Access(), made.Value().Handle());
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto set = borrowed.Value().Get();
            if (!set) {
                return Result<void>::Failure(set.Error());
            }

            set.Value()->world_ = world_;
        }

        Instance instance{Move(made.Value()), type};
        if (auto pushed = instances_.TryPushBack(Move(instance)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> CheatSystem::CollectCommands(TypeRegistry& types) noexcept {
    Array<Guid> seen(*allocator_);
    String name(*allocator_);
    for (usize index = 0; index < instances_.Size(); ++index) {
        TypeId type = instances_[index].type;
        // 클래스 사슬(자기 → 기반)의 치트 함수다. 같은 함수는 처음 만난 인스턴스에만 단다.
        while (type != TypeId{}) {
            auto lease = types.Acquire(type);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            const TypeSchema& schema = lease.Value().Schema();
            for (const FunctionSchema& function : schema.functions) {
                if ((function.flags & static_cast<uint32>(FunctionFlags::Cheat)) == 0 ||
                    seen.Contains(function.id)) {
                    continue;
                }

                if (auto pushed = seen.TryPushBack(function.id); !pushed) {
                    return pushed;
                }

                if (auto added = AddCommand(types, function, index, name); !added) {
                    return added;
                }
            }

            type = schema.baseType;
        }
    }

    return Result<void>::Success();
}

Result<void> CheatSystem::AddCommand(TypeRegistry& types, const FunctionSchema& function,
                                     usize instance, String& name) noexcept {
    if (auto named = CheatConsoleName(EffectiveName(function), name); !named) {
        return named;
    }

    for (const Command& existing : commands_) {
        if (existing.name.View() == name.View()) {
            Log::Warning(LogWorld,
                         "Cheat {Function} uses the console name {Command} of another cheat; "
                         "skipped",
                         EffectiveName(function), name.View());
            return Result<void>::Success();
        }
    }

    Command command(*allocator_);
    if (auto assigned = command.name.TryAssign(name.View()); !assigned) {
        return assigned;
    }

    StringBuilder<256> usage(*allocator_);
    for (usize index = 0; index < function.parameters.Size(); ++index) {
        const ParameterSchema& parameter = function.parameters[index];
        static_cast<void>(
            usage.TryAppendFormat("{}<{}: ", index == 0 ? "" : " ", ToView(parameter.name)));
        if (auto typed = AppendTypeName(types, parameter, usage); !typed) {
            return typed;
        }

        static_cast<void>(usage.TryAppend(">"));
    }

    if (auto status = usage.Status(); !status) {
        return status;
    }

    if (auto assigned = command.usage.TryAssign(usage.View()); !assigned) {
        return assigned;
    }

    command.function = function.id;
    command.instance = instance;
    command.authority = (function.flags & static_cast<uint32>(FunctionFlags::Authority)) != 0;
    if (auto pushed = commands_.TryPushBack(Move(command)); !pushed) {
        return pushed;
    }

    Command& stored = commands_[commands_.Size() - 1];
    config::DynamicCommandDefinition definition;
    definition.name = stored.name.View();
    definition.help = ToView(function.help);
    definition.category = CheatCategory;
    definition.usage = stored.usage.View();
    definition.flags = static_cast<uint32>(cvar::VarFlags::Cheat);
    definition.invoke = &CheatSystem::Run;
    auto added = config_->AddCommandHandler(definition, *this);
    if (!added) {
        static_cast<void>(commands_.TryPopBack());
        if (added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }

        Log::Warning(LogWorld, "Cheat command {Command} could not be added ({Error}); skipped",
                     name.View(), ErrorCodeName(added.Error()));
        return Result<void>::Success();
    }

    stored.added = true;
    return Result<void>::Success();
}

Result<void> CheatSystem::Run(cvar::CommandContext& context, StringView arguments) noexcept {
    CheatSystem* self = context.Target<CheatSystem>();
    if (self == nullptr || self->world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 객체 명령과 같이 실행 동안 World 접근 문맥을 연다(24.5절 객체 접근 문맥).
    ObjectAccessScope scope(self->world_->Access());
    const StringView name = context.Command();
    for (const Command& command : self->commands_) {
        if (command.name.View() == name) {
            // 실행 중 World가 끝나면(Deinitialize) Release가 Fatal로 막는다 — 아래 접근이 해제된
            // 명령·World를 쓰지 않게 한다(24.4절 실행 계약).
            self->executing_ = true;
            auto executed = self->Execute(context, command, arguments);
            self->executing_ = false;
            return executed;
        }
    }

    // 처리기를 단 명령만 오므로 일어나지 않는다(방어 — 다른 실패와 같은 줄을 쓴다).
    Log::Warning(LogWorld, "Cheat {Command} failed ({Error})", name,
                 ErrorCodeName(ErrorCode::NotFound));
    return WriteLine(context, *self->allocator_, "{}: cheat failed ({})", name,
                     ErrorCodeName(ErrorCode::NotFound));
}

Result<void> CheatSystem::Execute(cvar::CommandContext& context, const Command& command,
                                  StringView arguments) noexcept {
    World& world = *world_;
    Allocator& allocator = *allocator_;
    const StringView name = command.name.View();
    // 1. 치트 허용(Global AND World 범위 — 13.1절).
    if (!config_->CheatsAllowed(world.CVarScope())) {
        return WriteLine(context, allocator, "{} {}", name, CheatsDisabledProblem);
    }

    // 2. 서버 권한 치트는 Client 역할에서 돌리지 않고 서버로 넘긴다.
    if (command.authority && config_->GetNetworkRole() == config::NetworkRole::Client) {
        if (forwarder_ == nullptr) {
            return WriteLine(context, allocator, "{} {}", name, AuthorityProblem);
        }

        StringBuilder<> line(allocator);
        line.AppendFormat("{}{}{}", name, arguments.IsEmpty() ? "" : " ", arguments);
        StringBuilder<> answer(allocator);
        auto forwarded = line.Status();
        if (forwarded) {
            forwarded = forwarder_->ForwardCheat(line.View(), answer);
        }

        return forwarded ? context.Write(answer.View()) : Move(forwarded);
    }

    ObjectRegistry& registry = world.Objects();
    const ObjectHandle self = instances_[command.instance].root.Handle();
    auto failed = [&](ErrorCode error) noexcept {
        Log::Warning(LogWorld, "Cheat {Command} failed ({Error})", name, ErrorCodeName(error));
        return WriteLine(context, allocator, "{}: cheat failed ({})", name, ErrorCodeName(error));
    };

    auto function =
        registry.Types().FindFunction(instances_[command.instance].type, command.function);
    if (!function) {
        return failed(function.Error());
    }

    FunctionCall call(allocator, Move(function.Value()));
    if (auto prepared = call.Prepare(); !prepared) {
        return failed(prepared.Error());
    }

    // 3. 인자를 읽는다(사유를 쓰면 usage 줄을 붙인다).
    const Span<const ParameterSchema> parameters = call.Function().Schema().parameters;
    Array<StringView> tokens(allocator);
    auto split = SplitArguments(arguments, parameters, tokens);
    if (!split) {
        return failed(split.Error());
    }

    auto usage = [&]() noexcept {
        return command.usage.IsEmpty()
                   ? WriteLine(context, allocator, "usage: {}", name)
                   : WriteLine(context, allocator, "usage: {} {}", name, command.usage.View());
    };
    if (!split.Value().IsEmpty()) {
        if (auto written = WriteLine(context, allocator, "{} {}", name, split.Value()); !written) {
            return written;
        }

        return usage();
    }

    ArgumentReader reader{context, allocator, registry, world.Access(), name, call};
    for (usize index = 0; index < tokens.Size(); ++index) {
        const bool rest =
            index + 1 == parameters.Size() && parameters[index].value.kind == ValueKind::Utf8String;
        auto read = reader.Read(index, tokens[index], rest);
        if (!read) {
            return failed(read.Error());
        }

        if (!read.Value()) {
            return usage();
        }
    }

    // 4. 인스턴스에 부른다(그동안 Print가 이 입력의 출력에 쓴다).
    auto attach = [&](const cvar::CommandContext* console) noexcept {
        auto borrowed = registry.Resolve<CheatSet>(world.Access(), self);
        if (!borrowed) {
            return;
        }

        auto set = borrowed.Value().Get();
        if (set) {
            set.Value()->console_ = console;
        }
    };
    attach(&context);
    auto invoked = call.Invoke(registry, world.Access(), self);
    attach(nullptr);
    if (!invoked) {
        return failed(invoked.Error());
    }

    if (call.FunctionError() != ErrorCode::None) {
        return failed(call.FunctionError());
    }

    return Result<void>::Success();
}

void CheatSystem::Release() noexcept {
    if (executing_) {
        platform::Fatal("CheatSystem released while a cheat command is running (a cheat must not "
                        "end its own world synchronously; request it for later instead)");
    }

    if (config_ != nullptr) {
        for (const Command& command : commands_) {
            if (command.added) {
                static_cast<void>(config_->RemoveCommandHandler(command.name.View(), *this));
            }
        }

        RemoveObjectCommands();
    }

    commands_.Clear();
    instances_.Clear();
    config_ = nullptr;
}

} // namespace rocks
