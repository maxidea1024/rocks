#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptGame/Tests/ScriptProgramTestFiles.h>
#include <ScriptGame/Tests/ScriptProgramTestList.h>
#include <ScriptModules/ScriptModulePackage.h>

// 외부 모듈 꾸러미 시험의 장면이다: 메모리 파일에 둔 프로그램 목록에서 꾸러미 byte를 만든다.
namespace rocks::test::script_modules {

struct ModuleScene {
    ModuleScene() noexcept : files(allocator), reason(allocator), bytes(allocator) {
    }

    // modules의 프로그램을 읽는다.
    bool Load(Span<const script_game::TestListModule> modules, StringView strip = {}) noexcept {
        if (!script_game::PutTestProgram(files, allocator, "Mod/Sparks", modules, strip)) {
            return false;
        }

        auto loaded = ScriptProgram::Load(files, "Mod/Sparks/Program.sparkprogram.json", reason);
        if (!loaded) {
            return false;
        }

        program = rocks::Move(loaded.Value());
        return true;
    }

    bool Write(StringView name) noexcept {
        reason.Clear();
        return ScriptModulePackage::Write(*program, name, bytes, reason).IsOk();
    }

    SystemAllocator allocator;
    script_game::ProgramTestFiles files;
    StringBuilder<512> reason;
    Array<uint8> bytes;
    UniquePtr<ScriptProgram> program;
};

} // namespace rocks::test::script_modules
