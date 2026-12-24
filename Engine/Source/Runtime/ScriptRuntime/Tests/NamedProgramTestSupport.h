#pragma once

#include "ScriptRuntimeTestSupport.h"

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>

// 이름표로 안정 ID를 주는 Sparks 시험 프로그램이다. 그 클래스를 엔진 객체로 만들어 필드를 읽고 쓰는
// 시험(StateTree 13.10절, SmartObject 7.2절)이 함께 쓴다.
namespace rocks::test::script_runtime {

inline constexpr usize ScriptSchemaBytes = 20480;
inline constexpr usize ScriptManifestBytes = 16384;
// 클래스와 필드의 안정 ID는 이름표의 순서로 준다.
inline constexpr uint64 FirstScriptId = 0xc01;

// Sparks 프로그램 하나다. names는 클래스와 "클래스.필드"의 이름 모두다. 다시 읽을 프로그램에서
// 없앤 것의 자리는 빈 이름으로 남겨 뒤의 ID를 그대로 둔다.
struct NamedProgram {
    StringView text;
    Span<const StringView> names;
    // 만들지 못할 클래스다. 비었으면 없다. 필드 초기화를 그 클래스의 함수 Boom으로 바꾼다. 필드
    // 초기값은 상수뿐이라 Sparks 소스로는 실패시킬 수 없다.
    StringView faulty{};

    // name(클래스나 필드)의 안정 ID다. 없으면 빈 ID다.
    Guid IdOf(StringView name) const noexcept {
        for (usize index = 0; index < names.Size(); ++index) {
            if (names[index] == name) {
                return Guid{0, FirstScriptId + index};
            }
        }

        FailWith("unknown script name", name);
        return {};
    }

    TypeId ClassId(StringView name) const noexcept {
        const Guid id = IdOf(name);
        return TypeId{id.high, id.low};
    }
};

// program을 binding schema 글자 schema로 컴파일한다. schema가 비었으면 compiled에 더해 둔 것만
// 쓴다. 실패하면 까닭을 출력하고 null이다.
inline const sparks::BytecodeModule* CompileNamed(Allocator& allocator, Compiled& compiled,
                                                  const NamedProgram& program,
                                                  StringView schema) noexcept {
    StringBuilder<ScriptManifestBytes> manifest(allocator);
    manifest.Append("{ \"schema\": 1, \"entries\": [");
    bool first = true;
    for (const StringView name : program.names) {
        if (name.IsEmpty()) {
            continue;
        }

        const bool field = name.Find(".", StringComparison::CaseSensitive) != StringView::NotFound;
        manifest.Append(first ? "\n" : ",\n");
        first = false;
        manifest.Append("{ \"kind\": \"").Append(field ? "field" : "type");
        manifest.Append("\", \"name\": \"Game/Main.").Append(name).Append("\", \"id\": ");
        AppendStableId(manifest, program.IdOf(name));
        manifest.Append(", \"aliases\": [], \"retired\": false }");
    }

    manifest.Append("\n] }");
    if (manifest.HasFailed()) {
        FailWith("manifest", manifest.View());
        return nullptr;
    }

    const sparks::BytecodeModule* const module =
        compiled.Build(schema, program.text, "Main.spark", manifest.View());
    if (module == nullptr) {
        FailWith("compile", compiled.FirstDiagnostic());
    }

    return module;
}

// program을 binding schema 글자 schemaText(ExpandSchema 형식)로 컴파일한다. 실패하면 null이다.
inline const sparks::BytecodeModule* CompileProgram(TypeRegistry& types, Allocator& allocator,
                                                    Compiled& compiled, const NamedProgram& program,
                                                    StringView schemaText,
                                                    Span<const NamedTypeId> named) noexcept {
    StringBuilder<ScriptSchemaBytes> schema(allocator);
    if (!ExpandSchema(types, named, schemaText, schema)) {
        FailWith("schema", schema.View());
        return nullptr;
    }

    return CompileNamed(allocator, compiled, program, schema.View());
}

// object의 int32 필드 field가 expected인지다.
inline bool IntFieldIs(ObjectRegistry& objects, const ObjectAccessContext& access,
                       Allocator& allocator, ObjectHandle object, const Guid& field,
                       int64 expected) noexcept {
    const PathStep step{field};
    FieldValue value(allocator);
    if (auto read =
            PathRead(objects, access, object, PropertyPath{Span<const PathStep>(&step, 1)}, value);
        !read) {
        return FailWith("read", ErrorCodeName(read.Error()));
    }

    if (value.signedInteger != expected) {
        StringBuilder<64> text(allocator);
        text.AppendFormat("{}", value.signedInteger);
        return FailWith("value", text.View());
    }

    return true;
}

// object의 필드 field에 value를 쓴다.
inline bool SetFieldValue(ObjectRegistry& objects, const ObjectAccessContext& access,
                          ObjectHandle object, const Guid& field,
                          const FieldValue& value) noexcept {
    const PathStep step{field};
    const auto written =
        PathWrite(objects, access, object, PropertyPath{Span<const PathStep>(&step, 1)}, value);
    return written || FailWith("write", ErrorCodeName(written.Error()));
}

} // namespace rocks::test::script_runtime
