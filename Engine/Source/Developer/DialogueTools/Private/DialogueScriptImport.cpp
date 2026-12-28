#include "DialogueScript.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ImportRecord.h>
#include <AudioTools/SoundClipImporter.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <DialogueTools/DialogueScriptCommandlets.h>
#include <Platform/File.h>
#include <ReflectionText/TextAssignments.h>

// dialogue-script-import 구현이다(Docs/Design/AudioSystem 3.59.5절).
namespace rocks::commandlet_host {

namespace {

using namespace rocks::dialogue_script;

constexpr StringView ScriptImportUsage =
    "usage: dialogue-script-import --culture=<tag> --audio=<folder> [--under=<logical folder>]\n"
    "                              [--clip-folder=<logical folder>] [--project=<dir>]\n"
    "                              [--wait=<seconds>]\n"
    "  Import the recorded files of the folder. A file belongs to the dialogue whose code\n"
    "  ends its name (the 'recording' column of dialogue-script-export). The source\n"
    "  culture (en) makes a sound clip in --clip-folder (default /Game/ImportedDialogue)\n"
    "  and links it to the dialogue line; other cultures make the localized variant of\n"
    "  the linked clip (/Game/Localized/<culture>/...). Unchanged files are skipped.\n"
    "  Exit code 1 when a recording fails.\n";

constexpr StringView DefaultClipFolder = "/Game/ImportedDialogue";
constexpr usize HashBufferBytes = 64 * 1024;

// 폴더의 녹음 파일 하나다.
struct RecordingFile {
    explicit RecordingFile(Allocator& allocator) noexcept : path(allocator), code(allocator) {
    }

    String path;
    // 이름 끝의 코드다(소문자 — 없으면 빈 값).
    String code;
    // 같은 코드의 파일이 또 있다(어느 것인지 알 수 없어 들이지 않는다).
    bool ambiguous = false;
    // 어느 단위의 코드와 맞았는지다.
    bool matched = false;
    bool hashed = false;
    ContentHash hash{};
};

// 언어별 판 하나를 들일 일이다.
struct VariantPlan {
    AssetId clip{};
    usize recording = 0;
    usize unit = 0;
    // 다른 녹음도 이 clip에 맞는다.
    bool conflicted = false;
};

class ScriptImportRun {
public:
    ScriptImportRun(CommandletOutput& output, EditSession& session, const ScriptCulture& culture,
                    const ScriptTexts& texts, StringView clipFolder) noexcept
        : output_(output), session_(session), allocator_(*session.context->allocator),
          culture_(culture), texts_(texts), clipFolder_(clipFolder), script_(allocator_),
          files_(allocator_), recordings_(allocator_) {
    }

    Result<int32> Run(StringView under, StringView folder) noexcept {
        auto listed = ListRecordings(folder);
        if (!listed) {
            return Result<int32>::Failure(listed.Error());
        }

        if (!listed.Value()) {
            return Result<int32>::Success(1);
        }

        auto gathered =
            GatherScript(output_, session_, DialogueScriptImportName, under, texts_, script_);
        if (!gathered) {
            return Result<int32>::Failure(gathered.Error());
        }

        if (!gathered.Value()) {
            return Result<int32>::Success(1);
        }

        failed_ = script_.failed;
        auto done = MatchRecordings();
        if (done) {
            done = culture_.source ? ImportSourceClips() : ImportVariants();
        }

        if (!done) {
            return Result<int32>::Failure(done.Error());
        }

        if (auto warned =
                WriteWarnings(output_, allocator_, DialogueScriptImportName, session_.warnings);
            !warned) {
            return warned;
        }

        StringBuilder<LineBytes> summary(allocator_);
        auto formatted = summary.TryAppendFormat(
            "{}: {}: {} imported, {} updated, {} unchanged, {} without a recording, "
            "{} not translated, {} failed\n",
            DialogueScriptImportName, culture_.tag.View(), imported_, updated_, unchanged_,
            missing_, untranslated_, failed_);
        if (!formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        const int32 code = failed_ == 0 ? 0 : 1;
        if (auto written = Write(output_, CommandletStream::Output, summary.View(), code);
            !written) {
            return written;
        }

        auto flushed = FlushCache(output_, allocator_, DialogueScriptImportName, session_);
        if (!flushed) {
            return flushed;
        }

        return Result<int32>::Success(code);
    }

private:
    // folder 바로 아래의 녹음 파일(SoundClip 임포터의 확장자 — 대소문자 무시)을 모으고 같은 코드의
    // 파일을 가려 둔다. files_는 (코드, 경로) 순이다. 폴더가 없으면 진단을 내고 거짓이다.
    Result<bool> ListRecordings(StringView folder) noexcept {
        Array<String> paths(allocator_);
        bool exists = false;
        auto listed =
            ListDirectoryFiles(platform::PhysicalFileSystem(), folder, StringView(), paths, exists);
        if (!listed || !exists) {
            if (!listed && listed.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(listed.Error());
            }

            auto written =
                Fail(output_, allocator_, DialogueScriptImportName, 1,
                     "{}: {}: cannot read the recording folder",
                     ErrorCodeName(listed ? ErrorCode::NotFound : listed.Error()), folder);
            return written ? Result<bool>::Success(false) : Result<bool>::Failure(written.Error());
        }

        const SoundClipImporter importer;
        for (String& path : paths) {
            auto extension = Path::Extension(path.View());
            auto name = Path::BaseFileName(path.View());
            if (!extension || !name) {
                continue;
            }

            bool sound = false;
            for (const StringView known : importer.Info().extensions) {
                sound = sound || EqualsIgnoringAsciiCase(extension.Value(), known);
            }

            if (!sound) {
                continue;
            }

            RecordingFile file(allocator_);
            for (const char letter : RecordingCodeOf(name.Value())) {
                const char lower =
                    letter >= 'A' && letter <= 'F' ? static_cast<char>(letter - 'A' + 'a') : letter;
                if (auto added = file.code.TryAppend(StringView(&lower, 1)); !added) {
                    return Result<bool>::Failure(added.Error());
                }
            }

            file.path = Move(path);
            if (auto added = files_.TryPushBack(Move(file)); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }

        algo::Sort(files_.View(), [](const RecordingFile& left,
                                     const RecordingFile& right) noexcept {
            const int order = StringView::CompareBytes(left.code.View(), right.code.View());
            return order != 0 ? order < 0
                              : StringView::CompareBytes(left.path.View(), right.path.View()) < 0;
        });
        for (usize index = 1; index < files_.Size(); ++index) {
            if (!files_[index].code.IsEmpty() &&
                files_[index].code.View() == files_[index - 1].code.View()) {
                files_[index].ambiguous = true;
                files_[index - 1].ambiguous = true;
            }
        }

        return Result<bool>::Success(true);
    }

    // code의 첫 파일 색인이다(없으면 IndexNone).
    usize FileOf(StringView code) const noexcept {
        const usize at = algo::LowerBound(
            files_.View(), code, [](const RecordingFile& file, StringView wanted) noexcept {
                return StringView::CompareBytes(file.code.View(), wanted) < 0;
            });
        return at < files_.Size() && files_[at].code.View() == code ? at : IndexNone;
    }

    // 단위마다 쓸 녹음 파일을 정한다: 자기 코드의 파일, 없으면 지금 합쳐지는 단위들의 파일 가운데
    // 첫 것이다. 코드가 같은 파일이 둘이면 그 단위는 실패다. 어느 단위와도 맞지 않는 파일은
    // 경고한다.
    Result<void> MatchRecordings() noexcept {
        if (auto sized = recordings_.TryResize(script_.units.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < script_.units.Size(); ++index) {
            const ScriptUnit& unit = script_.units[index];
            const usize own = FileOf(unit.code.View());
            recordings_[index] = own;
            for (usize at = own; at < files_.Size() && files_[at].code.View() == unit.code.View();
                 ++at) {
                files_[at].matched = true;
            }

            untranslated_ += unit.translated ? 0 : 1;
        }

        if (auto shared = ShareRecordings(); !shared) {
            return shared;
        }

        for (const RecordingFile& file : files_) {
            if (file.matched) {
                continue;
            }

            auto written = Fail(output_, allocator_, DialogueScriptImportName, 0,
                                "{}: warning: no dialogue uses this file", file.path);
            if (!written) {
                return Result<void>::Failure(written.Error());
            }
        }

        for (usize index = 0; index < script_.units.Size(); ++index) {
            const usize own = recordings_[index];
            if (own == IndexNone || !files_[own].ambiguous || !Usable(script_.units[index])) {
                continue;
            }

            recordings_[index] = IndexNone;
            ++ambiguous_;
            ++failed_;
            auto written = Fail(output_, allocator_, DialogueScriptImportName, 1,
                                "AlreadyExists: {}: {} has the same recording code",
                                files_[own].path, files_[own + 1].path);
            if (!written) {
                return Result<void>::Failure(written.Error());
            }
        }

        usize without = 0;
        for (usize index = 0; index < script_.units.Size(); ++index) {
            without += recordings_[index] == IndexNone && Usable(script_.units[index]) ? 1 : 0;
        }

        missing_ = without - ambiguous_;
        return Result<void>::Success();
    }

    // 자기 파일이 없는 단위에 같은 묶음(말하는 이와 글자가 같다)의 파일을 준다.
    Result<void> ShareRecordings() noexcept {
        ScriptGroups groups(allocator_);
        if (auto grouped = GroupUnits(script_, groups); !grouped) {
            return grouped;
        }

        for (const ScriptGroup& group : groups.groups) {
            usize shared = IndexNone;
            for (usize at = 0; at < group.count && shared == IndexNone; ++at) {
                const usize own = recordings_[groups.units[group.first + at]];
                shared = own != IndexNone && !files_[own].ambiguous ? own : IndexNone;
            }

            for (usize at = 0; at < group.count; ++at) {
                usize& own = recordings_[groups.units[group.first + at]];
                own = own == IndexNone ? shared : own;
            }
        }

        return Result<void>::Success();
    }

    // 이 언어로 들일 수 있는 단위인지다.
    static bool Usable(const ScriptUnit& unit) noexcept {
        return unit.translated && !unit.conflicted;
    }

    // 실패 하나를 알리고 센다. 오류: 할당·출력 실패.
    Result<void> Refuse(StringView target, const reflection_text::TextDiagnostics& diagnostics,
                        const AssetDiagnostic& failure, ErrorCode error) noexcept {
        ++failed_;
        auto written = WriteFailure(output_, allocator_, DialogueScriptImportName, target,
                                    diagnostics, failure, error);
        return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
    }

    // 실패 하나를 까닭과 함께 알리고 센다.
    Result<void> RefuseBecause(ErrorCode error, StringView target, StringView reason) noexcept {
        ++failed_;
        auto written = Fail(output_, allocator_, DialogueScriptImportName, 1, "{}: {}: {}",
                            ErrorCodeName(error), target, reason);
        return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
    }

    // --- 원문 언어 ---

    // 단위마다 clip을 갱신하거나 만들고 문맥에 잇는다.
    Result<void> ImportSourceClips() noexcept {
        for (usize index = 0; index < script_.units.Size(); ++index) {
            const ScriptUnit& unit = script_.units[index];
            if (!Usable(unit) || recordings_[index] == IndexNone) {
                continue;
            }

            RecordingFile& file = files_[recordings_[index]];
            auto target = SourceClipPath(unit);
            if (!target) {
                if (target.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(target.Error());
                }

                auto refused = RefuseBecause(target.Error(), script_.lines[unit.line].path.View(),
                                             "the clip path is not valid");
                if (!refused) {
                    return refused;
                }

                continue;
            }

            auto ready = ImportClip(target.Value(), FirstClip(unit), file);
            if (!ready) {
                return Result<void>::Failure(ready.Error());
            }

            if (!ready.Value()) {
                continue;
            }

            if (auto linked = LinkContexts(unit, target.Value()); !linked) {
                return linked;
            }
        }

        return Result<void>::Success();
    }

    // 단위의 문맥에 걸린 첫 clip이다(없으면 null).
    static AssetId FirstClip(const ScriptUnit& unit) noexcept {
        for (const ScriptContext& context : unit.contexts) {
            if (!context.clip.IsNull()) {
                return context.clip;
            }
        }

        return {};
    }

    // 단위의 clip 경로다: 걸린 clip 가운데 이름이 이 단위의 코드로 끝나는 것(옮긴 자리 그대로),
    // 없으면 `<clip 폴더>/<녹음 이름>`이다. 오류: 경로 규칙 위반 InvalidArgument, 할당 실패.
    Result<LogicalPath> SourceClipPath(const ScriptUnit& unit) noexcept {
        for (const ScriptContext& context : unit.contexts) {
            if (context.clip.IsNull()) {
                continue;
            }

            auto entry = session_.service->Index().FindById(context.clip);
            if (!entry) {
                continue;
            }

            auto path = ParseLogicalPath(allocator_, entry.Value()->path.View());
            if (!path) {
                return path;
            }

            if (EqualsIgnoringAsciiCase(RecordingCodeOf(path.Value().Name()), unit.code.View())) {
                return path;
            }
        }

        String text(allocator_);
        auto built = text.TryAssign(clipFolder_);
        if (built) {
            built = text.TryAppend("/");
        }

        if (built) {
            built = AppendRecordingName(script_, unit, text);
        }

        return built ? ParseLogicalPath(allocator_, text.View())
                     : Result<LogicalPath>::Failure(built.Error());
    }

    // 단위의 문맥 가운데 clip이 아닌 것을 가리키는 문맥을 모두 clip으로 바꾸고 줄을 저장한다.
    Result<void> LinkContexts(const ScriptUnit& unit, const LogicalPath& clip) noexcept {
        auto entry = session_.service->Index().FindByPath(clip);
        if (!entry) {
            return RefuseBecause(entry.Error(), clip.Text(), "the imported clip is not found");
        }

        const AssetId id = entry.Value()->id;
        Array<String> texts(allocator_);
        for (const ScriptContext& context : unit.contexts) {
            if (context.clip == id) {
                continue;
            }

            auto text = TryFormat(allocator_, "contexts[{}].clip={}", context.index, clip.Text());
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            if (auto added = texts.TryPushBack(Move(text.Value())); !added) {
                return added;
            }
        }

        if (texts.IsEmpty()) {
            return Result<void>::Success();
        }

        const StringView line = script_.lines[unit.line].path.View();
        Array<reflection_text::TextAssignment> assignments(allocator_);
        for (usize index = 0; index < texts.Size(); ++index) {
            reflection_text::TextAssignment assignment;
            if (!reflection_text::MakeTextAssignment(texts[index].View(),
                                                     static_cast<uint32>(index), assignment)) {
                return RefuseBecause(ErrorCode::InvalidArgument, line, "cannot link the clip");
            }

            if (auto added = assignments.TryPushBack(assignment); !added) {
                return added;
            }
        }

        reflection_text::TextDiagnostics diagnostics(allocator_);
        AssetDiagnostic failure;
        auto set = session_.service->Set(session_.lock, line, assignments.View(), false,
                                         diagnostics, &session_.warnings, &failure);
        if (!set) {
            if (auto refused = Refuse(line, diagnostics, failure, set.Error()); !refused) {
                return refused;
            }
        }

        return ClosePackages(session_);
    }

    // --- 다른 언어 ---

    // 문맥에 걸린 clip마다 이 언어의 판을 갱신하거나 만든다. 한 clip에 서로 다른 녹음이 맞으면
    // 어느 것도 들이지 않는다.
    Result<void> ImportVariants() noexcept {
        Array<VariantPlan> plans(allocator_);
        for (usize index = 0; index < script_.units.Size(); ++index) {
            const ScriptUnit& unit = script_.units[index];
            if (!Usable(unit) || recordings_[index] == IndexNone) {
                continue;
            }

            if (FirstClip(unit).IsNull()) {
                auto refused =
                    RefuseBecause(ErrorCode::NotFound, script_.lines[unit.line].path.View(),
                                  "the dialogue has no clip; import the source culture first");
                if (!refused) {
                    return refused;
                }

                continue;
            }

            for (const ScriptContext& context : unit.contexts) {
                if (context.clip.IsNull()) {
                    continue;
                }

                VariantPlan plan;
                plan.clip = context.clip;
                plan.recording = recordings_[index];
                plan.unit = index;
                if (auto added = plans.TryPushBack(plan); !added) {
                    return added;
                }
            }
        }

        algo::Sort(plans.View(), [](const VariantPlan& left, const VariantPlan& right) noexcept {
            if (!(left.clip == right.clip)) {
                return GuidLess(left.clip.value, right.clip.value);
            }

            return left.recording != right.recording ? left.recording < right.recording
                                                     : left.unit < right.unit;
        });
        // 같은 clip은 이어져 있다. 첫 계획이 그 clip을 대표한다.
        for (usize first = 0; first < plans.Size();) {
            usize end = first + 1;
            while (end < plans.Size() && plans[end].clip == plans[first].clip) {
                plans[first].conflicted =
                    plans[first].conflicted || plans[end].recording != plans[first].recording;
                ++end;
            }

            if (auto done = ImportVariant(plans[first], plans[end - 1]); !done) {
                return done;
            }

            first = end;
        }

        return Result<void>::Success();
    }

    Result<void> ImportVariant(const VariantPlan& plan, const VariantPlan& last) noexcept {
        const StringView line = script_.lines[script_.units[plan.unit].line].path.View();
        auto entry = session_.service->Index().FindById(plan.clip);
        if (!entry) {
            return RefuseBecause(entry.Error(), line, "the linked clip is not found");
        }

        auto clip = ParseLogicalPath(allocator_, entry.Value()->path.View());
        if (!clip) {
            return Result<void>::Failure(clip.Error());
        }

        if (plan.conflicted) {
            ++failed_;
            auto written =
                Fail(output_, allocator_, DialogueScriptImportName, 1,
                     "AlreadyExists: {}: two recordings match this clip: {} and {}",
                     clip.Value().Text(), files_[plan.recording].path, files_[last.recording].path);
            return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
        }

        auto variant = LocalizedClipPath(session_.layout, allocator_, clip.Value(), culture_.tag);
        if (!variant) {
            return variant.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(variant.Error())
                       : RefuseBecause(variant.Error(), clip.Value().Text(),
                                       "the clip cannot have a localized variant");
        }

        auto ready = ImportClip(variant.Value(), plan.clip, files_[plan.recording]);
        return ready ? Result<void>::Success() : Result<void>::Failure(ready.Error());
    }

    // --- clip 하나 ---

    // target에 file을 들인다: 있으면 바뀐 때만 갱신하고, 없으면 base(null 가능)의 설정을 물려받아
    // 만든다. 거짓이면 실패를 알리고 셌다. 열었던 패키지는 모두 닫는다. 오류: 할당·출력·닫기 실패.
    Result<bool> ImportClip(const LogicalPath& target, AssetId base, RecordingFile& file) noexcept {
        auto existing = session_.service->Index().FindByPath(target);
        const usize before = failed_;
        auto done = existing ? UpdateClip(existing.Value()->id, target, file)
                             : CreateClip(target, base, file);
        if (done) {
            done = ClosePackages(session_);
        }

        return done ? Result<bool>::Success(failed_ == before)
                    : Result<bool>::Failure(done.Error());
    }

    // 파일 내용의 해시를 file에 둔다(한 번만 읽는다). 오류: 파일 읽기·할당 실패.
    Result<void> HashRecording(RecordingFile& file) noexcept {
        if (file.hashed) {
            return Result<void>::Success();
        }

        Array<uint8> buffer(allocator_);
        if (auto sized = buffer.TryResize(HashBufferBytes); !sized) {
            return sized;
        }

        platform::File opened;
        if (auto status =
                opened.Open(platform::PhysicalFileSystem(), file.path.View().Data(),
                            file.path.View().ByteCount(), platform::FileOpenMode::ReadExisting);
            !status) {
            return Result<void>::Failure(FileErrorCode(status));
        }

        uint64 bytes = 0;
        if (auto hashed = HashFileContent(opened, buffer.View(), file.hash, bytes); !hashed) {
            return hashed;
        }

        file.hashed = true;
        return Result<void>::Success();
    }

    Result<void> UpdateClip(AssetId id, const LogicalPath& target, RecordingFile& file) noexcept {
        const reflection_text::TextDiagnostics none(allocator_);
        AssetDiagnostic failure;
        EditorPackageSet& set = session_.service->Packages();
        if (auto package = set.Open(id, &session_.warnings, &failure); !package) {
            return Refuse(target.Text(), none, failure, package.Error());
        }

        const EditorPackageInfo* info = set.Find(id);
        if (info == nullptr || info->importRecord.IsEmpty()) {
            return RefuseBecause(ErrorCode::AlreadyExists, target.Text(),
                                 "the clip was not imported, so it is not overwritten");
        }

        auto record = ReadImportRecord(allocator_, id, info->importRecord.View());
        if (!record) {
            return Refuse(target.Text(), none, failure, record.Error());
        }

        if (!record.Value().OwnedBy(id) || record.Value().sources.Size() != 1) {
            return RefuseBecause(ErrorCode::AlreadyExists, target.Text(),
                                 "the clip was not imported from one sound file, so it is not "
                                 "overwritten");
        }

        if (auto hashed = HashRecording(file); !hashed) {
            return hashed.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(hashed.Error())
                       : RefuseBecause(hashed.Error(), file.path.View(), "cannot read the file");
        }

        if (record.Value().sources[0].hash == file.hash) {
            ++unchanged_;
            return Result<void>::Success();
        }

        // 재임포트는 대상이 닫혀 있어야 한다.
        if (auto closed = ClosePackages(session_); !closed) {
            return closed;
        }

        auto replaced = Reimport(target, file);
        if (!replaced) {
            return Result<void>::Failure(replaced.Error());
        }

        updated_ += replaced.Value() ? 1 : 0;
        return Result<void>::Success();
    }

    // target의 원본을 file로 바꿔 다시 들인다. 거짓이면 실패를 알리고 셌다.
    Result<bool> Reimport(const LogicalPath& target, const RecordingFile& file) noexcept {
        reflection_text::TextDiagnostics diagnostics(allocator_);
        AssetDiagnostic failure;
        AssetImportResult result(allocator_);
        const AssetImportSourceInput sources[] = {{StringView(), file.path.View()}};
        auto done = session_.service->Reimport(session_.lock, target.Text(),
                                               Span<const AssetImportSourceInput>(sources), {},
                                               diagnostics, result, &session_.warnings, &failure);
        if (done) {
            return Result<bool>::Success(true);
        }

        auto refused = Refuse(file.path.View(), diagnostics, failure, done.Error());
        return refused ? Result<bool>::Success(false) : Result<bool>::Failure(refused.Error());
    }

    Result<void> CreateClip(const LogicalPath& target, AssetId base,
                            const RecordingFile& file) noexcept {
        if (!base.IsNull()) {
            auto entry = session_.service->Index().FindById(base);
            if (entry && entry.Value()->importRecord.present &&
                entry.Value()->importRecord.owner == base) {
                return CopyClip(target, base, file);
            }
        }

        reflection_text::TextDiagnostics diagnostics(allocator_);
        AssetDiagnostic failure;
        AssetImportResult result(allocator_);
        const AssetImportSourceInput sources[] = {{DefaultImportSourceRole, file.path.View()}};
        auto done = session_.service->Import(
            session_.lock, target.Text(), Span<const AssetImportSourceInput>(sources),
            SoundClipImporterName, {}, diagnostics, result, &session_.warnings, &failure);
        if (!done) {
            return Refuse(file.path.View(), diagnostics, failure, done.Error());
        }

        ++imported_;
        return Result<void>::Success();
    }

    // base를 target으로 복제하고 녹음 파일로 다시 들인다(설정·임포트 옵션을 물려받는다). 다시
    // 들이지 못하면 복제본을 지운다(다른 언어의 음성이 남지 않게).
    Result<void> CopyClip(const LogicalPath& target, AssetId base,
                          const RecordingFile& file) noexcept {
        auto source = TryFormat(allocator_, "{}", base);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        const reflection_text::TextDiagnostics none(allocator_);
        AssetDiagnostic failure;
        AssetDuplicateResult copy(allocator_);
        auto copied =
            session_.service->Duplicate(session_.lock, source.Value().View(), target.Text(), copy,
                                        &session_.warnings, &failure);
        if (!copied) {
            return Refuse(target.Text(), none, failure, copied.Error());
        }

        if (auto closed = ClosePackages(session_); !closed) {
            return closed;
        }

        auto replaced = Reimport(target, file);
        if (!replaced) {
            return Result<void>::Failure(replaced.Error());
        }

        if (replaced.Value()) {
            ++imported_;
            return Result<void>::Success();
        }

        if (auto closed = ClosePackages(session_); !closed) {
            return closed;
        }

        AssetDeleteResult deleted(allocator_);
        AssetDiagnostic deleting;
        auto removed = session_.service->Delete(session_.lock, target.Text(), true, deleted,
                                                &session_.warnings, &deleting);
        // 이미 센 실패의 뒷정리라 다시 세지 않고 알리기만 한다.
        if (!removed) {
            auto written = WriteFailure(output_, allocator_, DialogueScriptImportName,
                                        target.Text(), none, deleting, removed.Error());
            return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
        }

        return Result<void>::Success();
    }

    CommandletOutput& output_;
    EditSession& session_;
    Allocator& allocator_;
    const ScriptCulture& culture_;
    const ScriptTexts& texts_;
    StringView clipFolder_;
    Script script_;
    Array<RecordingFile> files_;
    // Script::units마다 쓸 files_ 색인이다(없으면 IndexNone).
    Array<usize> recordings_;
    usize imported_ = 0;
    usize updated_ = 0;
    usize unchanged_ = 0;
    usize missing_ = 0;
    usize untranslated_ = 0;
    usize ambiguous_ = 0;
    usize failed_ = 0;
};

} // namespace

Result<int32> RunDialogueScriptImportCommand(void* context, Span<const StringView> args,
                                             CommandletOutput& output) noexcept {
    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    if (args.Size() == 1 && args[0] == "--help") {
        return Write(output, CommandletStream::Output, ScriptImportUsage, 0);
    }

    StringView cultureText;
    StringView folder;
    StringView under;
    StringView clipFolder;
    StringView project;
    StringView wait;
    const ScriptOption options[] = {
        {"--culture=", &cultureText},    {"--audio=", &folder},    {"--under=", &under},
        {"--clip-folder=", &clipFolder}, {"--project=", &project}, {"--wait=", &wait},
    };
    uint32 milliseconds = 0;
    if (!ParseScriptOptions(args, Span<const ScriptOption>(options)) || cultureText.IsEmpty() ||
        folder.IsEmpty() || (!wait.IsEmpty() && !ParseWaitMilliseconds(wait, milliseconds))) {
        return Write(output, CommandletStream::Error, ScriptImportUsage, 2);
    }

    ScriptCulture culture;
    StringView reason;
    if (!ParseScriptCulture(cultureText, culture, reason)) {
        return Fail(output, allocator, DialogueScriptImportName, 2, "{}: {}", cultureText, reason);
    }

    if (!culture.source && !clipFolder.IsEmpty()) {
        return Fail(output, allocator, DialogueScriptImportName, 2,
                    "--clip-folder is only for the source culture; other cultures import localized "
                    "variants of the linked clips");
    }

    // 폴더의 표기를 먼저 본다(단위마다 같은 오류를 내지 않는다). 마운트는 프로젝트를 연 뒤에 본다.
    const StringView wanted = clipFolder.IsEmpty() ? DefaultClipFolder : clipFolder;
    const auto refuseClipFolder = [&]() noexcept {
        return Fail(output, allocator, DialogueScriptImportName, 2,
                    "{}: --clip-folder must be a folder under /Game or a project plugin", wanted);
    };
    if (culture.source) {
        auto parsed = ParseLogicalPath(allocator, wanted);
        if (!parsed) {
            return parsed.Error() == ErrorCode::OutOfMemory ? Result<int32>::Failure(parsed.Error())
                                                            : refuseClipFolder();
        }
    }

    auto absolute = AbsoluteCommandPath(allocator, folder);
    if (!absolute) {
        return absolute.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(absolute.Error())
                   : Fail(output, allocator, DialogueScriptImportName, 1, "InvalidPath: {}: {}",
                          folder, ErrorCodeName(absolute.Error()));
    }

    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, DialogueScriptImportName, project, command.engineDirectory,
                     wait, true, session, failure)) {
        return failure;
    }

    String clips(allocator);
    if (culture.source) {
        auto parsed = session.layout.ParsePath(wanted);
        if (!parsed && parsed.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(parsed.Error());
        }

        if (!parsed || session.layout.IsEngineOwned(session.layout.MountOf(parsed.Value()))) {
            return refuseClipFolder();
        }

        if (auto assigned = clips.TryAssign(parsed.Value().Text()); !assigned) {
            return Result<int32>::Failure(assigned.Error());
        }
    }

    ScriptTexts texts(allocator);
    if (auto loaded = texts.Load(session.layout, culture); !loaded) {
        return loaded.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(loaded.Error())
                   : Fail(output, allocator, DialogueScriptImportName, 1,
                          "{}: {}: cannot read the translation files",
                          ErrorCodeName(loaded.Error()), culture.tag.View());
    }

    if (auto warned =
            WarnTranslationErrors(output, allocator, DialogueScriptImportName, culture, texts);
        !warned) {
        return Result<int32>::Failure(warned.Error());
    }

    ScriptImportRun run(output, session, culture, texts, clips.View());
    return run.Run(under, absolute.Value().View());
}

} // namespace rocks::commandlet_host
