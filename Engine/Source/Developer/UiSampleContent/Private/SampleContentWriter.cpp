#include <UiSampleContent/SampleContentWriter.h>

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

// 견본 에셋 명령의 공용 도구 구현이다. 패키지 만들기·저장은 에셋 서비스가 맡고 여기서는 인수·잠금·
// 휴지통과 되돌리기·출력만 다룬다.
namespace rocks::commandlet_host {

namespace {

// 공통 인수다.
struct SampleContentArgs {
    StringView project;
    StringView wait;
    bool replace = false;
    bool help = false;
};

// 휴지통으로 옮긴 원본 하나다.
struct TrashedPackage {
    explicit TrashedPackage(Allocator& allocator) noexcept : file(allocator) {
    }

    TrashedPackage(TrashedPackage&&) noexcept = default;
    TrashedPackage& operator=(TrashedPackage&&) noexcept = default;

    usize asset = 0;
    String file;
    usize aliases = 0;
};

// 한 실행의 상태다: 명령(쓰는 순서 표), 앞에서부터 저장한 수, 휴지통으로 옮긴 원본.
struct SampleRunState {
    SampleRunState(const SampleContentCommand& run, Allocator& allocator) noexcept
        : command(run), trashed(allocator) {
    }

    const SampleContentCommand& command;
    usize written = 0;
    Array<TrashedPackage> trashed;
};

// 인수를 읽는다(사용법 위반은 false — 모르는 인수·같은 옵션 둘·잘못된 --wait=).
bool ParseSampleContent(Span<const StringView> args, SampleContentArgs& out) noexcept {
    if (args.Size() == 1 && args[0] == "--help") {
        out.help = true;
        return true;
    }

    bool projectSeen = false;
    bool waitSeen = false;
    for (StringView argument : args) {
        if (argument == "--replace") {
            if (out.replace) {
                return false;
            }

            out.replace = true;
            continue;
        }

        struct Option {
            StringView prefix;
            StringView* slot;
            bool* seen;
        };

        const Option options[] = {{"--project=", &out.project, &projectSeen},
                                  {"--wait=", &out.wait, &waitSeen}};
        bool matched = false;
        for (const Option& option : options) {
            if (!argument.StartsWith(option.prefix, StringComparison::CaseSensitive)) {
                continue;
            }

            const StringView value(argument.Data() + option.prefix.ByteCount(),
                                   argument.ByteCount() - option.prefix.ByteCount());
            if (*option.seen || value.IsEmpty()) {
                return false;
            }

            *option.slot = value;
            *option.seen = true;
            matched = true;
            break;
        }

        if (!matched) {
            return false;
        }
    }

    uint32 milliseconds = 0;
    return out.wait.IsEmpty() || ParseWaitMilliseconds(out.wait, milliseconds);
}

// 경로에 패키지가 있는지다(경로 읽기·색인 조회 실패는 그 오류).
Result<bool> HasPackage(Allocator& allocator, EditSession& session, StringView path) noexcept {
    auto parsed = ParseLogicalPath(allocator, path);
    if (!parsed) {
        return Result<bool>::Failure(parsed.Error());
    }

    // 같은 경로 둘(AlreadyExists)도 있는 것이다(옮기기·만들기가 그 진단을 낸다).
    auto found = session.service->Index().FindByPath(parsed.Value());
    if (!found && found.Error() != ErrorCode::NotFound &&
        found.Error() != ErrorCode::AlreadyExists) {
        return Result<bool>::Failure(found.Error());
    }

    return Result<bool>::Success(found || found.Error() == ErrorCode::AlreadyExists);
}

// --replace가 아닐 때: 생성 경로 중 하나라도 패키지가 있으면 첫 경로로 DuplicatePath 줄을 쓰고
// false다(아무것도 쓰지 않는다).
bool CheckPathsFree(CommandletOutput& output, Allocator& allocator, EditSession& session,
                    const SampleRunState& state, Result<int32>& failure) noexcept {
    for (const SampleContentAsset& asset : state.command.assets) {
        auto exists = HasPackage(allocator, session, asset.path);
        if (!exists) {
            failure = Result<int32>::Failure(exists.Error());
            return false;
        }

        if (exists.Value()) {
            failure =
                Fail(output, allocator, state.command.name, 1,
                     "DuplicatePath: {}: a package exists at the path (use --replace)", asset.path);
            return false;
        }
    }

    return true;
}

// --replace: asset 경로에 패키지가 있으면 휴지통으로 옮겨 state.trashed에 더한다(없으면 그대로
// 성공). 참조자가 있어도 옮긴다(force) — 같은 고정 id로 다시 쓰므로 참조가 그대로 이어진다. 이
// 경로를 가리키는 별칭은 지워진다(경고 줄은 여기서 쓴다). 실패하면 줄을 쓰고 failure에 종료 코드를
// 둔다.
bool MoveToTrash(CommandletOutput& output, Allocator& allocator, EditSession& session,
                 SampleRunState& state, usize index, Result<int32>& failure) noexcept {
    const SampleContentAsset& asset = state.command.assets[index];
    auto exists = HasPackage(allocator, session, asset.path);
    if (!exists || !exists.Value()) {
        if (!exists) {
            failure = Result<int32>::Failure(exists.Error());
        }

        return static_cast<bool>(exists);
    }

    String trash(allocator);
    if (auto appended = trash.TryAppend(session.layout.SavedDirectory()); !appended) {
        failure = Result<int32>::Failure(appended.Error());
        return false;
    }

    if (auto appended = trash.TryAppend(state.command.trashFolder); !appended) {
        failure = Result<int32>::Failure(appended.Error());
        return false;
    }

    AssetDiagnostic diagnostic;
    AssetDeleteResult result(allocator);
    auto moved = session.service->DeleteToTrash(session.lock, asset.path, true, trash.View(),
                                                result, &session.warnings, &diagnostic);
    // 옮기기 경고(지운 별칭 등)는 여기서 쓰고 비운다(저장 경고와 섞지 않는다).
    if (auto warned = WriteWarnings(output, allocator, state.command.name, session.warnings);
        !warned) {
        failure = Move(warned);
        return false;
    }

    session.warnings.Clear();
    if (!moved) {
        failure = WriteFailure(output, allocator, state.command.name, asset.path,
                               session.diagnostics, diagnostic, moved.Error());
        return false;
    }

    // 디스크에 파일이 없던 항목은 옮길 것이 없다(되살릴 것도 없다).
    if (result.trashFile.IsEmpty()) {
        return true;
    }

    TrashedPackage trashed(allocator);
    trashed.asset = index;
    trashed.file = Move(result.trashFile);
    trashed.aliases = result.aliases;
    if (auto kept = state.trashed.TryPushBack(Move(trashed)); !kept) {
        failure = Result<int32>::Failure(kept.Error());
        return false;
    }

    return true;
}

// 쓰다가 실패한 뒤 되돌린다: 실패한 에셋(저장하지 않은 새 패키지가 남았으면 닫는다 — 없으면
// NotFound)과 이번에 쓴 것을 거꾸로 지우고(참조하는 쪽이 먼저 닫혀 Busy가 없다), 휴지통의 원본을
// 모두 제자리로 되살린다. 되살린 것마다 줄을 쓰고(옮길 때 지운 별칭 aliases개는 되살리지 않는다 —
// AssetService::Restore 규칙), 되살리지 못한 것은 진단 줄과 휴지통 파일 경로를 쓴다. 모두
// 되살렸으면 written(실패 코드·오류)을 그대로, 하나라도 못 되살렸으면 1이다.
Result<int32> RollBack(CommandletOutput& output, Allocator& allocator, EditSession& session,
                       SampleRunState& state, usize failed, Result<int32> written) noexcept {
    bool kept = true;
    for (usize step = 0; step <= state.written; ++step) {
        // 실패한 에셋(failed — 표 밖이면 없음)이 먼저, 그다음 쓴 것을 거꾸로.
        const usize index = step == 0 ? failed : state.written - step;
        if (index >= state.command.assets.Size()) {
            continue;
        }

        const StringView path = state.command.assets[index].path;
        AssetDeleteResult closed(allocator);
        auto removed = session.service->Delete(session.lock, path, true, closed, nullptr, nullptr);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            kept = false;
            auto line = Fail(output, allocator, state.command.name, 1,
                             "{}: {}: the new package could not be removed",
                             ErrorCodeName(removed.Error()), path);
            if (!line) {
                return line;
            }
        }
    }

    for (const TrashedPackage& trashed : state.trashed) {
        const StringView path = state.command.assets[trashed.asset].path;
        AssetDiagnostic diagnostic;
        AssetRestoreResult restored(allocator);
        auto restore = session.service->Restore(session.lock, trashed.file.View(), path, restored,
                                                &diagnostic);
        if (!restore) {
            kept = false;
            // 앞선 대입 진단(session.diagnostics)이 되돌리기 원인을 가리지 않게 빈 진단을 넘긴다
            // (WriteFailure는 대입 진단이 있으면 그것만 쓴다).
            const reflection_text::TextDiagnostics none(allocator);
            if (auto reported = WriteFailure(output, allocator, state.command.name, path, none,
                                             diagnostic, restore.Error());
                !reported) {
                return reported;
            }

            if (auto line = Fail(output, allocator, state.command.name, 1,
                                 "{}: the original package could not be restored; it is at {}",
                                 path, trashed.file.View());
                !line) {
                return line;
            }

            continue;
        }

        auto line = trashed.aliases == 0
                        ? Fail(output, allocator, state.command.name, 0,
                               "{}: restored the original package", path)
                        : Fail(output, allocator, state.command.name, 0,
                               "{}: restored the original package ({} removed aliases are not "
                               "restored)",
                               path, trashed.aliases);
        if (!line) {
            return line;
        }
    }

    return kept ? Move(written) : Result<int32>::Success(1);
}

} // namespace

ObjectRegistry& SampleContentWriter::Objects() const noexcept {
    return session_->service->Packages().Registry();
}

Result<void> SampleContentWriter::EngineFile(StringView relative, String& out) const noexcept {
    out.Clear();
    if (auto appended = out.TryAppend(session_->layout.EngineDirectory()); !appended) {
        return appended;
    }

    if (auto appended = out.TryAppend("/"); !appended) {
        return appended;
    }

    return out.TryAppend(relative);
}

Result<ObjectHandle> SampleContentWriter::OpenAsset(AssetId id) noexcept {
    EditorPackageSet& set = session_->service->Packages();
    auto package = set.Open(id);
    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return set.Registry().FindChild(set.Access(), package.Value(), StringView());
}

Result<int32>
SampleContentWriter::ImportFile(const SampleContentAsset& asset, StringView source,
                                StringView importer,
                                Span<const reflection_text::TextAssignment> settings) noexcept {
    const AssetImportSourceInput sources[] = {{DefaultImportSourceRole, source}};
    AssetImportResult result(*allocator_);
    AssetDiagnostic diagnostic;
    auto imported = session_->service->Import(
        session_->lock, asset.path, sources, importer, settings, session_->diagnostics, result,
        &session_->warnings, &diagnostic, AssetImportIds{asset.id, {}});
    if (auto warned = FlushWarnings(); !warned) {
        return warned;
    }

    return imported ? Result<int32>::Success(0)
                    : WriteFailure(*output_, *allocator_, command_, asset.path,
                                   session_->diagnostics, diagnostic, imported.Error());
}

Result<int32> SampleContentWriter::FlushWarnings() noexcept {
    auto warned = WriteWarnings(*output_, *allocator_, command_, session_->warnings);
    if (warned) {
        session_->warnings.Clear();
    }

    return warned;
}

ObjectHandle SampleContentWriter::CreatePackage(const SampleContentAsset& asset, TypeId type,
                                                StringView what, Result<int32>& failure) noexcept {
    auto path = ParseLogicalPath(*allocator_, asset.path);
    if (!path) {
        failure = Result<int32>::Failure(path.Error());
        return {};
    }

    EditorPackageSet& set = session_->service->Packages();
    AssetDiagnostic diagnostic;
    auto package = set.Create(path.Value(), type, asset.id, &diagnostic);
    if (!package) {
        failure = WriteFailure(*output_, *allocator_, command_, asset.path, session_->diagnostics,
                               diagnostic, package.Error());
        return {};
    }

    // 대표 에셋은 패키지의 이름 없는 자식이다(EditorPackageSet::Create). 새 패키지는 이미 dirty다.
    auto object = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    if (!object) {
        failure = Fail(*output_, *allocator_, command_, 1, "{}: {}: no {} asset",
                       ErrorCodeName(object.Error()), asset.path, what);
        return {};
    }

    return object.Value();
}

Result<int32> SampleContentWriter::SavePackage(const SampleContentAsset& asset, StringView what,
                                               Result<void> built) noexcept {
    if (!built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(built.Error());
        }

        return Fail(*output_, *allocator_, command_, 1, "{}: {}: failed to build the {}",
                    ErrorCodeName(built.Error()), asset.path, what);
    }

    AssetDiagnostic diagnostic;
    auto saved = session_->service->Packages().Save(asset.id, session_->lock, EditorSaveOptions{},
                                                    &session_->warnings, &diagnostic);
    if (auto warned = FlushWarnings(); !warned) {
        return warned;
    }

    if (!saved) {
        return WriteFailure(*output_, *allocator_, command_, asset.path, session_->diagnostics,
                            diagnostic, saved.Error());
    }

    return Result<int32>::Success(0);
}

Result<int32> RunSampleContentCommand(const SampleContentCommand& command, void* context,
                                      Span<const StringView> args,
                                      CommandletOutput& output) noexcept {
    if (command.assets.IsEmpty()) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    for (const SampleContentAsset& item : command.assets) {
        if (item.write == nullptr) {
            return Result<int32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const AssetCommandContext& asset = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *asset.allocator;
    SampleContentArgs parsed;
    if (!ParseSampleContent(args, parsed)) {
        return Write(output, CommandletStream::Error, command.usage, 2);
    }

    if (parsed.help) {
        return Write(output, CommandletStream::Output, command.usage, 0);
    }

    if (command.scope == AssetSessionScope::EngineOnly && !parsed.project.IsEmpty()) {
        return Write(output, CommandletStream::Error, command.usage, 2);
    }

    EditSession session(asset);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, command.name, parsed.project, asset.engineDirectory,
                     parsed.wait, true, session, failure, command.scope)) {
        return failure;
    }

    SampleContentWriter writer(command.name, output, allocator, session);
    if (command.prepare != nullptr && !command.prepare(writer, failure)) {
        return failure;
    }

    SampleRunState state(command, allocator);
    if (!parsed.replace) {
        if (!CheckPathsFree(output, allocator, session, state, failure)) {
            return failure;
        }
    } else {
        // 참조하는 쪽부터(HUD → 그림) 옮긴다. 도중에 실패하면 옮긴 것을 되살린다.
        for (usize step = 0; step < command.assets.Size(); ++step) {
            if (!MoveToTrash(output, allocator, session, state, command.assets.Size() - 1 - step,
                             failure)) {
                return state.trashed.IsEmpty() ? Move(failure)
                                               : RollBack(output, allocator, session, state,
                                                          command.assets.Size(), Move(failure));
            }
        }
    }

    for (usize index = 0; index < command.assets.Size(); ++index) {
        auto written = command.assets[index].write(writer, command.assets[index]);
        if (!written || written.Value() != 0) {
            return RollBack(output, allocator, session, state, index, Move(written));
        }

        state.written = index + 1;
    }

    // 다시 쓰기가 끝났으니 휴지통 원본을 지운다. 남으면 다음 --replace가 같은 이름 때문에
    // 실패하므로 경고 줄로 알린다(새 패키지는 이미 저장됐다).
    for (const TrashedPackage& trashed : state.trashed) {
        const platform::FileStatus removed = platform::PhysicalFileSystem().Delete(
            trashed.file.View().Data(), trashed.file.ByteCount());
        if (!removed) {
            if (auto line =
                    Fail(output, allocator, state.command.name, 0,
                         "warning: {}: the replaced package stays at {} (file code {}, native {})",
                         state.command.assets[trashed.asset].path, trashed.file.View(),
                         static_cast<uint32>(removed.code), removed.nativeError);
                !line) {
                return line;
            }
        }
    }

    StringBuilder<LineBytes> line(allocator);
    for (const SampleContentAsset& item : command.assets) {
        if (auto formatted = line.TryAppendFormat("{} {}\n", item.path, item.id); !formatted) {
            return Result<int32>::Failure(formatted.Error());
        }
    }

    if (auto lineWritten = Write(output, CommandletStream::Output, line.View(), 0); !lineWritten) {
        return lineWritten;
    }

    return FlushCache(output, allocator, state.command.name, session);
}

} // namespace rocks::commandlet_host
