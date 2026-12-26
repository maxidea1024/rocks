#include <ScriptGame/ScriptProgram.h>

#include <Core/Error.h>
#include <Core/Move.h>
#include "ScriptGameAllocator.h"

// 여러 프로그램을 하나로 합친다(Docs/Design/SparksRelease.ko.md 7.4절): 게임 프로그램 뒤에 외부
// 모듈의 프로그램을 붙여 session reload에 넘긴다. 모듈 객체는 함께 쥔다.
namespace rocks {

namespace {

// 진단에 적는 뺀 코드 이름이다.
StringView StripText(sparks::CodeStrip strip) noexcept {
    return strip == sparks::CodeStrip::None ? StringView("no") : sparks::CodeStripName(strip);
}

} // namespace

Result<UniquePtr<ScriptProgram>> ScriptProgram::Merge(Span<const ScriptProgram* const> programs,
                                                      StringBuilderBase& reason) noexcept {
    using Out = Result<UniquePtr<ScriptProgram>>;
    Allocator& allocator = detail::ScriptGameAllocator();
    auto made = UniquePtr<ScriptProgram>::TryMake(allocator);
    if (!made) {
        return Out::Failure(made.Error());
    }

    ScriptProgram& merged = *made.Value();
    bool stripKnown = false;
    for (const ScriptProgram* const program : programs) {
        // 모듈이 없는 프로그램은 뺀 코드를 말하지 않는다(스크립트 없는 게임).
        if (program->ModuleCount() == 0) {
            merged.strip_ = stripKnown ? merged.strip_ : program->strip_;
            continue;
        }

        if (stripKnown && program->strip_ != merged.strip_) {
            reason.AppendFormat("{} was built with {} code left out, but the program it joins has "
                                "{} code left out",
                                program->files_[0], StripText(program->strip_),
                                StripText(merged.strip_));
            return Out::Failure(ErrorCode::Unsupported);
        }

        merged.strip_ = program->strip_;
        stripKnown = true;
        const usize first = merged.modules_.Size();
        for (usize at = 0; at < program->modules_.Size(); ++at) {
            const sparks::BytecodeModule& module = *program->modules_[at];
            const StringView path = module.String(module.path);
            for (usize known = 0; known < first; ++known) {
                const sparks::BytecodeModule& other = *merged.modules_[known];
                if (other.String(other.path) == path) {
                    reason.AppendFormat("module '{}' of {} already exists in {}", path,
                                        program->files_[at], merged.files_[known]);
                    return Out::Failure(ErrorCode::AlreadyExists);
                }
            }

            String file(allocator);
            String package(allocator);
            if (!file.TryAssign(program->files_[at].View()) ||
                !package.TryAssign(program->packages_[at].View()) ||
                !merged.modules_.TryPushBack(program->modules_[at]) ||
                !merged.pointers_.TryPushBack(program->pointers_[at]) ||
                !merged.files_.TryPushBack(Move(file)) ||
                !merged.packages_.TryPushBack(Move(package))) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const usize end : program->groupEnds_) {
            if (!merged.groupEnds_.TryPushBack(first + end)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    // 선언 묶음은 프로그램 하나의 것이다. 합친 프로그램의 것이 아니므로 사본에만 둔다.
    if (programs.Size() == 1 &&
        !merged.declarations_.TryAppend(programs[0]->declarations_.View())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return Move(made);
}

} // namespace rocks
