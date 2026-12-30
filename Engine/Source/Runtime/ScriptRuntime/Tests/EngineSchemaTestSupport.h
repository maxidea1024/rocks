#pragma once

#include "NamedProgramTestSupport.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Path.h>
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

// 언어의 오류 enum(`Error`)을 선언한 파일이다. 어느 프로그램에나 넣는다.
inline constexpr StringView LanguageSchema = "ScriptRuntime.sparkbind.json5";

// path의 마지막 구분자 앞까지다.
inline StringView ParentOf(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/' && path.Data()[at - 1] != '\\') {
        --at;
    }

    return path.SliceBytes(0, at == 0 ? 0 : at - 1);
}

// 시험 실행 파일(`<출력>/bin/` 안) 옆 `<출력>/Metadata/`에서 schema 파일 file을 읽어 compiled에
// 더한다.
inline bool AddSchemaFile(Allocator& allocator, Compiled& compiled, StringView file) noexcept {
    char executable[SchemaPathCapacity];
    usize length = 0;
    if (!platform::GetExecutablePath(executable, SchemaPathCapacity, length)) {
        return FailWith("schema", "the test executable has no path");
    }

    StringBuilder<128> name(allocator);
    name.AppendFormat("Metadata/{}", file);
    const StringView output = ParentOf(ParentOf(StringView(executable, length)));
    const auto path = Path::Combine(allocator, output, name.View());
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (!path ||
        !ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(), SchemaMaxBytes, bytes,
                       existed) ||
        !existed) {
        return FailWith("schema is not readable", file);
    }

    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    return compiled.AddSchema(name.View(), text) || FailWith("schema", file);
}

} // namespace detail

// program을 엔진 모듈들(modules)의 schema로 컴파일한다. 실패하면 까닭을 출력하고 null이다.
inline const sparks::BytecodeModule* CompileWithEngine(Allocator& allocator, Compiled& compiled,
                                                       const NamedProgram& program,
                                                       Span<const StringView> modules) noexcept {
    if (!detail::AddSchemaFile(allocator, compiled, detail::LanguageSchema)) {
        return nullptr;
    }

    for (const StringView module : modules) {
        StringBuilder<128> file(allocator);
        file.AppendFormat("{}.sparkbind.json", module);
        if (!detail::AddSchemaFile(allocator, compiled, file.View())) {
            return nullptr;
        }
    }

    return CompileNamed(allocator, compiled, program, StringView());
}

} // namespace rocks::test::script_runtime
