#include <ScriptLevelHooks/ScriptCookPrograms.h>

#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <ScriptGame/ScriptProgram.h>

// 쿠킹할 Sparks 프로그램 묶음이다(Docs/Design/SparksRelease.ko.md 4절).
namespace rocks {

namespace {

StringView CookModulePath(const sparks::BytecodeModule& module) noexcept {
    return module.path == sparks::NoBytecodeIndex ? StringView() : module.String(module.path);
}

// 뺀 코드의 이름이다(진단 — CodeStripName은 None이 빈 글자다).
StringView CookStripText(sparks::CodeStrip strip) noexcept {
    return strip == sparks::CodeStrip::None ? StringView("none") : sparks::CodeStripName(strip);
}

// 두 프로그램이 같은 소스에서 나왔는지다. 다르면 처음 다른 모듈의 경로를 different에 둔다.
bool SameSources(const ScriptProgram& first, const ScriptProgram& second,
                 StringView& different) noexcept {
    const usize shared =
        first.ModuleCount() < second.ModuleCount() ? first.ModuleCount() : second.ModuleCount();
    for (usize at = 0; at < shared; ++at) {
        const sparks::BytecodeModule& a = first.Module(at);
        const sparks::BytecodeModule& b = second.Module(at);
        // 원문 해시는 본문까지, interface hash는 컴파일할 때 본 의존까지 가린다.
        if (CookModulePath(a) != CookModulePath(b) ||
            platform::MemoryCompare(a.contentHash, b.contentHash, sizeof(a.contentHash)) != 0 ||
            platform::MemoryCompare(a.interfaceHash, b.interfaceHash, sizeof(a.interfaceHash)) !=
                0) {
            different = CookModulePath(b);
            return false;
        }
    }

    if (first.ModuleCount() != second.ModuleCount()) {
        const ScriptProgram& longer = first.ModuleCount() > shared ? first : second;
        different = CookModulePath(longer.Module(shared));
        return false;
    }

    // 묶음은 의존 관계에서 나오므로 모듈이 모두 같으면 같다. 도구가 어긋나면 여기서 드러난다.
    usize at = 0;
    for (usize group = 0; group < first.GroupCount(); ++group) {
        if (group >= second.GroupCount() ||
            first.Group(group).Size() != second.Group(group).Size()) {
            different = CookModulePath(first.Module(at));
            return false;
        }

        at += first.Group(group).Size();
    }

    return true;
}

} // namespace

ScriptCookPrograms::Pack::Pack(Allocator& allocator) noexcept
    : listFile(allocator), bytes(allocator) {
}

ScriptCookPrograms::Pack::~Pack() = default;
ScriptCookPrograms::Pack::Pack(Pack&&) noexcept = default;
ScriptCookPrograms::Pack& ScriptCookPrograms::Pack::operator=(Pack&&) noexcept = default;

ScriptCookPrograms::ScriptCookPrograms(Allocator& allocator) noexcept
    : allocator_(allocator), packs_(allocator) {
}

ScriptCookPrograms::~ScriptCookPrograms() = default;

Result<void> ScriptCookPrograms::Load(platform::FileSystem& files, Span<const StringView> listFiles,
                                      StringBuilderBase& reason) noexcept {
    packs_.Clear();
    if (listFiles.IsEmpty()) {
        reason.Append("no Sparks program list was given");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto fail = [this](Result<void> failure) noexcept {
        packs_.Clear();
        return failure;
    };
    for (StringView listFile : listFiles) {
        auto loaded = ScriptProgram::Load(files, listFile, reason);
        if (!loaded) {
            return fail(Result<void>::Failure(loaded.Error()));
        }

        const ScriptProgram& program = *loaded.Value();
        StringView different;
        if (!packs_.IsEmpty() && !SameSources(Program(0), program, different)) {
            reason.AppendFormat("the Sparks programs {} and {} were built from different sources "
                                "(module '{}'); build every target again before cooking",
                                packs_[0].listFile.View(), listFile, different);
            return fail(Result<void>::Failure(ErrorCode::InvalidArgument));
        }

        if (auto added = Add(listFile, Move(loaded.Value()), reason); !added) {
            return fail(Move(added));
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptCookPrograms::Add(StringView listFile, UniquePtr<ScriptProgram>&& program,
                                     StringBuilderBase& reason) noexcept {
    for (const Pack& known : packs_) {
        if (known.strip == program->Strip()) {
            reason.AppendFormat("the Sparks programs {} and {} leave out the same code ({}); give "
                                "one program for each kind of target",
                                known.listFile.View(), listFile, CookStripText(program->Strip()));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Pack pack(allocator_);
    pack.strip = program->Strip();
    if (auto assigned = pack.listFile.TryAssign(listFile); !assigned) {
        return assigned;
    }

    if (auto written = program->WritePack(pack.bytes); !written) {
        if (written.Error() != ErrorCode::OutOfMemory) {
            reason.AppendFormat("the Sparks program {} cannot be packed for cooking ({})", listFile,
                                ErrorCodeName(written.Error()));
        }

        return written;
    }

    pack.program = Move(program);
    return packs_.TryPushBack(Move(pack));
}

StringView ScriptCookPrograms::CookFile() const noexcept {
    const Pack* best = nullptr;
    for (const Pack& pack : packs_) {
        if (best == nullptr || pack.strip < best->strip) {
            best = &pack;
        }
    }

    return best == nullptr ? StringView() : best->listFile.View();
}

} // namespace rocks
