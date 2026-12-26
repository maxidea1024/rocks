#include "ScriptModuleCommandlet.h"

#include "CommandletFiles.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptModules/ScriptModulePackage.h>

// script-module 명령 구현이다(Docs/Design/SparksRelease.ko.md 7.1절). 꾸러미 형식은 ScriptModules의
// ScriptModulePackage가 맡고, 여기서는 인수와 파일만 다룬다.
namespace rocks::commandlet_host {

namespace {

constexpr StringView ScriptModuleName = "script-module";

constexpr StringView ScriptModuleUsage =
    "usage:\n"
    "  script-module pack <program list> <out.sparkmod> --module <package>\n"
    "      Pack one Sparks package of a program (the list 'sparks build --program' writes) as an\n"
    "      external module. Every other module of the list is recorded with its interface hash;\n"
    "      the game must have the same ones, so build the list from the module and the game\n"
    "      packages it uses only.\n"
    "  script-module info <in.sparkmod>\n"
    "      Check a module package and list its modules and the game modules it needs.\n"
    "  Sign a package with 'content-sign sign-module'.\n";

Result<int32> ScriptModuleWrite(CommandletOutput& output, CommandletStream stream, StringView text,
                                int32 code) noexcept {
    auto written = output.write(output.context, stream, text);
    return written ? Result<int32>::Success(code) : Result<int32>::Failure(written.Error());
}

Result<int32> ScriptModuleFail(CommandletOutput& output, Allocator& allocator, StringView path,
                               StringView why) noexcept {
    StringBuilder<512> text(allocator);
    text.AppendFormat("{}: '{}': {}\n", ScriptModuleName, path, why);
    return text.HasFailed() ? Result<int32>::Failure(ErrorCode::OutOfMemory)
                            : ScriptModuleWrite(output, CommandletStream::Error, text.View(), 1);
}

Result<int32> ScriptModulePack(Span<const StringView> args, CommandletOutput& output,
                               Allocator& allocator) noexcept {
    if (args.Size() != 4 || args[2] != "--module") {
        return ScriptModuleWrite(output, CommandletStream::Error, ScriptModuleUsage, 2);
    }

    StringBuilder<512> reason(allocator);
    auto program = ScriptProgram::Load(platform::PhysicalFileSystem(), args[0], reason);
    if (!program) {
        return ScriptModuleFail(output, allocator, args[0], reason.View());
    }

    Array<uint8> bytes(allocator);
    if (auto written = ScriptModulePackage::Write(*program.Value(), args[3], bytes, reason);
        !written) {
        return ScriptModuleFail(output, allocator, args[0],
                                reason.IsEmpty() ? StringView(ErrorCodeName(written.Error()))
                                                 : reason.View());
    }

    // 쓴 byte를 실행 쪽과 같은 코드로 다시 읽어 본다(잘못된 꾸러미를 배포하지 않는다).
    auto package = ScriptModulePackage::Read(bytes.View(), reason);
    if (!package) {
        return ScriptModuleFail(output, allocator, args[0], reason.View());
    }

    if (auto replaced = ReplaceCommandFile(output, ScriptModuleName, args[1], bytes.View());
        !replaced || replaced.Value() != 0) {
        return replaced;
    }

    StringBuilder<512> text(allocator);
    text.AppendFormat(
        "script-module pack: wrote '{}' ({}, {} modules, {} game modules, {} bytes)\n", args[1],
        package.Value()->Name(), package.Value()->Program().ModuleCount(),
        package.Value()->Dependencies().Size(), bytes.Size());
    return text.HasFailed() ? Result<int32>::Failure(ErrorCode::OutOfMemory)
                            : ScriptModuleWrite(output, CommandletStream::Output, text.View(), 0);
}

Result<int32> ScriptModuleInfo(Span<const StringView> args, CommandletOutput& output,
                               Allocator& allocator) noexcept {
    if (args.Size() != 1) {
        return ScriptModuleWrite(output, CommandletStream::Error, ScriptModuleUsage, 2);
    }

    Result<int32> failure = Result<int32>::Success(1);
    Array<uint8> bytes(allocator);
    if (!ReadCommandFile(output, ScriptModuleName, args[0], bytes, failure)) {
        return failure;
    }

    StringBuilder<512> reason(allocator);
    auto read = ScriptModulePackage::Read(bytes.View(), reason);
    if (!read) {
        return ScriptModuleFail(output, allocator, args[0],
                                reason.IsEmpty() ? StringView(ErrorCodeName(read.Error()))
                                                 : reason.View());
    }

    const ScriptModulePackage& package = *read.Value();
    StringBuilder<1024> text(allocator);
    text.AppendFormat("module {}\n", package.Name());
    for (usize at = 0; at < package.Program().ModuleCount(); ++at) {
        const sparks::BytecodeModule& module = package.Program().Module(at);
        text.AppendFormat("  {}\n", module.String(module.path)); // LoadPack이 경로를 보았다
    }

    text.AppendFormat("game modules {}\n", package.Dependencies().Size());
    char hex[ContentHash::HexBytes + 1];
    for (const ScriptModuleDependency& row : package.Dependencies()) {
        row.interfaceHash.ToHex(hex);
        text.AppendFormat("  {} {}\n", StringView(hex, ContentHash::HexBytes), row.path.View());
    }

    return text.HasFailed() ? Result<int32>::Failure(ErrorCode::OutOfMemory)
                            : ScriptModuleWrite(output, CommandletStream::Output, text.View(), 0);
}

} // namespace

Result<int32> RunScriptModuleCommand(void* context, Span<const StringView> args,
                                     CommandletOutput& output) noexcept {
    Allocator& allocator = *static_cast<Allocator*>(context);
    if (!args.IsEmpty() && args[0] == "pack") {
        return ScriptModulePack(args.RightChop(1), output, allocator);
    }

    if (!args.IsEmpty() && args[0] == "info") {
        return ScriptModuleInfo(args.RightChop(1), output, allocator);
    }

    const bool help = args.Size() == 1 && args[0] == "--help";
    return ScriptModuleWrite(output, help ? CommandletStream::Output : CommandletStream::Error,
                             ScriptModuleUsage, help ? 0 : 2);
}

} // namespace rocks::commandlet_host
