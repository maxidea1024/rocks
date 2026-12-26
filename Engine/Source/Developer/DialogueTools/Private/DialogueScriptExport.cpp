#include "DialogueScript.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AudioAssets/DialogueVoice.generated.h>
#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <DialogueTools/DialogueScriptCommandlets.h>
#include <LocalizationTools/TextCsvCell.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>

// dialogue-script-export 구현이다(Docs/Design/AudioSystem 3.59.5절).
namespace rocks::commandlet_host {

namespace {

using namespace rocks::dialogue_script;

constexpr StringView ScriptExportUsage =
    "usage: dialogue-script-export --culture=<tag> --out=<file.csv> [--under=<logical folder>]\n"
    "                              [--project=<dir>] [--wait=<seconds>]\n"
    "  Write the recording script of one culture: one row for every speaker and spoken\n"
    "  text of the DialogueLine assets under the folder (default /Game). The 'recording'\n"
    "  column is the file name to record to; dialogue-script-import matches the files by\n"
    "  the code at the end of that name. Texts without an accepted translation are left\n"
    "  out and counted. Nothing is written when a line or a voice cannot be opened.\n";

constexpr StringView ScriptColumns[] = {
    "speaker",  "speakerGender", "speakerPlurality",
    "targets",  "targetGenders", "targetPluralities",
    "dialogue", "direction",     "recording",
    "recorded", "lines",         "keys",
};
constexpr StringView ScriptListSeparator = "; ";
constexpr StringView ScriptRecorded = "yes";
constexpr StringView ScriptNotRecorded = "no";
constexpr usize ScriptCellBytes = 512;
constexpr usize ScriptFileBytes = 16384;

// 목소리 하나다(열었다 닫은 에셋의 사본).
struct ScriptVoice {
    explicit ScriptVoice(Allocator& allocator) noexcept : path(allocator), name(allocator) {
    }

    AssetId id{};
    String path;
    String name;
    GrammaticalGender gender = GrammaticalGender::Neuter;
    GrammaticalNumber plurality = GrammaticalNumber::Singular;
};

// 대본 한 줄이다.
struct ScriptRow {
    explicit ScriptRow(Allocator& allocator) noexcept : recording(allocator) {
    }

    ScriptGroup group;
    // 말하는 이의 목소리 색인이다.
    usize speaker = 0;
    // 이름을 준 단위(묶음의 첫 단위)의 Script::units 색인이다.
    usize unit = 0;
    String recording;
};

StringView GenderName(GrammaticalGender gender) noexcept {
    switch (gender) {
    case GrammaticalGender::Neuter:
        return "Neuter";
    case GrammaticalGender::Masculine:
        return "Masculine";
    case GrammaticalGender::Feminine:
        return "Feminine";
    case GrammaticalGender::Mixed:
        return "Mixed";
    }

    return "Unknown";
}

StringView PluralityName(GrammaticalNumber plurality) noexcept {
    switch (plurality) {
    case GrammaticalNumber::Singular:
        return "Singular";
    case GrammaticalNumber::Plural:
        return "Plural";
    }

    return "Unknown";
}

// 겹치지 않는 값을 separator로 이어 쓰는 칸이다.
class ListCell {
public:
    ListCell(Allocator& allocator, StringView separator) noexcept
        : text_(allocator), seen_(allocator), separator_(separator) {
    }

    // value를 붙인다. 빈 값과, unique면 이미 붙인 값은 넘긴다. value는 이 칸보다 오래 살아야 한다.
    Result<void> Add(StringView value, bool unique) noexcept {
        if (value.IsEmpty()) {
            return Result<void>::Success();
        }

        if (unique) {
            for (const StringView before : seen_) {
                if (before == value) {
                    return Result<void>::Success();
                }
            }

            if (auto kept = seen_.TryPushBack(value); !kept) {
                return kept;
            }
        }

        if (!text_.IsEmpty()) {
            text_.Append(separator_);
        }

        text_.Append(value);
        return text_.Status();
    }

    StringView View() const noexcept {
        return text_.View();
    }

private:
    StringBuilder<ScriptCellBytes> text_;
    Array<StringView> seen_;
    StringView separator_;
};

class ScriptExportRun {
public:
    ScriptExportRun(CommandletOutput& output, EditSession& session, const ScriptCulture& culture,
                    const ScriptTexts& texts) noexcept
        : output_(output), session_(session), allocator_(*session.context->allocator),
          culture_(culture), texts_(texts), script_(allocator_), groups_(allocator_),
          voices_(allocator_), rows_(allocator_) {
    }

    Result<int32> Run(StringView under, StringView file) noexcept {
        auto gathered =
            GatherScript(output_, session_, DialogueScriptExportName, under, texts_, script_);
        if (!gathered) {
            return Result<int32>::Failure(gathered.Error());
        }

        if (!gathered.Value()) {
            return Result<int32>::Success(1);
        }

        usize failed = script_.failed;
        if (auto loaded = LoadVoices(failed); !loaded) {
            return Result<int32>::Failure(loaded.Error());
        }

        if (auto warned =
                WriteWarnings(output_, allocator_, DialogueScriptExportName, session_.warnings);
            !warned) {
            return warned;
        }

        if (failed != 0) {
            return Fail(output_, allocator_, DialogueScriptExportName, 1,
                        "{}: {} dialogue lines or voices failed; nothing was written",
                        culture_.tag.View(), failed);
        }

        usize recorded = 0;
        StringBuilder<ScriptFileBytes> text(allocator_);
        auto built = BuildRows();
        if (built) {
            built = WriteRows(text, recorded);
        }

        if (!built) {
            return Result<int32>::Failure(built.Error());
        }

        auto directory = Path::Directory(file);
        auto name = Path::FileName(file);
        if (!directory || !name || name.Value().IsEmpty()) {
            return Fail(output_, allocator_, DialogueScriptExportName, 1,
                        "InvalidPath: {}: not a file path", file);
        }

        const StringView content = text.View();
        auto written = WriteFileAtomically(
            platform::PhysicalFileSystem(), allocator_, directory.Value(), name.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(content.Data()), content.ByteCount()));
        if (!written) {
            return written.Error() == ErrorCode::OutOfMemory
                       ? Result<int32>::Failure(written.Error())
                       : Fail(output_, allocator_, DialogueScriptExportName, 1,
                              "{}: {}: cannot write the script", ErrorCodeName(written.Error()),
                              file);
        }

        usize untranslated = 0;
        for (const ScriptUnit& unit : script_.units) {
            untranslated += unit.translated ? 0 : 1;
        }

        StringBuilder<LineBytes> summary(allocator_);
        auto formatted = summary.TryAppendFormat(
            "{}: {}: {} recordings, {} recorded, {} not translated, {} incomplete\n",
            DialogueScriptExportName, culture_.tag.View(), rows_.Size(), recorded, untranslated,
            script_.incomplete);
        if (!formatted) {
            return Result<int32>::Failure(formatted.Error());
        }

        return Write(output_, CommandletStream::Output, summary.View(), 0);
    }

private:
    // 대본에 나오는 목소리를 하나씩 열어 이름·성·수를 읽는다. 열지 못한 것마다 진단을 내고 failed를
    // 올린다. voices_는 id 순이다.
    Result<void> LoadVoices(usize& failed) noexcept {
        Array<AssetId> ids(allocator_);
        for (const ScriptUnit& unit : script_.units) {
            if (!unit.translated) {
                continue;
            }

            auto added = ids.TryPushBack(unit.speaker);
            if (added) {
                added = ids.TryAppend(unit.targets);
            }

            if (!added) {
                return added;
            }
        }

        algo::Sort(ids.View(), [](const AssetId& left, const AssetId& right) noexcept {
            return GuidLess(left.value, right.value);
        });
        for (usize index = 0; index < ids.Size(); ++index) {
            if (index != 0 && ids[index] == ids[index - 1]) {
                continue;
            }

            ScriptVoice voice(allocator_);
            voice.id = ids[index];
            AssetDiagnostic diagnostic;
            if (auto read = ReadVoice(voice, diagnostic); !read) {
                ++failed;
                auto target = TryFormat(allocator_, "{}", voice.id);
                if (!target) {
                    return Result<void>::Failure(target.Error());
                }

                auto written =
                    WriteFailure(output_, allocator_, DialogueScriptExportName,
                                 voice.path.IsEmpty() ? target.Value().View() : voice.path.View(),
                                 session_.diagnostics, diagnostic, read.Error());
                if (!written) {
                    return Result<void>::Failure(written.Error());
                }
            }

            if (auto closed = ClosePackages(session_); !closed) {
                return closed;
            }

            if (auto added = voices_.TryPushBack(Move(voice)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadVoice(ScriptVoice& voice, AssetDiagnostic& diagnostic) noexcept {
        auto entry = session_.service->Index().FindById(voice.id);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        auto path = ParseLogicalPath(allocator_, entry.Value()->path.View());
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        if (auto named = voice.path.TryAssign(path.Value().Text()); !named) {
            return named;
        }

        if (auto named = voice.name.TryAssign(path.Value().Name()); !named) {
            return named;
        }

        EditorPackageSet& set = session_.service->Packages();
        auto package = set.Open(voice.id, &session_.warnings, &diagnostic);
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        ObjectRegistry& objects = set.Registry();
        const ObjectAccessContext access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto asset = objects.FindChild(access, package.Value(), StringView());
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        auto borrowed = objects.Resolve<DialogueVoice>(access, asset.Value());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        voice.gender = value.Value()->gender;
        voice.plurality = value.Value()->plurality;
        return Result<void>::Success();
    }

    // id 목소리의 색인이다(LoadVoices가 모두 넣었다).
    usize VoiceOf(AssetId id) const noexcept {
        return algo::LowerBound(voices_.View(), id,
                                [](const ScriptVoice& voice, const AssetId& wanted) noexcept {
                                    return GuidLess(voice.id.value, wanted.value);
                                });
    }

    Result<void> BuildRows() noexcept {
        if (auto grouped = GroupUnits(script_, groups_); !grouped) {
            return grouped;
        }

        for (const ScriptGroup& group : groups_.groups) {
            ScriptRow row(allocator_);
            row.group = group;
            row.unit = groups_.units[group.first];
            row.speaker = VoiceOf(script_.units[row.unit].speaker);
            if (auto named = AppendRecordingName(script_, script_.units[row.unit], row.recording);
                !named) {
                return named;
            }

            if (auto added = rows_.TryPushBack(Move(row)); !added) {
                return added;
            }
        }

        algo::Sort(rows_.View(), [this](const ScriptRow& left, const ScriptRow& right) noexcept {
            const ScriptVoice& a = voices_[left.speaker];
            const ScriptVoice& b = voices_[right.speaker];
            const int orders[] = {
                StringView::CompareBytes(a.name.View(), b.name.View()),
                StringView::CompareBytes(a.path.View(), b.path.View()),
                StringView::CompareBytes(script_.units[left.unit].text.View(),
                                         script_.units[right.unit].text.View()),
                StringView::CompareBytes(left.recording.View(), right.recording.View()),
            };
            for (const int order : orders) {
                if (order != 0) {
                    return order < 0;
                }
            }

            return false;
        });
        return Result<void>::Success();
    }

    Result<void> WriteRows(StringBuilderBase& out, usize& recorded) noexcept {
        out.Append(TextCsvBom);
        WriteCells(out, Span<const StringView>(ScriptColumns));
        for (const ScriptRow& row : rows_) {
            if (auto written = WriteRow(out, row, recorded); !written) {
                return written;
            }
        }

        return out.Status();
    }

    static void WriteCells(StringBuilderBase& out, Span<const StringView> cells) noexcept {
        for (usize index = 0; index < cells.Size(); ++index) {
            if (index != 0) {
                out.Append(TextCsvSeparator);
            }

            AppendTextCsvCell(out, cells[index]);
        }

        out.Append(TextCsvRowEnd);
    }

    Result<void> WriteRow(StringBuilderBase& out, const ScriptRow& row, usize& recorded) noexcept {
        ListCell targets(allocator_, ScriptListSeparator);
        ListCell genders(allocator_, ScriptListSeparator);
        ListCell pluralities(allocator_, ScriptListSeparator);
        ListCell directions(allocator_, TextCsvLineBreak);
        ListCell lines(allocator_, ScriptListSeparator);
        ListCell keys(allocator_, ScriptListSeparator);
        Array<AssetId> heard(allocator_);
        bool hasClip = false;
        for (usize at = 0; at < row.group.count; ++at) {
            const ScriptUnit& unit = script_.units[groups_.units[row.group.first + at]];
            const ScriptLine& line = script_.lines[unit.line];
            const Result<void> added[] = {
                directions.Add(line.direction.View(), true),
                lines.Add(line.path.View(), true),
                keys.Add(unit.key.View(), true),
            };
            for (const Result<void>& one : added) {
                if (!one) {
                    return Result<void>::Failure(one.Error());
                }
            }

            for (const AssetId target : unit.targets) {
                bool known = false;
                for (const AssetId before : heard) {
                    known = known || before == target;
                }

                if (known) {
                    continue;
                }

                // 이름이 같은 다른 목소리도 이름·성·수 세 칸의 자리가 맞게 모두 쓴다.
                const ScriptVoice& voice = voices_[VoiceOf(target)];
                const Result<void> described[] = {
                    heard.TryPushBack(target),
                    targets.Add(voice.name.View(), false),
                    genders.Add(GenderName(voice.gender), false),
                    pluralities.Add(PluralityName(voice.plurality), false),
                };
                for (const Result<void>& one : described) {
                    if (!one) {
                        return Result<void>::Failure(one.Error());
                    }
                }
            }

            auto found = HasRecordedClip(unit);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            hasClip = hasClip || found.Value();
        }

        recorded += hasClip ? 1 : 0;
        const ScriptVoice& speaker = voices_[row.speaker];
        const StringView cells[] = {
            speaker.name.View(),
            GenderName(speaker.gender),
            PluralityName(speaker.plurality),
            targets.View(),
            genders.View(),
            pluralities.View(),
            script_.units[row.unit].text.View(),
            directions.View(),
            row.recording.View(),
            hasClip ? ScriptRecorded : ScriptNotRecorded,
            lines.View(),
            keys.View(),
        };
        static_assert(sizeof(cells) / sizeof(cells[0]) ==
                      sizeof(ScriptColumns) / sizeof(ScriptColumns[0]));
        WriteCells(out, Span<const StringView>(cells));
        return Result<void>::Success();
    }

    // 문맥 하나라도 이 언어의 녹음이 있는지다. 원문 언어는 걸린 clip의 이름이 이 단위의 코드로
    // 끝나야 한다(들이기가 만든 clip이다 — 임시 음성은 녹음으로 보지 않는다). 다른 언어는 걸린
    // clip의 언어별 판이다.
    Result<bool> HasRecordedClip(const ScriptUnit& unit) noexcept {
        const AssetIndex& index = session_.service->Index();
        for (const ScriptContext& context : unit.contexts) {
            if (context.clip.IsNull()) {
                continue;
            }

            auto entry = index.FindById(context.clip);
            if (!entry) {
                continue;
            }

            auto clip = ParseLogicalPath(allocator_, entry.Value()->path.View());
            if (!clip) {
                return Result<bool>::Failure(clip.Error());
            }

            if (culture_.source) {
                if (EqualsIgnoringAsciiCase(RecordingCodeOf(clip.Value().Name()),
                                            unit.code.View())) {
                    return Result<bool>::Success(true);
                }

                continue;
            }

            auto variant =
                LocalizedClipPath(session_.layout, allocator_, clip.Value(), culture_.tag);
            if (!variant) {
                if (variant.Error() == ErrorCode::OutOfMemory) {
                    return Result<bool>::Failure(variant.Error());
                }

                // 언어별 판을 둘 수 없는 자리의 clip이다(엔진 콘텐츠 등).
                continue;
            }

            if (index.FindByPath(variant.Value())) {
                return Result<bool>::Success(true);
            }
        }

        return Result<bool>::Success(false);
    }

    CommandletOutput& output_;
    EditSession& session_;
    Allocator& allocator_;
    const ScriptCulture& culture_;
    const ScriptTexts& texts_;
    Script script_;
    ScriptGroups groups_;
    Array<ScriptVoice> voices_;
    Array<ScriptRow> rows_;
};

} // namespace

Result<int32> RunDialogueScriptExportCommand(void* context, Span<const StringView> args,
                                             CommandletOutput& output) noexcept {
    const AssetCommandContext& command = *static_cast<const AssetCommandContext*>(context);
    Allocator& allocator = *command.allocator;
    if (args.Size() == 1 && args[0] == "--help") {
        return Write(output, CommandletStream::Output, ScriptExportUsage, 0);
    }

    StringView cultureText;
    StringView out;
    StringView under;
    StringView project;
    StringView wait;
    const ScriptOption options[] = {
        {"--culture=", &cultureText}, {"--out=", &out},   {"--under=", &under},
        {"--project=", &project},     {"--wait=", &wait},
    };
    uint32 milliseconds = 0;
    if (!ParseScriptOptions(args, Span<const ScriptOption>(options)) || cultureText.IsEmpty() ||
        out.IsEmpty() || (!wait.IsEmpty() && !ParseWaitMilliseconds(wait, milliseconds))) {
        return Write(output, CommandletStream::Error, ScriptExportUsage, 2);
    }

    ScriptCulture culture;
    StringView reason;
    if (!ParseScriptCulture(cultureText, culture, reason)) {
        return Fail(output, allocator, DialogueScriptExportName, 2, "{}: {}", cultureText, reason);
    }

    auto file = AbsoluteCommandPath(allocator, out);
    if (!file) {
        return file.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(file.Error())
                   : Fail(output, allocator, DialogueScriptExportName, 1, "InvalidPath: {}: {}",
                          out, ErrorCodeName(file.Error()));
    }

    EditSession session(command);
    Result<int32> failure = Result<int32>::Success(1);
    if (!OpenSession(output, allocator, DialogueScriptExportName, project, command.engineDirectory,
                     wait, false, session, failure)) {
        return failure;
    }

    ScriptTexts texts(allocator);
    if (auto loaded = texts.Load(session.layout, culture); !loaded) {
        return loaded.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(loaded.Error())
                   : Fail(output, allocator, DialogueScriptExportName, 1,
                          "{}: {}: cannot read the translation files",
                          ErrorCodeName(loaded.Error()), culture.tag.View());
    }

    if (auto warned =
            WarnTranslationErrors(output, allocator, DialogueScriptExportName, culture, texts);
        !warned) {
        return Result<int32>::Failure(warned.Error());
    }

    ScriptExportRun run(output, session, culture, texts);
    return run.Run(under, file.Value().View());
}

} // namespace rocks::commandlet_host
