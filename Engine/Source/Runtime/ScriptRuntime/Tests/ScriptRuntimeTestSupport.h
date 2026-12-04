#pragma once

#include <Core/Text/StringBuilder.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/Bytecode.h>
#include <TestSupport/Test.h>

// ScriptRuntime 시험의 공용 도구다(Docs/Design/ScriptRuntime.ko.md 4절 — 시험에서 SparksCompiler로
// 소스를 컴파일한다, SR-D1).
namespace rocks::test::script_runtime {

// 시험 안에서 binding schema(선택)와 Sparks 소스 하나를 컴파일한다. 모듈 파일 이름은 runtime의 모듈
// 경로가 되므로 한 runtime에 둘을 더하려면 다르게 준다.
class Compiled {
public:
    explicit Compiled(Allocator& allocator) noexcept
        : allocator_(&allocator), sources_(allocator), diagnostics_(allocator),
          compilation_(allocator, sources_) {
    }

    // manifest가 있으면 패키지의 안정 ID manifest(`Game/Game.rocksids.json` — 클래스 TypeId·필드
    // FieldId, 이름 키는 `Game/<파일 경로에서 .spark를 뺀 것>.<클래스>[.<필드>]`)로 둔다.
    const sparks::BytecodeModule* Build(StringView schema, StringView program,
                                        StringView file = "Main.spark",
                                        StringView manifest = StringView()) noexcept {
        if (!schema.IsEmpty()) {
            auto bindings = sources_.TryAdd("Schema/Fixture.sparkbind.json", schema, diagnostics_);
            if (!bindings || !compilation_.AddBindingSchema(bindings.Value())) {
                return nullptr;
            }
        }

        StringBuilder<64> path(*allocator_);
        path.Append("Game/").Append(file);
        auto package =
            sources_.TryAdd("Game/SparksPackage.json5",
                            R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics_);
        auto main = sources_.TryAdd(path.View(), program, diagnostics_);
        if (path.HasFailed() || !package || !main) {
            return nullptr;
        }

        auto added = compilation_.AddPackage(package.Value());
        if (!added || !compilation_.AddModule(added.Value(), main.Value(), file)) {
            return nullptr;
        }

        if (!manifest.IsEmpty()) {
            auto ids = sources_.TryAdd("Game/Game.rocksids.json", manifest, diagnostics_);
            if (!ids || !compilation_.AddIdManifest(added.Value(), ids.Value())) {
                return nullptr;
            }
        }

        if (!compilation_.Check(diagnostics_) || diagnostics_.Count() != 0) {
            return nullptr;
        }

        return compilation_.ModuleBytecode(0);
    }

    // 첫 진단의 글자다(시험 실패 진단용 — 없으면 빈 글자).
    StringView FirstDiagnostic() const noexcept {
        return diagnostics_.Count() == 0 ? StringView() : diagnostics_[0].Message();
    }

private:
    Allocator* allocator_;
    sparks::SourceSet sources_;
    sparks::DiagnosticList diagnostics_;
    sparks::Compilation compilation_;
};

// 시험 준비 실패의 사유(진단·링크 거부 글자)를 실패 기록으로 남기고 거짓을 돌려준다(CHECK는 식만
// 보이므로 — 실패할 때만 부른다).
inline bool FailWith(const char* stage, StringView detail) noexcept {
    char buffer[512];
    FixedStringBuilder text(Span<char>(buffer, sizeof(buffer)));
    text.Append(detail);
    ::rocks::test::RecordFailure(text.CString(), stage, 0);
    return false;
}

// 이름(`Name` 또는 메서드 `Class.Name`)의 함수 번호다(없으면 NoBytecodeIndex).
inline uint32 FunctionNamed(const sparks::BytecodeModule& module, StringView name) noexcept {
    for (uint32 index = 0; index < module.functions.Size(); ++index) {
        if (module.String(module.functions[index].name) == name) {
            return index;
        }
    }

    return sparks::NoBytecodeIndex;
}

// 이름의 클래스 번호다(없으면 NoBytecodeIndex).
inline uint32 ClassNamed(const sparks::BytecodeModule& module, StringView name) noexcept {
    for (uint32 index = 0; index < module.classes.Size(); ++index) {
        if (module.String(module.classes[index].name) == name) {
            return index;
        }
    }

    return sparks::NoBytecodeIndex;
}

// 안정 ID를 binding schema 글자(따옴표 안 32자리 소문자 hex — 앞 16자리 high)로 붙인다.
inline void AppendStableId(StringBuilderBase& out, const Guid& id) noexcept {
    constexpr char Digits[] = "0123456789abcdef";
    constexpr usize HalfDigits = 16;
    char text[HalfDigits * 2];
    for (usize at = 0; at < HalfDigits; ++at) {
        const uint32 shift = static_cast<uint32>((HalfDigits - 1 - at) * 4);
        text[at] = Digits[(id.high >> shift) & 0xf];
        text[HalfDigits + at] = Digits[(id.low >> shift) & 0xf];
    }

    out.Append("\"").Append(StringView(text, sizeof(text))).Append("\"");
}

// 도구 이름 색인에 없는 타입(enum·interface)의 이름과 ID다(ExpandSchema).
struct NamedTypeId {
    StringView name;
    TypeId id;
};

// schema 글자의 `@{...}`를 등록된 ID로 바꿔 out에 쓴다: `@{Type}`은 TypeId(named 표, 아니면 클래스
// 도구 이름), `@{Type.field}`는 그 클래스 schema의 C++ 필드 이름, `@{Type:Function}`은 도구 이름의
// 함수다. 못 찾으면 거짓이다(등록 ID로 schema를 만들어 host가 ID로 묶는지 본다).
inline bool ExpandSchema(TypeRegistry& types, Span<const NamedTypeId> named, StringView text,
                         StringBuilderBase& out) noexcept {
    usize at = 0;
    const usize size = text.ByteCount();
    const char* data = text.Data();
    while (at < size) {
        if (at + 1 < size && data[at] == '@' && data[at + 1] == '{') {
            usize end = at + 2;
            while (end < size && data[end] != '}') {
                ++end;
            }

            if (end == size) {
                return false;
            }

            const StringView token(data + at + 2, end - at - 2);
            usize split = 0;
            while (split < token.ByteCount() && token.Data()[split] != '.' &&
                   token.Data()[split] != ':') {
                ++split;
            }

            const StringView typeName(token.Data(), split);
            TypeId type{};
            for (const NamedTypeId& entry : named) {
                if (entry.name == typeName) {
                    type = entry.id;
                }
            }

            if (type == TypeId{}) {
                auto lease = types.AcquireByToolName(Span<const char>(typeName.Data(), split));
                if (!lease) {
                    return false;
                }

                type = lease.Value().Id();
            }

            if (split == token.ByteCount()) {
                AppendStableId(out, type);
            } else {
                const StringView member(token.Data() + split + 1, token.ByteCount() - split - 1);
                Guid id{};
                if (token.Data()[split] == ':') {
                    auto function = types.FindFunctionByName(type, member);
                    if (!function) {
                        return false;
                    }

                    id = function.Value().Schema().id;
                } else {
                    auto lease = types.Acquire(type);
                    if (!lease) {
                        return false;
                    }

                    for (const FieldSchema& field : lease.Value().Schema().fields) {
                        if (StringView(field.name.Data(), field.name.Size()) == member) {
                            id = field.id;
                        }
                    }
                }

                if (id == Guid{}) {
                    return false;
                }

                AppendStableId(out, id);
            }

            at = end + 1;
            continue;
        }

        out.Append(StringView(data + at, 1));
        ++at;
    }

    return !out.HasFailed();
}

} // namespace rocks::test::script_runtime
