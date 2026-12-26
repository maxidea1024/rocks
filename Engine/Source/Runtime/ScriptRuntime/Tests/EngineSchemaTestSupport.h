#pragma once

#include "NamedProgramTestSupport.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <Platform/Process.h>

// 빌드가 만든 엔진 binding schema로 Sparks 시험 프로그램을 컴파일한다(SparksBinding B9). 손으로 쓴
// schema는 실제와 어긋나도 시험이 통과하므로, 엔진 기능을 넓게 쓰는 시험은 이것을 쓴다.
namespace rocks::test::script_runtime {

namespace detail {

inline constexpr usize SchemaPathCapacity = 4096;
inline constexpr uint64 SchemaMaxBytes = 16 * 1024 * 1024;

// 엔진 schema에 아직 없는 이름이다. 언어가 쓰는 오류 enum은 어느 모듈에도 속하지 않는다.
inline constexpr StringView LanguageTypes =
    R"({ "format": 1, "package": "Rocks", "module": "SparksLanguage", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] }
] })";

// 문맥 이름 `World`의 타입은 엔진에서 ScriptWorldContext다. schema는 C++ 이름으로 내보낸다.
inline constexpr StringView WorldTypeName = "\"name\": \"ScriptWorldContext\"";
inline constexpr StringView WorldTypeAlias = "\"name\": \"World\"";

// path의 마지막 구분자 앞까지다.
inline StringView ParentOf(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/' && path.Data()[at - 1] != '\\') {
        --at;
    }

    return path.SliceBytes(0, at == 0 ? 0 : at - 1);
}

// 시험 실행 파일(`<출력>/bin/` 안) 옆 `<출력>/Metadata/`에서 module의 schema를 읽어 compiled에
// 더한다.
inline bool AddModuleSchema(Allocator& allocator, Compiled& compiled, StringView module) noexcept {
    char executable[SchemaPathCapacity];
    usize length = 0;
    if (!platform::GetExecutablePath(executable, SchemaPathCapacity, length)) {
        return FailWith("schema", "the test executable has no path");
    }

    StringBuilder<128> name(allocator);
    name.AppendFormat("Metadata/{}.sparkbind.json", module);
    const StringView output = ParentOf(ParentOf(StringView(executable, length)));
    const auto path = Path::Combine(allocator, output, name.View());
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (!path ||
        !ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(), SchemaMaxBytes, bytes,
                       existed) ||
        !existed) {
        return FailWith("schema is not readable", module);
    }

    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    const usize world = text.Find(WorldTypeName, StringComparison::CaseSensitive);
    if (world == StringView::NotFound) {
        return compiled.AddSchema(name.View(), text) || FailWith("schema", module);
    }

    const usize rest = world + WorldTypeName.ByteCount();
    String renamed(allocator);
    return (renamed.TryAssign(text.SliceBytes(0, world)) && renamed.TryAppend(WorldTypeAlias) &&
            renamed.TryAppend(text.SliceBytes(rest, text.ByteCount() - rest)) &&
            compiled.AddSchema(name.View(), renamed.View())) ||
           FailWith("schema", module);
}

} // namespace detail

// program을 엔진 모듈들(modules)의 schema로 컴파일한다. 실패하면 까닭을 출력하고 null이다.
inline const sparks::BytecodeModule* CompileWithEngine(Allocator& allocator, Compiled& compiled,
                                                       const NamedProgram& program,
                                                       Span<const StringView> modules) noexcept {
    if (!compiled.AddSchema("Metadata/SparksLanguage.sparkbind.json", detail::LanguageTypes)) {
        FailWith("schema", "SparksLanguage");
        return nullptr;
    }

    for (const StringView module : modules) {
        if (!detail::AddModuleSchema(allocator, compiled, module)) {
            return nullptr;
        }
    }

    return CompileNamed(allocator, compiled, program, StringView());
}

} // namespace rocks::test::script_runtime
