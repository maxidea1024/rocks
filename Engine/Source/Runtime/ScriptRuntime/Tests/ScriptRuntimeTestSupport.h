#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/FunctionCall.h>
#include <Object/TypeRegistry.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/Bytecode.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <string.h>

// ScriptRuntime 시험의 공용 도구다(Docs/Design/ScriptRuntime/README.ko.md 4절 — 시험에서
// SparksCompiler로 소스를 컴파일한다, SR-D1).
namespace rocks::test::script_runtime {

// 시험 안에서 binding schema(선택)와 Sparks 소스 하나를 컴파일한다. 모듈 파일 이름은 runtime의 모듈
// 경로가 되므로 한 runtime에 둘을 더하려면 다르게 준다.
class Compiled {
public:
    // 기본 패키지 manifest(`Game/SparksPackage.json5`)다.
    static constexpr StringView DefaultPackage = R"({ name: "Game", sparks: 1, profile: "full" })";

    explicit Compiled(Allocator& allocator) noexcept
        : allocator_(&allocator), sources_(allocator), diagnostics_(allocator),
          compilation_(allocator, sources_) {
    }

    // binding schema 글자 하나를 더한다. Build보다 먼저 부른다. path는 진단에 보이는 이름이고 서로
    // 달라야 한다.
    bool AddSchema(StringView path, StringView schema) noexcept {
        auto bindings = sources_.TryAdd(path, schema, diagnostics_);
        return bindings && compilation_.AddBindingSchema(bindings.Value());
    }

    // manifest가 있으면 패키지의 안정 ID manifest(`Game/Game.rocksids.json` — 클래스 TypeId·필드
    // FieldId, 이름 키는 `Game/<파일 경로에서 .spark를 뺀 것>.<클래스>[.<필드>]`)로 둔다. package는
    // 패키지 manifest 글자다(`services` 등 — 예: `services: ["Main.Score"]`).
    const sparks::BytecodeModule* Build(StringView schema, StringView program,
                                        StringView file = "Main.spark",
                                        StringView manifest = StringView(),
                                        StringView package = DefaultPackage) noexcept {
        if (!schema.IsEmpty()) {
            auto bindings = sources_.TryAdd("Schema/Fixture.sparkbind.json", schema, diagnostics_);
            if (!bindings || !compilation_.AddBindingSchema(bindings.Value())) {
                return nullptr;
            }
        }

        StringBuilder<64> path(*allocator_);
        path.Append("Game/").Append(file);
        auto packageSource = sources_.TryAdd("Game/SparksPackage.json5", package, diagnostics_);
        auto main = sources_.TryAdd(path.View(), program, diagnostics_);
        if (path.HasFailed() || !packageSource || !main) {
            return nullptr;
        }

        auto added = compilation_.AddPackage(packageSource.Value());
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

    // 한 패키지의 모듈 둘(앞이 import 대상일 수 있다 — `import <앞 파일 이름>;`)을 함께 컴파일한다.
    // 성공하면 Module(0)·Module(1)이 차례로 두 모듈이다.
    bool BuildPair(StringView schema, StringView firstFile, StringView firstProgram,
                   StringView secondFile, StringView secondProgram,
                   StringView manifest = StringView()) noexcept {
        if (!schema.IsEmpty()) {
            auto bindings = sources_.TryAdd("Schema/Fixture.sparkbind.json", schema, diagnostics_);
            if (!bindings || !compilation_.AddBindingSchema(bindings.Value())) {
                return false;
            }
        }

        StringBuilder<64> firstPath(*allocator_);
        StringBuilder<64> secondPath(*allocator_);
        firstPath.Append("Game/").Append(firstFile);
        secondPath.Append("Game/").Append(secondFile);
        auto packageSource =
            sources_.TryAdd("Game/SparksPackage.json5", DefaultPackage, diagnostics_);
        auto first = sources_.TryAdd(firstPath.View(), firstProgram, diagnostics_);
        auto second = sources_.TryAdd(secondPath.View(), secondProgram, diagnostics_);
        if (firstPath.HasFailed() || secondPath.HasFailed() || !packageSource || !first ||
            !second) {
            return false;
        }

        auto added = compilation_.AddPackage(packageSource.Value());
        if (!added || !compilation_.AddModule(added.Value(), first.Value(), firstFile) ||
            !compilation_.AddModule(added.Value(), second.Value(), secondFile)) {
            return false;
        }

        if (!manifest.IsEmpty()) {
            auto ids = sources_.TryAdd("Game/Game.rocksids.json", manifest, diagnostics_);
            if (!ids || !compilation_.AddIdManifest(added.Value(), ids.Value())) {
                return false;
            }
        }

        return compilation_.Check(diagnostics_) && diagnostics_.Count() == 0 &&
               compilation_.ModuleBytecode(0) != nullptr &&
               compilation_.ModuleBytecode(1) != nullptr;
    }

    // 컴파일한 index번 모듈이다(없으면 null).
    const sparks::BytecodeModule* Module(uint32 index) const noexcept {
        return compilation_.ModuleBytecode(index);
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
// 함수다. 못 찾으면 그 글자를 실패 기록으로 남기고 거짓이다(등록 ID로 schema를 만들어 host가 ID로
// 묶는지 본다).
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
                    return FailWith("schema token", token);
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
                        return FailWith("schema token", token);
                    }

                    id = function.Value().Schema().id;
                } else {
                    auto lease = types.Acquire(type);
                    if (!lease) {
                        lease = types.AcquireValueType(type, TypeKind::Struct);
                    }

                    if (!lease) {
                        return FailWith("schema token", token);
                    }

                    for (const FieldSchema& field : lease.Value().Schema().fields) {
                        if (StringView(field.name.Data(), field.name.Size()) == member) {
                            id = field.id;
                        }
                    }
                }

                if (id == Guid{}) {
                    return FailWith("schema token", token);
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

// ScriptHost 범주 로그의 완성 메시지를 복사해 두는 sink다(host가 원인을 남기는지 — 12절 EI2f3
// "조용한 Fault 없음"). 크기가 커서 정적 객체 하나(CapturedScriptLogs)를 시험마다 비워 쓴다.
class ScriptHostLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if ((event.category != "ScriptHost" && event.category != "ScriptRuntime") ||
            count == MaxRecords) {
            return Result<void>::Success();
        }

        char (&out)[TextBytes] = messages[count++];
        const usize bytes =
            event.message.ByteCount() < TextBytes - 1 ? event.message.ByteCount() : TextBytes - 1;
        memcpy(out, event.message.Data(), bytes);
        out[bytes] = 0;
        return Result<void>::Success();
    }

    void Reset() noexcept {
        count = 0;
    }

    // 완성 메시지에 fragment가 든 기록이 있는지다.
    bool Contains(StringView fragment) const noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (StringView(messages[index]).Find(fragment, StringComparison::CaseSensitive) !=
                StringView::NotFound) {
                return true;
            }
        }

        return false;
    }

    char messages[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

inline ScriptHostLogCapture CapturedScriptLogs;

// Manual 모드 LogSystem에 CapturedScriptLogs를 붙인다(설치는 시험이 LogInstallScope로 한다). 앞
// 시험이 설치 밖에서 버린 기록의 알림은 버리는 설치 하나로 먼저 소비한다. Pump 뒤에 본다.
struct ManualScriptLogs {
    ManualScriptLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        CapturedScriptLogs.Reset();
        if (!logs.Start() || !logs.AddSink(CapturedScriptLogs)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    SystemAllocator allocator;
    LogSystem logs;
};

} // namespace rocks::test::script_runtime
