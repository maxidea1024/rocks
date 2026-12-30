#include "DialogueScript.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LocalizedAssetPath.h>
#include <AssetRuntime/LocalizedAssetCulture.h>
#include <AudioAssets/DialogueContextMapping.generated.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <Base/Compiler.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogFiles.h>

// 녹음 대본 명령의 공용 부분 구현이다(Docs/Design/AudioSystem 3.59.5절).
namespace rocks::dialogue_script {

namespace {

constexpr StringView DialogueLineTypeName = "DialogueLine";
constexpr StringView LocalizationFolderName = "Localization";
constexpr StringView LocalizedFolderName = "Localized";
constexpr char RecordingCodeSeparator = '_';
constexpr StringView RecordingCodeDigits = "0123456789abcdef";
constexpr usize ClipPathBytes = 256;

// 코드 해시 입력의 글자 종류다(id와 원문이 우연히 같은 byte여도 다른 코드가 되게).
constexpr uint8 CodeFromTextId = 1;
constexpr uint8 CodeFromSource = 2;

void HashGuid(ContentHasher& hasher, const Guid& value) noexcept {
    uint8 bytes[sizeof(uint64) * 2] = {};
    for (usize index = 0; index < sizeof(uint64); ++index) {
        bytes[index] = static_cast<uint8>(value.high >> (index * 8));
        bytes[sizeof(uint64) + index] = static_cast<uint8>(value.low >> (index * 8));
    }

    hasher.Update(Span<const uint8>(bytes, sizeof(bytes)));
}

// 단위의 코드를 out에 둔다(번역·원문·줄 이름을 바꿔도 같다). 오류: 할당 실패.
Result<void> MakeRecordingCode(AssetId line, AssetId speaker, const TextPersistentView& text,
                               String& out) noexcept {
    ContentHasher hasher;
    HashGuid(hasher, line.value);
    HashGuid(hasher, speaker.value);
    const bool identified = !(text.id == TextId{});
    const uint8 kind = identified ? CodeFromTextId : CodeFromSource;
    hasher.Update(Span<const uint8>(&kind, 1));
    if (identified) {
        HashGuid(hasher, text.id);
    } else {
        hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.source.Data()),
                                        text.source.ByteCount()));
    }

    const ContentHash hash = hasher.Finish();
    char code[RecordingCodeLength] = {};
    for (usize index = 0; index < RecordingCodeLength; ++index) {
        const uint8 byte = hash.bytes[index / 2];
        const uint32 digit = (index % 2) == 0 ? byte >> 4 : byte & 0xF;
        code[index] = RecordingCodeDigits.Data()[digit];
    }

    return out.TryAssign(StringView(code, RecordingCodeLength));
}

// 연 줄 하나를 읽는다. 코드가 겹치면 AlreadyExists다. 오류: 객체 조회·글자 찾기·할당 실패.
Result<void> ReadLine(ObjectRegistry& objects, ObjectHandle package, usize lineIndex,
                      const ScriptTexts& texts, Allocator& allocator, Script& out) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto asset = objects.FindChild(access, package, StringView());
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto borrowed = objects.Resolve<DialogueLine>(access, asset.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto resolved = borrowed.Value().Get();
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    const DialogueLine& line = *resolved.Value();
#if ROCKS_WITH_EDITOR_DATA
    if (auto copied = out.lines[lineIndex].direction.TryAssign(line.voiceActorDirection.View());
        !copied) {
        return copied;
    }
#endif

    const usize firstUnit = out.units.Size();
    for (usize index = 0; index < line.contexts.Size(); ++index) {
        const DialogueContextMapping& context = line.contexts[index];
        const Text& spoken = context.overrideText ? context.text : line.spokenText;
        TextPersistentView view;
        if (auto read = spoken.TryGetPersistentForm(view); !read) {
            return read;
        }

        if (context.speaker.IsNull() || view.source.IsEmpty()) {
            ++out.incomplete;
            continue;
        }

        const AssetId speaker = context.speaker.asset;
        String code(allocator);
        if (auto made = MakeRecordingCode(out.lines[lineIndex].id, speaker, view, code); !made) {
            return made;
        }

        usize at = firstUnit;
        while (at < out.units.Size() && !(out.units[at].code.View() == code.View())) {
            ++at;
        }

        if (at == out.units.Size()) {
            ScriptUnit unit(allocator);
            unit.line = lineIndex;
            unit.speaker = speaker;
            unit.code = Move(code);
            auto found = texts.Find(spoken, unit.text, unit.key);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            unit.translated = found.Value();
            if (auto added = out.units.TryPushBack(Move(unit)); !added) {
                return added;
            }
        } else if (!(out.units[at].speaker == speaker)) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        ScriptUnit& unit = out.units[at];
        ScriptContext mapped;
        mapped.index = static_cast<uint32>(index);
        if (const ObjectHandle clip = context.clip.Handle(); !clip.IsNull()) {
            auto clipBorrow = objects.Resolve<SoundClip>(access, clip);
            if (!clipBorrow) {
                return Result<void>::Failure(clipBorrow.Error());
            }

            auto clipValue = clipBorrow.Value().Get();
            if (!clipValue) {
                return Result<void>::Failure(clipValue.Error());
            }

            mapped.clip = clipValue.Value()->Id();
        }

        if (auto added = unit.contexts.TryPushBack(mapped); !added) {
            return added;
        }

        for (const SoftObjectRef<DialogueVoice>& target : context.targets) {
            bool known = target.IsNull();
            for (const AssetId seen : unit.targets) {
                known = known || seen == target.asset;
            }

            if (known) {
                continue;
            }

            if (auto added = unit.targets.TryPushBack(target.asset); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 줄 사이에서 코드가 겹치는지 본다(해시 충돌 — 녹음을 가릴 수 없다). 겹친 줄마다 진단을 낸다.
Result<void> CheckCodes(CommandletOutput& output, Allocator& allocator, StringView command,
                        Script& script) noexcept {
    Array<usize> order(allocator);
    for (usize index = 0; index < script.units.Size(); ++index) {
        if (auto added = order.TryPushBack(index); !added) {
            return added;
        }
    }

    algo::Sort(order.View(), [&](usize left, usize right) noexcept {
        const int compared = StringView::CompareBytes(script.units[left].code.View(),
                                                      script.units[right].code.View());
        return compared != 0 ? compared < 0 : left < right;
    });
    for (usize at = 1; at < order.Size(); ++at) {
        ScriptUnit& unit = script.units[order[at]];
        ScriptUnit& before = script.units[order[at - 1]];
        if (!(unit.code.View() == before.code.View())) {
            continue;
        }

        unit.conflicted = true;
        before.conflicted = true;
        ++script.failed;
        auto written = commandlet_host::Fail(
            output, allocator, command, 1,
            "AlreadyExists: {}: the recording code {} is also used by {}",
            script.lines[unit.line].path, unit.code, script.lines[before.line].path);
        if (!written) {
            return Result<void>::Failure(written.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

bool ParseScriptOptions(Span<const StringView> args, Span<const ScriptOption> options) noexcept {
    for (const StringView argument : args) {
        const ScriptOption* matched = nullptr;
        for (const ScriptOption& option : options) {
            if (argument.StartsWith(option.prefix, StringComparison::CaseSensitive)) {
                matched = &option;
            }
        }

        if (matched == nullptr || !matched->value->IsEmpty()) {
            return false;
        }

        const usize prefix = matched->prefix.ByteCount();
        const StringView value = argument.SliceBytes(prefix, argument.ByteCount() - prefix);
        if (value.IsEmpty()) {
            return false;
        }

        *matched->value = value;
    }

    return true;
}

bool ParseScriptCulture(StringView text, ScriptCulture& out, StringView& reason) noexcept {
    auto parsed = CultureTag::Parse(text);
    if (!parsed) {
        reason = "--culture is not a culture tag";
        return false;
    }

    switch (CheckLocalizedAssetCulture(parsed.Value().View())) {
    case LocalizedCultureFolder::Valid:
        out.source = false;
        break;
    case LocalizedCultureFolder::SourceCulture:
        out.source = true;
        break;
    case LocalizedCultureFolder::Pseudo:
        reason = "--culture must not name a pseudo culture (pseudo text is not recorded)";
        return false;
    case LocalizedCultureFolder::NotNormalized:
    case LocalizedCultureFolder::NotCulture:
    case LocalizedCultureFolder::UnknownLanguage:
    default:
        reason = "--culture names an unknown language";
        return false;
    }

    out.tag = parsed.Value();
    return true;
}

Result<void> ScriptTexts::Load(const ProjectLayout& layout, const ScriptCulture& culture) noexcept {
    source_ = culture.source;
    if (source_) {
        return Result<void>::Success();
    }

    Array<String> folders(*allocator_);
    Array<StringView> roots(*allocator_);
    const auto addFolder = [&](AssetMount mount) noexcept -> Result<void> {
        if (!layout.HasMount(mount)) {
            return Result<void>::Success();
        }

        auto folder =
            Path::Combine(*allocator_, layout.ContentDirectory(mount), LocalizationFolderName);
        return folder ? folders.TryPushBack(Move(folder.Value()))
                      : Result<void>::Failure(folder.Error());
    };
    // 엔진이 먼저고 그 밖은 마운트 번호 순(게임, 플러그인)이다.
    if (auto added = addFolder(AssetMount::Engine); !added) {
        return added;
    }

    for (usize at = 0; at < layout.MountCount(); ++at) {
        const AssetMount mount = AssetMountAt(at);
        if (mount == AssetMount::Engine) {
            continue;
        }

        if (auto added = addFolder(mount); !added) {
            return added;
        }
    }

    for (const String& folder : folders) {
        if (auto added = roots.TryPushBack(folder.View()); !added) {
            return added;
        }
    }

    auto inspected = InspectCultureFiles(platform::PhysicalFileSystem(), roots.View(), culture.tag);
    if (!inspected) {
        return Result<void>::Failure(inspected.Error());
    }

    inspection_ = Move(inspected.Value());
    if (auto sized = current_.TryResize(inspection_.sources.Size()); !sized) {
        return sized;
    }

    for (usize& entry : current_) {
        entry = IndexNone;
    }

    for (usize index = 0; index < inspection_.entries.Size(); ++index) {
        const TextEntryInspection& entry = inspection_.entries[index];
        // 번역문 검사에 오류가 있으면 게임도 쓰지 않는다(원문이 보인다).
        if (entry.status == TextEntryStatus::Current && entry.source != IndexNone &&
            entry.findingErrors == 0 && !entry.text.IsEmpty()) {
            current_[entry.source] = index;
        }
    }

    return Result<void>::Success();
}

Result<bool> ScriptTexts::Find(const Text& text, String& out, String& key) const noexcept {
    out.Clear();
    key.Clear();
    TextPersistentView view;
    if (auto read = text.TryGetPersistentForm(view); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (view.form == TextPersistentForm::CodeLiteral) {
        if (auto assigned = key.TryAssign(view.key); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }
    } else if (view.form == TextPersistentForm::Localized) {
        // 에셋 문구의 키는 id 표준형이다(LocalizationTools GatherAssetTexts와 같다).
        auto formatted = TryFormat(*allocator_, "{}", view.id);
        if (!formatted) {
            return Result<bool>::Failure(formatted.Error());
        }

        key = Move(formatted.Value());
    }

    StringView found;
    if (source_ || key.IsEmpty()) {
        found = view.source;
    } else {
        const usize at =
            algo::LowerBound(inspection_.sources.View(), key.View(),
                             [](const TextSourceInspection& source, StringView wanted) noexcept {
                                 return StringView::CompareBytes(source.key, wanted) < 0;
                             });
        if (at == inspection_.sources.Size() || !(inspection_.sources[at].key == key.View()) ||
            !(inspection_.sources[at].source == view.source) || current_[at] == IndexNone) {
            return Result<bool>::Success(false);
        }

        found = inspection_.entries[current_[at]].text;
    }

    if (auto assigned = out.TryAssign(found); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> GatherScript(CommandletOutput& output, commandlet_host::EditSession& session,
                          StringView command, StringView under, const ScriptTexts& texts,
                          Script& out) noexcept {
    Allocator& allocator = *session.context->allocator;
    Array<const AssetIndexEntry*> listed(allocator);
    AssetDiagnostic listing;
    if (auto done = session.service->List(DialogueLineTypeName, under, listed, &listing); !done) {
        auto written = commandlet_host::WriteFailure(output, allocator, command,
                                                     under.IsEmpty() ? DialogueLineTypeName : under,
                                                     session.diagnostics, listing, done.Error());
        if (!written) {
            return Result<bool>::Failure(written.Error());
        }

        return Result<bool>::Success(false);
    }

    EditorPackageSet& set = session.service->Packages();
    for (const AssetIndexEntry* entry : listed) {
        auto path = ParseLogicalPath(allocator, entry->path.View());
        if (!path) {
            return Result<bool>::Failure(path.Error());
        }

        if (SplitLocalizedAssetPath(path.Value()).kind != LocalizedAssetPathKind::Source) {
            continue;
        }

        ScriptLine line(allocator);
        line.id = entry->id;
        if (auto named = line.path.TryAssign(path.Value().Text()); !named) {
            return Result<bool>::Failure(named.Error());
        }

        if (auto named = line.name.TryAssign(path.Value().Name()); !named) {
            return Result<bool>::Failure(named.Error());
        }

        const usize lineIndex = out.lines.Size();
        if (auto added = out.lines.TryPushBack(Move(line)); !added) {
            return Result<bool>::Failure(added.Error());
        }

        AssetDiagnostic opening;
        const usize unitsBefore = out.units.Size();
        ErrorCode error = ErrorCode::None;
        auto package = set.Open(entry->id, &session.warnings, &opening);
        const EditorPackageInfo* info = package ? set.Find(entry->id) : nullptr;
        const PackageUnresolvedImport* lost =
            info != nullptr ? set.FirstUnresolved(*info) : nullptr;
        if (!package) {
            error = package.Error();
        } else if (lost != nullptr) {
            // 열지 못한 clip은 null로 이어진다. clip이 없는 문맥으로 잘못 보지 않게 줄 전체를
            // 실패로 다룬다.
            opening.code = lost->code;
            opening.error = lost->error;
            opening.asset = entry->id;
            opening.related = lost->target;
            error = lost->error;
        } else if (auto read =
                       ReadLine(set.Registry(), package.Value(), lineIndex, texts, allocator, out);
                   !read) {
            error = read.Error();
        }

        if (error != ErrorCode::None) {
            // 반만 읽은 줄의 단위는 버린다(내보내기는 파일을 쓰지 않고 들이기는 그 줄을 건너뛴다).
            if (out.units.Size() > unitsBefore) {
                (void)out.units.TryRemoveAt(unitsBefore, out.units.Size() - unitsBefore);
            }

            ++out.failed;
            auto written =
                commandlet_host::WriteFailure(output, allocator, command, entry->path.View(),
                                              session.diagnostics, opening, error);
            if (!written) {
                return Result<bool>::Failure(written.Error());
            }
        }

        if (auto closed = ClosePackages(session); !closed) {
            return Result<bool>::Failure(closed.Error());
        }
    }

    if (auto checked = CheckCodes(output, allocator, command, out); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> GroupUnits(const Script& script, ScriptGroups& out) noexcept {
    for (usize index = 0; index < script.units.Size(); ++index) {
        const ScriptUnit& unit = script.units[index];
        if (!unit.translated || unit.conflicted) {
            continue;
        }

        if (auto added = out.units.TryPushBack(index); !added) {
            return added;
        }
    }

    const auto compare = [&](usize left, usize right) noexcept {
        const ScriptUnit& a = script.units[left];
        const ScriptUnit& b = script.units[right];
        if (!(a.speaker == b.speaker)) {
            return GuidLess(a.speaker.value, b.speaker.value) ? -1 : 1;
        }

        return StringView::CompareBytes(a.text.View(), b.text.View());
    };
    algo::Sort(out.units.View(), [&](usize left, usize right) noexcept {
        const int compared = compare(left, right);
        return compared != 0 ? compared < 0 : left < right;
    });
    for (usize at = 0; at < out.units.Size(); ++at) {
        if (at != 0 && compare(out.units[at - 1], out.units[at]) == 0) {
            ++out.groups[out.groups.Size() - 1].count;
            continue;
        }

        if (auto added = out.groups.TryPushBack(ScriptGroup{at, 1}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> WarnTranslationErrors(CommandletOutput& output, Allocator& allocator,
                                   StringView command, const ScriptCulture& culture,
                                   const ScriptTexts& texts) noexcept {
    if (texts.ErrorCount() == 0) {
        return Result<void>::Success();
    }

    auto written = commandlet_host::Fail(output, allocator, command, 0,
                                         "{}: warning: the translation files have {} errors; texts "
                                         "with errors count as not translated (run text-check)",
                                         culture.tag.View(), texts.ErrorCount());
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> AppendRecordingName(const Script& script, const ScriptUnit& unit,
                                 String& out) noexcept {
    const StringView pieces[] = {script.lines[unit.line].name.View(),
                                 StringView(&RecordingCodeSeparator, 1), unit.code.View()};
    for (const StringView piece : pieces) {
        if (auto appended = out.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

StringView RecordingCodeOf(StringView name) noexcept {
    if (name.ByteCount() <= RecordingCodeLength) {
        return {};
    }

    const usize start = name.ByteCount() - RecordingCodeLength;
    if (name.Data()[start - 1] != RecordingCodeSeparator) {
        return {};
    }

    const StringView code = name.SliceBytes(start, RecordingCodeLength);
    for (usize index = 0; index < code.ByteCount(); ++index) {
        if (!RecordingCodeDigits.Contains(code.SliceBytes(index, 1),
                                          StringComparison::IgnoreAsciiCase)) {
            return {};
        }
    }

    return code;
}

Result<LogicalPath> LocalizedClipPath(const ProjectLayout& layout, Allocator& allocator,
                                      const LogicalPath& clip, const CultureTag& culture) noexcept {
    const AssetMount mount = layout.MountOf(clip);
    if (!layout.HasMount(mount) || layout.IsEngineOwned(mount) ||
        SplitLocalizedAssetPath(clip).kind != LocalizedAssetPathKind::Source) {
        return Result<LogicalPath>::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder<ClipPathBytes> path(allocator);
    if (auto formatted = path.TryAppendFormat("{}/{}/{}/{}", clip.Mount(), LocalizedFolderName,
                                              culture.View(), clip.Relative());
        !formatted) {
        return Result<LogicalPath>::Failure(formatted.Error());
    }

    return ParseLogicalPath(allocator, path.View());
}

Result<void> ClosePackages(commandlet_host::EditSession& session) noexcept {
    return session.service->Packages().CloseOpened({});
}

} // namespace rocks::dialogue_script
