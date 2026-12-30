#include <InputActions/ActionNameDictionaryBuilder.h>

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Platform/File.h>
#include <Tags/TagId.h>

namespace rocks::input {

namespace {

// 원천 JSON5의 키다(Docs/Design/InputActions 8.2절).
constexpr StringView ActionSourceActionsKey = "actions";
constexpr StringView ActionEntryNameKey = "name";
constexpr StringView ActionEntryIdKey = "id";
constexpr StringView ActionEntryCommentKey = "comment";

// 폴더 원천의 파일 확장자다.
constexpr StringView ActionSourceExtension = ".json5";

// 글자 저장소 오프셋·번호가 uint32라서 두는 상한이다.
constexpr usize MaxActionNameStoreBytes = NumericLimits<uint32>::Max();
constexpr usize MaxActionNames = NumericLimits<uint32>::Max() - 1;

// 빌드 중 이름 순으로 늘어놓은 선언이다.
struct ActionBuildEntry {
    StringView name;
    uint32 declaration = 0;
};

Result<uint32> TryAppendActionText(String& store, StringView text) noexcept {
    const usize offset = store.View().ByteCount();
    if (text.ByteCount() > MaxActionNameStoreBytes - offset) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto appended = store.TryAppend(text); !appended) {
        return Result<uint32>::Failure(appended.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(offset));
}

template <typename... Args>
void ReportActionBuildProblem(StringBuilderBase& out, uint32& count, StringView origin,
                              StringView format, const Args&... args) noexcept {
    out.AppendFormat("{}: ", origin).AppendFormat(format, args...).Append("\n");
    ++count;
}

} // namespace

ActionNameDictionaryBuilder::ActionNameDictionaryBuilder(Allocator& allocator) noexcept
    : allocator_(&allocator), declarations_(allocator), text_(allocator), errors_(allocator) {
}

StringView ActionNameDictionaryBuilder::View(TextRange range) const noexcept {
    return StringView(text_.View().Data() + range.offset, range.bytes);
}

Result<ActionNameDictionaryBuilder::TextRange>
ActionNameDictionaryBuilder::TryStore(StringView text) noexcept {
    auto offset = TryAppendActionText(text_, text);
    if (!offset) {
        return Result<TextRange>::Failure(offset.Error());
    }

    return Result<TextRange>::Success(
        TextRange{offset.Value(), static_cast<uint32>(text.ByteCount())});
}

template <typename... Args>
void ActionNameDictionaryBuilder::Report(StringView origin, const JsonValue& at, StringView format,
                                         const Args&... args) noexcept {
    const JsonPosition position = at.Position();
    errors_.AppendFormat("{}:{}:{}: ", origin, position.line, position.column)
        .AppendFormat(format, args...)
        .Append("\n");
    ++errorCount_;
}

Result<void> ActionNameDictionaryBuilder::TryDeclare(StringView name, const Guid& id,
                                                     StringView location) noexcept {
    auto storedName = TryStore(name);
    if (!storedName) {
        return Result<void>::Failure(storedName.Error());
    }

    auto storedOrigin = TryStore(location);
    if (!storedOrigin) {
        return Result<void>::Failure(storedOrigin.Error());
    }

    return declarations_.TryPushBack(Declaration{storedName.Value(), storedOrigin.Value(), id});
}

Result<void> ActionNameDictionaryBuilder::TryAddText(StringView text, StringView origin) noexcept {
    JsonDocument document(*allocator_);
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    const JsonError parsed = document.Parse(text, options);
    if (!parsed.Succeeded()) {
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        errors_.AppendFormat("{}:{}:{}: invalid JSON5: {}\n", origin, parsed.position.line,
                             parsed.position.column,
                             JsonErrorMessage(parsed.code, JsonSyntax::Json5));
        ++errorCount_;
        return errors_.Status();
    }

    const JsonValue root = document.Root();
    if (!root.IsObject()) {
        Report(origin, root, "an action name source must be an object with an 'actions' array");
        return errors_.Status();
    }

    for (usize index = 0; index < root.Size(); ++index) {
        const StringView key = root.KeyAt(index);
        const JsonValue value = root.ValueAt(index);
        if (key == ActionSourceActionsKey) {
            if (auto read = TryReadActions(value, origin); !read) {
                return read;
            }
        } else {
            Report(origin, value, "unknown key '{}' (expected 'actions')", key);
        }
    }

    return errors_.Status();
}

Result<void> ActionNameDictionaryBuilder::TryReadActions(const JsonValue& actions,
                                                         StringView origin) noexcept {
    if (!actions.IsArray()) {
        Report(origin, actions, "'actions' must be an array");
        return Result<void>::Success();
    }

    for (usize index = 0; index < actions.Size(); ++index) {
        const JsonValue entry = actions.At(index);
        if (!entry.IsObject()) {
            Report(origin, entry, "an 'actions' entry must be an object");
            continue;
        }

        JsonValue name;
        JsonValue id;
        JsonValue comment;
        bool usable = true;
        for (usize field = 0; field < entry.Size(); ++field) {
            const StringView key = entry.KeyAt(field);
            const JsonValue value = entry.ValueAt(field);
            if (key == ActionEntryNameKey) {
                name = value;
            } else if (key == ActionEntryIdKey) {
                id = value;
            } else if (key == ActionEntryCommentKey) {
                comment = value;
            } else {
                Report(origin, value,
                       "unknown key '{}' in an action entry (expected 'name', 'id' or 'comment')",
                       key);
                usable = false;
            }
        }

        if (!name.IsValid()) {
            Report(origin, entry, "an action entry has no 'name'");
            usable = false;
        } else if (!name.IsString()) {
            Report(origin, name, "'name' must be a string");
            usable = false;
        } else {
            const char* reason = nullptr;
            if (!tags::IsValidTagName(name.GetString(), &reason)) {
                Report(origin, name, "action name '{}' is invalid: {}", name.GetString(), reason);
                usable = false;
            }
        }

        Guid parsedId;
        if (!id.IsValid()) {
            Report(origin, entry, "an action entry has no 'id' (the action's effective id)");
            usable = false;
        } else if (!id.IsString()) {
            Report(origin, id, "'id' must be a GUID string");
            usable = false;
        } else if (auto parsedGuid = TryParseGuid(id.GetString()); !parsedGuid) {
            Report(origin, id, "'id' '{}' is not a GUID", id.GetString());
            usable = false;
        } else if (parsedGuid.Value() == Guid{}) {
            Report(origin, id, "'id' must not be the zero GUID");
            usable = false;
        } else {
            parsedId = parsedGuid.Value();
        }

        if (comment.IsValid() && !comment.IsString()) {
            Report(origin, comment, "'comment' must be a string");
            usable = false;
        }

        if (!usable) {
            continue;
        }

        const JsonPosition position = name.Position();
        StringBuilder<256> location(*allocator_);
        if (auto formatted =
                location.TryAppendFormat("{}:{}:{}", origin, position.line, position.column);
            !formatted) {
            return formatted;
        }

        if (auto declared = TryDeclare(name.GetString(), parsedId, location.View()); !declared) {
            return declared;
        }
    }

    return Result<void>::Success();
}

Result<void> ActionNameDictionaryBuilder::TryAdd(StringView name, const Guid& id,
                                                 StringView origin) noexcept {
    const char* reason = nullptr;
    bool usable = true;
    if (!tags::IsValidTagName(name, &reason)) {
        errors_.AppendFormat("{}: action name '{}' is invalid: {}\n", origin, name, reason);
        ++errorCount_;
        usable = false;
    }

    if (id == Guid{}) {
        errors_.AppendFormat("{}: action '{}' has the zero GUID as its id\n", origin, name);
        ++errorCount_;
        usable = false;
    }

    if (!usable) {
        return errors_.Status();
    }

    return TryDeclare(name, id, origin);
}

Result<void> ActionNameDictionaryBuilder::TryAddDirectory(platform::FileSystem& files,
                                                          StringView directory,
                                                          uint32* filesAdded) noexcept {
    if (filesAdded != nullptr) {
        *filesAdded = 0;
    }

    Array<String> paths(*allocator_);
    bool exists = false;
    if (auto listed = ListDirectoryFiles(files, directory, ActionSourceExtension, paths, exists);
        !listed) {
        if (listed.Error() == ErrorCode::OutOfMemory) {
            return listed;
        }

        errors_.AppendFormat("{}: could not list the action name source folder ({})\n", directory,
                             ErrorCodeName(listed.Error()));
        ++errorCount_;
        return errors_.Status();
    }

    Array<uint8> bytes(*allocator_);
    uint32 added = 0;
    for (const String& path : paths) {
        bool existed = false;
        if (auto read =
                ReadWholeFile(files, path.View(), MaxActionNameSourceFileBytes, bytes, existed);
            !read) {
            if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            errors_.AppendFormat("{}: could not read the action name source ({})\n", path.View(),
                                 ErrorCodeName(read.Error()));
            ++errorCount_;
            continue;
        }

        if (!existed) {
            errors_.AppendFormat(
                "{}: the action name source disappeared while the folder was read\n", path.View());
            ++errorCount_;
            continue;
        }

        if (auto parsed = TryAddText(
                StringView(reinterpret_cast<const char*>(bytes.View().Data()), bytes.Size()),
                path.View());
            !parsed) {
            return parsed;
        }

        ++added;
    }

    if (filesAdded != nullptr) {
        *filesAdded = added;
    }

    return errors_.Status();
}

Result<void> ActionNameDictionaryBuilder::TryBuild(ActionNameDictionary& out,
                                                   StringBuilderBase& report) const noexcept {
    using Out = Result<void>;
    Allocator& allocator = *allocator_;
    if (auto status = errors_.Status(); !status) {
        return status;
    }

    StringBuilder<256> problems(allocator);
    uint32 problemCount = 0;

    // 선언을 이름 순으로 늘어놓는다(같은 이름은 선언 순).
    Array<ActionBuildEntry> entries(allocator);
    if (auto reserved = entries.TryReserve(declarations_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < declarations_.Size(); ++index) {
        if (auto pushed = entries.TryPushBack(
                ActionBuildEntry{View(declarations_[index].name), static_cast<uint32>(index)});
            !pushed) {
            return pushed;
        }
    }

    algo::Sort(entries.View(),
               [](const ActionBuildEntry& left, const ActionBuildEntry& right) noexcept {
                   const int order = StringView::CompareBytes(left.name, right.name);
                   return order != 0 ? order < 0 : left.declaration < right.declaration;
               });

    // 같은 이름을 하나로 합친다. sources는 항목마다 위치를 알릴 첫 선언이다.
    ActionNameDictionary built(allocator);
    Array<uint32> sources(allocator);
    for (usize begin = 0; begin < entries.Size();) {
        const ActionBuildEntry& lead = entries[begin];
        const Declaration& first = declarations_[lead.declaration];
        usize end = begin + 1;
        while (end < entries.Size() && entries[end].name == lead.name) {
            const Declaration& other = declarations_[entries[end].declaration];
            if (other.id != first.id) {
                ReportActionBuildProblem(
                    problems, problemCount, View(other.origin),
                    "action '{}' is declared with id {} here and with id {} at {}", lead.name,
                    other.id, first.id, View(first.origin));
            }

            ++end;
        }

        if (built.entries_.Size() >= MaxActionNames) {
            return Out::Failure(ErrorCode::CapacityExceeded);
        }

        auto nameOffset = TryAppendActionText(built.text_, lead.name);
        if (!nameOffset) {
            return Out::Failure(nameOffset.Error());
        }

        if (auto pushed = built.entries_.TryPushBack(ActionNameDictionary::Entry{
                nameOffset.Value(), static_cast<uint32>(lead.name.ByteCount()), first.id});
            !pushed) {
            return pushed;
        }

        if (auto pushed = sources.TryPushBack(lead.declaration); !pushed) {
            return pushed;
        }

        begin = end;
    }

    const usize count = built.entries_.Size();
    const auto entryName = [&built](usize index) noexcept {
        return built.NameOf(built.entries_[index]);
    };
    const auto entryOrigin = [this, &sources](usize index) noexcept {
        return View(declarations_[sources[index]].origin);
    };

    // 대소문자만 다른 이름.
    Array<uint32> order(allocator);
    if (auto reserved = order.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        if (auto pushed = order.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    algo::Sort(order.View(), [&entryName](uint32 left, uint32 right) noexcept {
        const int compared = CompareIgnoringAsciiCase(entryName(left), entryName(right));
        return compared != 0 ? compared < 0 : left < right;
    });
    for (usize index = 1; index < count; ++index) {
        const uint32 previous = order[index - 1];
        const uint32 current = order[index];
        if (CompareIgnoringAsciiCase(entryName(previous), entryName(current)) == 0) {
            ReportActionBuildProblem(
                problems, problemCount, entryOrigin(current),
                "action '{}' differs from action '{}' (at {}) only in letter case",
                entryName(current), entryName(previous), entryOrigin(previous));
        }
    }

    // 같은 실효 id.
    if (auto reserved = built.entriesById_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        if (auto pushed = built.entriesById_.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    algo::Sort(built.entriesById_.View(), [&built](uint32 left, uint32 right) noexcept {
        const Guid& leftId = built.entries_[left].id;
        const Guid& rightId = built.entries_[right].id;
        if (leftId != rightId) {
            return GuidLess(leftId, rightId);
        }

        return left < right;
    });
    for (usize index = 1; index < count; ++index) {
        const uint32 previous = built.entriesById_[index - 1];
        const uint32 current = built.entriesById_[index];
        if (built.entries_[previous].id == built.entries_[current].id) {
            ReportActionBuildProblem(problems, problemCount, entryOrigin(current),
                                     "actions '{}' and '{}' (at {}) have the same id {}",
                                     entryName(current), entryName(previous), entryOrigin(previous),
                                     built.entries_[current].id);
        }
    }

    if (auto status = problems.Status(); !status) {
        return status;
    }

    if (errorCount_ != 0 || problemCount != 0) {
        if (auto appended = report.TryAppend(errors_.View()); !appended) {
            return appended;
        }

        if (auto appended = report.TryAppend(problems.View()); !appended) {
            return appended;
        }

        return Out::Failure(ErrorCode::InvalidArgument);
    }

    out = Move(built);
    return Out::Success();
}

} // namespace rocks::input
