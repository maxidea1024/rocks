#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <SparksCompiler/ScriptDeclarations.h>
#include <SparksVm/BytecodeFile.h>
#include "CommandInternal.h"
#include "ProgramList.h"
#include "ToolFiles.h"

// `sparks build`다(Docs/Design/SparksTools/02-StagesStructure.ko.md T7·7.1절·7.5절): 진단 없는
// 컴파일의 모듈마다
// `.sparkc`를 출력 폴더에 원자적으로 쓴다(내용이 같으면 쓰지 않는다). 발급 대기 ID가 있으면
// 거부하거나(`--issue-ids`면) 먼저 발급한다. `--program`(관리 출력 모드)이면 모듈 이름을 내용
// 주소로 하고, 끝에 프로그램 목록을 쓰고, 두 세대 목록 밖 `.sparkc`를 지운다
// (Docs/Design/ScriptRuntime/33-EI6d.ko.md 32.83절 d-D3·d-D4·d-D5). `--declarations`면 선언 묶음도
// 내용 주소 이름으로 쓴다(Docs/Design/SparksRelease.ko.md 8.1절).
namespace rocks::sparks::tools::detail {

namespace {

constexpr StringView BytecodeExtension = ".sparkc";
constexpr StringView DeclarationsExtension = ".sparkdecl";
constexpr StringView OutputLockName = ".lock";

// 관리 출력 모듈 이름에 넣는 파일 hash hex 글자 수(128 bit)다.
constexpr usize ModuleNameHashDigits = 32;

// 바로 앞 프로그램 목록으로 읽는 파일 크기 상한(16 MiB)이다. 넘으면 읽지 못한 목록으로 본다(깨진 큰
// 파일이 할당 실패로 매번 커밋을 막지 않게).
constexpr uint64 MaxPreviousProgramBytes = 16ull * 1024 * 1024;

constexpr StringView PreviousProgramProblem = "cannot read the previous program";

// 출력 폴더 아래 `.sparkc`와 `.sparkdecl`을 모으는 열거 상태다(목록 밖 파일 지우기).
struct StaleScan {
    Allocator* allocator = nullptr;
    platform::FileSystem* files = nullptr;
    Span<const String> kept; // 남길 파일 이름(마지막 구간)
    Array<String>* stale = nullptr;
    StringView folder; // 지금 폴더의 파일 시스템 경로
    ErrorCode error = ErrorCode::None;
};

// path(`/` 구분)의 마지막 구간이다.
StringView LastSegment(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != '/' && path.Data()[start - 1] != '\\') {
        --start;
    }

    return StringView(path.Data() + start, path.ByteCount() - start);
}

bool KeptName(Span<const String> kept, StringView name) noexcept {
    for (const String& item : kept) {
        if (item.View() == name) {
            return true;
        }
    }

    return false;
}

// path의 마지막 구간을 남길 이름 names에 더한다. 값 false는 할당 실패다.
bool KeepName(CommandContext& context, StringView path, Array<String>& names) noexcept {
    String name(context.allocator);
    return name.TryAssign(LastSegment(path)).IsOk() && names.TryPushBack(Move(name)).IsOk();
}

bool CollectStale(const platform::DirectoryEntry& entry, void* raw) noexcept;

// folder 아래를 훑는다. 값 false는 할당 실패(scan.error)다. 열 수 없는 폴더는 건너뛴다(목록이
// 커밋 지점이라 남은 파일은 읽히지 않는다).
bool ScanStale(StaleScan& scan, StringView folder) noexcept {
    StaleScan child = scan;
    child.folder = folder;
    (void)scan.files->EnumerateDirectory(folder.Data(), folder.ByteCount(), CollectStale, &child);
    scan.error = child.error;
    return scan.error == ErrorCode::None;
}

bool CollectStale(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& scan = *static_cast<StaleScan*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.isLink) {
        return true; // 링크는 따라가지 않는다
    }

    const bool directory = entry.info.type == platform::FileType::Directory;
    if (!directory && (entry.info.type != platform::FileType::File ||
                       (!name.EndsWith(BytecodeExtension, StringComparison::CaseSensitive) &&
                        !name.EndsWith(DeclarationsExtension, StringComparison::CaseSensitive)) ||
                       KeptName(scan.kept, name))) {
        return true;
    }

    auto path = Path::Combine(*scan.allocator, scan.folder, name);
    if (!path) {
        scan.error = path.Error();
        return false;
    }

    if (directory) {
        return ScanStale(scan, path.Value().View());
    }

    if (!scan.stale->TryPushBack(Move(path.Value()))) {
        scan.error = ErrorCode::OutOfMemory;
        return false;
    }

    return true;
}

// 바로 앞 프로그램 목록의 모듈·선언 묶음 파일 이름을 names에 더한다. 목록이 없으면 아무것도 더하지
// 않는다. 읽지 못하거나(크기 상한 초과 포함) 형식이 다르면(`format`이 1이 아니거나 `modules` 배열이
// 없음) 표준 오류에 한 줄로 알리고 더하지 않는다(그 세대 파일은 지워질 수 있다). 값은 종료
// 코드다(할당· 출력 실패면 ExitError).
int32 ReadPreviousNames(CommandContext& context, Array<String>& names) noexcept {
    const StringView target = context.arguments.program;
    platform::File file;
    const platform::FileStatus opened = file.Open(context.files, target.Data(), target.ByteCount(),
                                                  platform::FileOpenMode::ReadExisting);
    if (!opened) {
        return opened.code == platform::FileCode::NotFound
                   ? ExitSuccess
                   : ReportProblem(context, target, PreviousProgramProblem, ExitSuccess);
    }

    uint64 size = 0;
    Array<char> text(context.allocator);
    bool read = static_cast<bool>(file.Size(size)) && size <= MaxPreviousProgramBytes;
    if (read && !text.TryResize(static_cast<usize>(size))) {
        (void)file.Close();
        return ExitError;
    }

    read = read && (size == 0 || file.ReadExact(text.Data(), text.Size()).status);
    read = static_cast<bool>(file.Close()) && read;
    JsonDocument document(context.allocator);
    const JsonError parsed =
        read ? document.Parse(StringView(text.Data(), text.Size())) : JsonError{};
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        return ExitError;
    }

    bool known = read && parsed.Succeeded() && document.Root().IsObject();
    JsonValue modules;
    if (known) {
        const JsonValue format = document.Root().Find("format");
        auto value = format.IsNumber() ? format.TryGetInt64()
                                       : Result<int64>::Failure(ErrorCode::InvalidArgument);
        modules = document.Root().Find("modules");
        known = value && value.Value() == ProgramListFormat && modules.IsArray();
    }

    if (!known) {
        return ReportProblem(context, target, PreviousProgramProblem, ExitSuccess);
    }

    auto keep = [&](const JsonValue& entry) noexcept {
        const JsonValue item = entry.Find("file");
        return !item.IsString() || KeepName(context, item.GetString(), names);
    };
    const JsonValue declarations = document.Root().Find("declarations");
    if (declarations.IsObject() && !keep(declarations)) {
        return ExitError;
    }

    for (usize at = 0; at < modules.Size(); ++at) {
        if (!keep(modules.At(at))) {
            return ExitError;
        }
    }

    return ExitSuccess;
}

// 지운 모듈 파일(path)의 폴더부터 `--out` 바로 아래까지 비게 된 폴더를 지운다. 비어 있지 않거나
// 이미 없으면 멈춘다. 그 밖 실패는 표준 오류에 한 줄로 알리고 멈춘다. 값은 종료 코드다(할당·출력
// 실패면 ExitError).
int32 RemoveEmptyFolders(CommandContext& context, StringView path) noexcept {
    const usize outBytes = context.arguments.out.ByteCount();
    auto folder = Path::Parent(path);
    while (folder && folder.Value().ByteCount() > outBytes) {
        const StringView view = folder.Value();
        const platform::FileStatus deleted =
            context.files.DeleteDirectory(view.Data(), view.ByteCount());
        if (!deleted) {
            if (deleted.code == platform::FileCode::DirectoryNotEmpty ||
                deleted.code == platform::FileCode::NotFound) {
                return ExitSuccess;
            }

            return ReportProblem(context, view, "cannot remove the empty folder", ExitSuccess);
        }

        folder = Path::Parent(view);
    }

    return ExitSuccess;
}

// 새 목록과 바로 앞 목록 어디에도 없는 `.sparkc`·`.sparkdecl`을 지우고(파일 이름 비교) 비게 된
// 폴더도 지운다. 지우지 못한 파일·폴더는 표준 오류에 한 줄로 알리고 계속한다. removed는 지운 파일
// 수, 값은 종료 코드다(할당·출력 실패면 ExitError).
int32 RemoveStale(CommandContext& context, Span<const ProgramModule> modules, Array<String>& kept,
                  uint32& removed) noexcept {
    removed = 0;
    for (const ProgramModule& module : modules) {
        if (!KeepName(context, module.file.View(), kept)) {
            return ExitError;
        }
    }

    Array<String> stale(context.allocator);
    StaleScan scan;
    scan.allocator = &context.allocator;
    scan.files = &context.files;
    scan.kept = kept.View();
    scan.stale = &stale;
    if (!ScanStale(scan, context.arguments.out)) {
        return ExitError; // scan.error는 할당 실패뿐이다
    }

    algo::Sort(stale.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    for (const String& path : stale) {
        if (context.files.Delete(path.Data(), path.ByteCount())) {
            ++removed;
        } else if (ReportProblem(context, path.View(),
                                 "cannot remove the module that is not in the program",
                                 ExitSuccess) == ExitError) {
            return ExitError;
        }
    }

    // 폴더는 파일을 모두 지운 뒤에 본다(같은 폴더의 다른 낡은 파일이 아직 남아 있지 않게).
    for (const String& path : stale) {
        if (RemoveEmptyFolders(context, path.View()) == ExitError) {
            return ExitError;
        }
    }

    return ExitSuccess;
}

// `--out` 아래 relative 파일의 내용이 bytes가 되게 한다(폴더를 만들고, 같으면 쓰지 않는다). 값은
// 종료 코드, changed는 쓴 여부다.
int32 WriteOutputFile(CommandContext& context, StringView relative, Span<const uint8> bytes,
                      bool& changed) noexcept {
    changed = false;
    auto target = Path::Combine(context.allocator, context.arguments.out, relative);
    if (!target) {
        return target.Error() == ErrorCode::OutOfMemory
                   ? ExitError
                   : ReportProblem(context, context.arguments.out, "cannot use the output folder",
                                   ExitError);
    }

    const StringView path = target.Value().View();
    auto folder = Path::Parent(path);
    if (!folder) {
        return folder.Error() == ErrorCode::OutOfMemory
                   ? ExitError
                   : ReportProblem(context, context.arguments.out, "cannot use the output folder",
                                   ExitError);
    }

    if (!folder.Value().IsEmpty() &&
        !platform::MakeDirectoryTree(context.files, folder.Value().Data(),
                                     folder.Value().ByteCount())) {
        return ReportProblem(context, folder.Value(), "cannot create the folder", ExitError);
    }

    auto compared = CompareFile(context.allocator, context.files, path, bytes);
    if (!compared) {
        return ExitError;
    }

    if (!compared.Value().status) {
        return ReportProblem(context, path, "cannot read the file", ExitError);
    }

    if (compared.Value().same) {
        return ExitSuccess;
    }

    auto replaced = ReplaceFile(context.allocator, context.files, path, bytes);
    if (!replaced) {
        return ExitError;
    }

    if (!replaced.Value()) {
        return ReportProblem(context, path,
                             replaced.Value().code == platform::FileCode::NotDurable
                                 ? NotDurableMessage
                                 : StringView("cannot write the file"),
                             ExitError);
    }

    changed = true;
    return ExitSuccess;
}

// 쓸 컴파일이다: 진단과 발급 대기가 없다(원래 컴파일이거나 발급 뒤의 확인 컴파일).
struct BuiltProgram {
    const Compilation& compilation;
    const SourceSet& sources;
    Span<const uint32> modules;  // 작업 공간 파일마다
    Span<const uint32> packages; // 작업 공간 패키지마다
    Span<const WorkspaceInput> inputs;
};

static_assert(static_cast<uint8>(WorkspaceFileKind::Schema) ==
                      static_cast<uint8>(DeclarationKind::Schema) &&
                  static_cast<uint8>(WorkspaceFileKind::Dictionary) ==
                      static_cast<uint8>(DeclarationKind::Dictionary) &&
                  static_cast<uint8>(WorkspaceFileKind::Manifest) ==
                      static_cast<uint8>(DeclarationKind::Manifest) &&
                  static_cast<uint8>(WorkspaceFileKind::Ids) ==
                      static_cast<uint8>(DeclarationKind::Ids) &&
                  static_cast<uint8>(WorkspaceFileKind::Module) ==
                      static_cast<uint8>(DeclarationKind::Module),
              "the declaration bundle keeps the order of the workspace inputs");

// 선언 묶음을 `--out`에 쓴다: `Declarations.<파일 hash 앞 32 hex>.sparkdecl`. 프로그램의 정체는
// 적재 순서(order)의 모듈로 정한다(게임이 읽은 프로그램에서 같은 값을 구한다). 값은 종료 코드다.
int32 WriteDeclarations(CommandContext& context, const BuiltProgram& built,
                        Span<const ProgramModule> modules, Span<const uint32> order,
                        ProgramDeclarations& out) noexcept {
    ScriptDeclarations declarations(context.allocator);
    StringBuilder<256> name(context.allocator);
    auto failed = [&](ErrorCode error) noexcept {
        return error == ErrorCode::CapacityExceeded
                   ? ReportProblem(context, context.arguments.out,
                                   "the declarations are too large for a .sparkdecl file",
                                   ExitError)
                   : int32{ExitError};
    };
    for (const WorkspaceInput& input : built.inputs) {
        // 진단 경로에는 빌드한 기계의 폴더가 들 수 있어 싣지 않는다.
        const SourceFile& source = built.sources.Get(input.source);
        name.Clear();
        if (input.kind == WorkspaceFileKind::Module) {
            name.Append(built.compilation.ModulePath(input.module));
        } else {
            if (input.kind == WorkspaceFileKind::Manifest || input.kind == WorkspaceFileKind::Ids) {
                name.AppendFormat("{}/", built.compilation.Manifest(input.package).Name());
            }

            name.Append(LastSegment(source.Path()));
        }

        if (name.HasFailed()) {
            return ExitError;
        }

        if (auto added = declarations.Add(static_cast<DeclarationKind>(input.kind), input.package,
                                          name.View(), source.Text());
            !added) {
            return failed(added.Error());
        }
    }

    Array<const BytecodeModule*> loaded(context.allocator);
    for (const uint32 at : order) {
        if (!loaded.TryPushBack(modules[at].bytecode)) {
            return ExitError;
        }
    }

    Array<uint8> bytes(context.allocator);
    if (auto encoded = declarations.Write(HashScriptProgram(loaded.View()), bytes); !encoded) {
        return failed(encoded.Error());
    }

    out.fileHash = ContentHasher::Hash(bytes.View());
    char hex[ContentHash::HexBytes + 1];
    out.fileHash.ToHex(hex);
    name.Clear();
    name.AppendFormat("Declarations.{}{}", StringView(hex, ModuleNameHashDigits),
                      DeclarationsExtension);
    if (name.HasFailed() || !out.file.TryAssign(name.View())) {
        return ExitError;
    }

    bool changed = false;
    return WriteOutputFile(context, out.file.View(), bytes.View(), changed);
}

// 프로그램 목록을 쓴다(내용이 같으면 쓰지 않는다). `--declarations`면 그 앞에 선언 묶음을 쓰고
// 이름을 kept에 더한다. 목록의 수정 시각은 명령 시작 시각이다(7.5절 개정 26 — compile 도중 저장한
// 원천이 목록보다 늦게 남는다). 값은 종료 코드, changed는 쓴 여부다.
int32 WriteProgram(CommandContext& context, const BuiltProgram& built,
                   Span<const ProgramModule> modules, Array<String>& kept, bool& changed) noexcept {
    changed = false;
    Array<uint32> order(context.allocator);
    Array<uint32> cycles(context.allocator);
    if (!OrderProgram(context.allocator, built.compilation, modules, order, cycles)) {
        return ExitError;
    }

    ProgramDeclarations declarations(context.allocator);
    if (context.arguments.declarations) {
        if (const int32 code =
                WriteDeclarations(context, built, modules, order.View(), declarations);
            code != ExitSuccess) {
            return code;
        }

        if (!KeepName(context, declarations.file.View(), kept)) {
            return ExitError;
        }
    }

    StringBuilder<OutputInlineBytes> list(context.allocator);
    if (auto appended = AppendProgramList(list, built.compilation, modules, order.View(),
                                          cycles.View(), context.moduleFolder.View(), declarations);
        !appended) {
        return ExitError; // 이름은 컴파일러가 검사한 UTF-8이라 할당 실패만 남는다
    }

    const StringView target = context.arguments.program;
    auto folder = Path::Parent(target);
    if (!folder) {
        return folder.Error() == ErrorCode::OutOfMemory
                   ? ExitError
                   : ReportProblem(context, target, "cannot use the program file", ExitError);
    }

    if (!folder.Value().IsEmpty() &&
        !platform::MakeDirectoryTree(context.files, folder.Value().Data(),
                                     folder.Value().ByteCount())) {
        return ReportProblem(context, folder.Value(), "cannot create the folder", ExitError);
    }

    auto compared = CompareFile(context.allocator, context.files, target, BytesOf(list.View()));
    if (!compared) {
        return ExitError;
    }

    if (!compared.Value().status) {
        return ReportProblem(context, target, "cannot read the file", ExitError);
    }

    if (!compared.Value().same) {
        auto replaced = ReplaceFile(context.allocator, context.files, target, BytesOf(list.View()));
        if (!replaced) {
            return ExitError;
        }

        if (!replaced.Value()) {
            return ReportProblem(context, target,
                                 replaced.Value().code == platform::FileCode::NotDurable
                                     ? NotDurableMessage
                                     : StringView("cannot write the file"),
                                 ExitError);
        }

        changed = true;
    }

    // 내용이 같아도 시각은 찍는다(목록 시각 = 마지막 성공한 compile의 시작 — 7.5절 개정 25·26,
    // 편집기의 원천보다 오래됨 판정).
    if (!context.files.SetModifiedTime(target.Data(), target.ByteCount(), context.startedTicks)) {
        return ReportProblem(context, target, "cannot update the file time", ExitError);
    }

    return ExitSuccess;
}

// 모듈 하나의 `--out` 기준 상대 경로를 relative에 쓴다: `<패키지 이름>/<모듈 경로>.sparkc`, 관리
// 출력이면 `<패키지 이름>/<모듈 경로>.<파일 hash 앞 32 hex>.sparkc`.
Result<void> ModuleRelative(const Compilation& compilation, const WorkspaceFile& file,
                            uint32 package, const ContentHash* hash, String& relative) noexcept {
    const StringView modulePath = file.modulePath.View();
    if (auto appended = relative.TryAppend(compilation.Manifest(package).Name()); !appended) {
        return appended;
    }

    if (auto appended = relative.TryAppend("/"); !appended) {
        return appended;
    }

    if (auto appended = relative.TryAppend(
            StringView(modulePath.Data(), modulePath.ByteCount() - SourceExtension.ByteCount()));
        !appended) {
        return appended;
    }

    if (hash != nullptr) {
        char hex[ContentHash::HexBytes + 1];
        hash->ToHex(hex);
        if (auto appended = relative.TryAppend("."); !appended) {
            return appended;
        }

        if (auto appended = relative.TryAppend(StringView(hex, ModuleNameHashDigits)); !appended) {
            return appended;
        }
    }

    return relative.TryAppend(BytecodeExtension);
}

// built의 모듈을 쓰고, `--program`이면 목록을 쓰고 두 세대 목록 밖 파일을 지운다.
int32 WriteModules(CommandContext& context, const BuiltProgram& built,
                   StringBuilderBase& text) noexcept {
    const bool managed = context.arguments.hasProgram;
    Array<usize> order(context.allocator);
    if (!ModuleOrder(context.workspace, false, order)) {
        return ExitError;
    }

    const Span<const WorkspaceFile> files = context.workspace.Files();
    Array<uint8> bytes(context.allocator);
    Array<ProgramModule> program(context.allocator);
    uint32 written = 0;
    uint32 done = 0;
    const uint32 total = static_cast<uint32>(order.Size());
    if (!EmitProgress(context, "write", done, total)) {
        return ExitError;
    }

    for (const usize at : order) {
        const WorkspaceFile& file = files[at];
        const BytecodeModule* module = built.compilation.ModuleBytecode(built.modules[at]);
        if (module == nullptr) {
            return ExitError; // 진단 없는 컴파일의 모듈은 모두 bytecode가 있다
        }

        bytes.Clear();
        if (auto encoded = WriteBytecodeFile(*module, bytes); !encoded) {
            return encoded.Error() == ErrorCode::OutOfMemory
                       ? ExitError
                       : ReportProblem(context, file.path.View(),
                                       "the module is too large for a .sparkc file", ExitError);
        }

        ProgramModule entry(context.allocator);
        entry.module = built.modules[at];
        entry.bytecode = module;
        entry.fileHash = ContentHasher::Hash(bytes.View());
        if (!ModuleRelative(built.compilation, file, built.packages[file.package],
                            managed ? &entry.fileHash : nullptr, entry.file)) {
            return ExitError;
        }

        bool changed = false;
        if (const int32 code = WriteOutputFile(context, entry.file.View(), bytes.View(), changed);
            code != ExitSuccess) {
            return code;
        }

        if (managed && !program.TryPushBack(Move(entry))) {
            return ExitError;
        }

        written += changed ? 1 : 0;
        if (!EmitProgress(context, "write", ++done, total)) {
            return ExitError;
        }
    }

    context.report.written = written;
    text.AppendFormat("wrote {} of {} modules\n", written, order.Size());
    if (!managed) {
        return ExitSuccess;
    }

    // 목록이 커밋 지점이다: 모듈을 모두 쓴 뒤에 쓰고, 그 뒤에 두 세대 목록 밖 모듈을 지운다. 바로
    // 앞 목록은 교체 전에 읽는다.
    Array<String> kept(context.allocator);
    if (ReadPreviousNames(context, kept) == ExitError) {
        return ExitError;
    }

    bool changed = false;
    if (const int32 code = WriteProgram(context, built, program.View(), kept, changed);
        code != ExitSuccess) {
        return code;
    }

    uint32 removed = 0;
    if (RemoveStale(context, program.View(), kept, removed) == ExitError) {
        return ExitError;
    }

    context.report.program = true;
    context.report.programChanged = changed;
    context.report.removed = removed;

    text.AppendFormat("program {}\n", changed ? StringView("changed") : StringView("unchanged"));
    if (removed != 0) {
        text.AppendFormat("removed {} files that are not in the program\n", removed);
    }

    return ExitSuccess;
}

// 관리 출력 잠금(`<out>/.lock`)을 잡고 body를 돌린 뒤 놓는다(실패 경로 포함).
template <typename Body>
int32 WithOutputLock(CommandContext& context, Body&& body) noexcept {
    if (!context.arguments.hasProgram) {
        return body();
    }

    const StringView out = context.arguments.out;
    if (!platform::MakeDirectoryTree(context.files, out.Data(), out.ByteCount())) {
        return ReportProblem(context, out, "cannot create the folder", ExitError);
    }

    auto lockPath = Path::Combine(context.allocator, out, OutputLockName);
    if (!lockPath) {
        return lockPath.Error() == ErrorCode::OutOfMemory
                   ? ExitError
                   : ReportProblem(context, out, "cannot use the output folder", ExitError);
    }

    const StringView lockView = lockPath.Value().View();
    platform::File lock;
    const platform::FileStatus locked = lock.Open(
        context.files, lockView.Data(), lockView.ByteCount(), platform::FileOpenMode::CreateNew);
    if (!locked) {
        if (locked.code == platform::FileCode::AlreadyExists) {
            return ReportProblem(context, lockView,
                                 "another Sparks compile is using the folder (delete the lock "
                                 "file if no compile is running)",
                                 ExitFailure);
        }

        return ReportProblem(context, lockView, "cannot create the lock file", ExitError);
    }

    int32 code = body();
    const bool closed = static_cast<bool>(lock.Close());
    const bool deleted =
        static_cast<bool>(context.files.Delete(lockView.Data(), lockView.ByteCount()));
    // body가 실패했어도 알린다: 남은 잠금이 다음 실행을 막을 때 그 까닭이 보이게 한다.
    if (!closed || !deleted) {
        const int32 reported =
            ReportProblem(context, lockView, "cannot delete the lock file", ExitError);
        code = code == ExitSuccess ? reported : code;
    }

    return code;
}

} // namespace

Result<String> BuildAbsolutePath(Allocator& allocator, StringView path) noexcept {
    auto root = Path::Root(path);
    if (!root) {
        return Result<String>::Failure(root.Error());
    }

    if (root.Value() != PathRoot::Relative) {
        return Path::Normalize(allocator, path);
    }

    usize bytes = 0;
    const platform::FileStatus sized =
        platform::GetStandardDirectory(platform::StandardDirectory::Working, nullptr, 0, bytes);
    if (sized.code != platform::FileCode::Overflow) {
        return Result<String>::Failure(sized ? ErrorCode::InvalidArgument : ErrorCode::NotFound);
    }

    Array<char> working(allocator);
    if (!working.TryResize(bytes + 1)) {
        return Result<String>::Failure(ErrorCode::OutOfMemory);
    }

    if (!platform::GetStandardDirectory(platform::StandardDirectory::Working, working.Data(),
                                        working.Size(), bytes)) {
        return Result<String>::Failure(ErrorCode::NotFound);
    }

    return Path::MakeAbsolute(allocator, StringView(working.Data(), bytes), path);
}

Result<bool> ProgramModuleFolder(Allocator& allocator, StringView out, StringView program,
                                 String& folder) noexcept {
    folder.Clear();
    auto absoluteOut = BuildAbsolutePath(allocator, out);
    if (!absoluteOut) {
        return Result<bool>::Failure(absoluteOut.Error());
    }

    auto absoluteProgram = BuildAbsolutePath(allocator, program);
    if (!absoluteProgram) {
        return Result<bool>::Failure(absoluteProgram.Error());
    }

    auto parent = Path::Parent(absoluteProgram.Value().View());
    if (!parent) {
        return Result<bool>::Failure(parent.Error());
    }

    // Windows 경로는 대소문자를 가리지 않는다(Path는 드라이브 글자만 가린다). ASCII 소문자 사본으로
    // 비교한다 — 소문자로 바꿔도 byte 길이가 같으므로 상대 경로는 원래 out 절대 경로의 끝부분이다.
    String base(allocator);
    String target(allocator);
    if (auto assigned = base.TryAssign(parent.Value()); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    if (auto assigned = target.TryAssign(absoluteOut.Value().View()); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    if (Path::HostStyle() == PathStyle::Windows) {
        base.ToLowerAscii();
        target.ToLowerAscii();
    }

    auto relative = Path::MakeRelative(allocator, base.View(), target.View());
    if (!relative) {
        // 서로 다른 루트(다른 드라이브)는 목록 폴더 밖이다.
        return relative.Error() == ErrorCode::InvalidArgument
                   ? Result<bool>::Success(false)
                   : Result<bool>::Failure(relative.Error());
    }

    const StringView text = relative.Value().View();
    if (text == ".") {
        return Result<bool>::Success(true);
    }

    // 첫 구간이 `..`이면 목록 폴더 밖이다.
    if (text == ".." || text.StartsWith("../") || text.StartsWith("..\\")) {
        return Result<bool>::Success(false);
    }

    const StringView original = absoluteOut.Value().View();
    if (text.ByteCount() > original.ByteCount()) {
        return Result<bool>::Success(false);
    }

    const StringView tail =
        original.SliceBytes(original.ByteCount() - text.ByteCount(), text.ByteCount());
    if (auto assigned = folder.TryAssign(tail); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    if (auto replaced = folder.TryReplace("\\", "/", StringComparison::CaseSensitive); !replaced) {
        return Result<bool>::Failure(replaced.Error());
    }

    return Result<bool>::Success(true);
}

int32 RunBuild(CommandContext& context, StringBuilderBase& text) noexcept {
    AppendSummary(text, context);
    if (context.diagnostics.Count() != 0) {
        return ExitFailure; // 진단이 있으면 아무것도 쓰지 않는다
    }

    const uint32 pending = context.compilation.PendingIdCount();
    if (pending == 0) {
        return WithOutputLock(context, [&]() noexcept {
            return WriteModules(context,
                                BuiltProgram{context.compilation, context.sources,
                                             context.modules.View(), context.packages.View(),
                                             context.inputs.View()},
                                text);
        });
    }

    // 발급 대기가 있으면 ID 0 선언을 쓰지 않는다(32.83절 d-D4).
    if (!context.arguments.issueIds) {
        StringBuilder<OutputInlineBytes> message(context.allocator);
        message.AppendFormat("{} stable IDs are pending; run 'sparks build --issue-ids' or "
                             "'sparks ids' to issue them",
                             pending);
        return message.HasFailed()
                   ? ExitError
                   : ReportProblem(context, StringView(), message.View(), ExitFailure);
    }

    // 발급하고, 발급한 manifest로 한 확인 컴파일의 결과로 쓴다(다시 컴파일하지 않는다).
    VerifiedCompile verified(context.allocator);
    if (const int32 code = IssueIds(context, text, &verified); code != ExitSuccess) {
        return code;
    }

    return WithOutputLock(context, [&]() noexcept {
        return WriteModules(context,
                            BuiltProgram{verified.compilation, verified.sources,
                                         verified.modules.View(), verified.packages.View(),
                                         verified.inputs.View()},
                            text);
    });
}

} // namespace rocks::sparks::tools::detail
