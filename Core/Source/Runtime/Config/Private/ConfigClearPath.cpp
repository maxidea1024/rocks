#include "ConfigState.h"
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>

// 층에서 경로 하나의 값을 빼기(ConfigContext::ClearPath — Docs/Design/RocksStrata/31 STD132)와
// 등록한 설정 struct 목록(GetSettingsTypes)·프로젝트 폴더(ProjectDirectory)다.
namespace rocks::config {

namespace detail {
namespace {

// ClearPath 경로(섹션 키 + 필드 경로)의 최대 마디 수다(설정 struct 중첩 깊이보다 넉넉하다).
constexpr usize MaxClearPathSegments = 32;

// 경로를 점으로 나눈 마디다(맨 앞은 섹션 키 또는 `Settings`).
struct ClearSegments {
    StringView items[MaxClearPathSegments];
    usize count = 0;
};

// 필드 경로(점으로 이은 이름)를 out 끝에 더한다. 빈 마디·`[`·너무 깊은 경로는 false다.
bool AppendClearPath(StringView path, ClearSegments& out) noexcept {
    StringView rest = path;
    while (true) {
        StringView head;
        StringView tail;
        const bool split = rest.Split(".", head, tail, StringComparison::CaseSensitive);
        const StringView item = split ? head : rest;
        if (item.IsEmpty() || item.Contains("[", StringComparison::CaseSensitive) ||
            out.count == MaxClearPathSegments) {
            return false;
        }

        out.items[out.count++] = item;
        if (!split) {
            return true;
        }

        rest = tail;
    }
}

// 키 비교다. 섹션·필드 키는 ASCII 대소문자를 무시하고(ConfigSystem 3.2절), `Settings` 안 콘솔
// 이름은 소문자 문법이라 같은 비교로 충분하다.
bool KeyMatches(StringView key, StringView segment) noexcept {
    return EqualsIgnoringAsciiCase(key, segment);
}

// 객체 value에 segments[depth..] 값이 있는지다.
bool HasClearTarget(JsonValue value, const ClearSegments& segments, usize depth) noexcept {
    if (!value.IsObject()) {
        return false;
    }

    for (usize index = 0; index < value.Size(); ++index) {
        if (!KeyMatches(value.KeyAt(index), segments.items[depth])) {
            continue;
        }

        if (depth + 1 == segments.count ||
            HasClearTarget(value.ValueAt(index), segments, depth + 1)) {
            return true;
        }
    }

    return false;
}

// 객체 value에서 segments[depth..]를 뺀 뒤 남는 멤버가 없는지다(값을 담은 멤버 객체가 비게 되면
// 그 멤버도 빠진다).
bool EmptyAfterClear(JsonValue value, const ClearSegments& segments, usize depth) noexcept {
    for (usize index = 0; index < value.Size(); ++index) {
        if (!KeyMatches(value.KeyAt(index), segments.items[depth])) {
            return false;
        }

        if (depth + 1 == segments.count) {
            continue;
        }

        const JsonValue member = value.ValueAt(index);
        if (!HasClearTarget(member, segments, depth + 1) ||
            !EmptyAfterClear(member, segments, depth + 1)) {
            return false;
        }
    }

    return true;
}

// 객체 value를 segments[depth..] 값을 뺀 채로 쓴다. 비게 된 멤버 객체는 그 키째 뺀다.
Result<void> WriteWithoutTarget(JsonWriter& writer, JsonValue value, const ClearSegments& segments,
                                usize depth) noexcept {
    if (auto begun = writer.BeginObject(); !begun) {
        return begun;
    }

    for (usize index = 0; index < value.Size(); ++index) {
        const StringView key = value.KeyAt(index);
        const JsonValue member = value.ValueAt(index);
        const bool matches = KeyMatches(key, segments.items[depth]);
        if (matches && depth + 1 == segments.count) {
            continue;
        }

        const bool descend = matches && HasClearTarget(member, segments, depth + 1);
        if (descend && EmptyAfterClear(member, segments, depth + 1)) {
            continue;
        }

        if (auto keyed = writer.Key(key); !keyed) {
            return keyed;
        }

        if (descend) {
            if (auto written = WriteWithoutTarget(writer, member, segments, depth + 1); !written) {
                return written;
            }
        } else if (auto written = writer.Value(member); !written) {
            return written;
        }
    }

    return writer.EndObject();
}

// 대입 경로 entryPath가 지울 필드 경로 clearPath와 같거나 그 아래인지다(대소문자 무시).
bool AssignmentUnder(StringView entryPath, StringView clearPath) noexcept {
    const usize length = clearPath.ByteCount();
    if (entryPath.ByteCount() < length ||
        !EqualsIgnoringAsciiCase(entryPath.SliceBytes(0, length), clearPath)) {
        return false;
    }

    if (entryPath.ByteCount() == length) {
        return true;
    }

    const char next = entryPath.Data()[length];
    return next == '.' || next == '[';
}

// 원래 입력에서 segments를 뺀 대체 입력을 만든다. 남는 것이 없으면 out은 비고 성공이다. 원문
// 숫자 표기는 그대로 둔다(Preserve). 오류: 다시 쓸 수 없는 값(NaN 같은 JSON5 값)
// InvalidArgument, 할당 실패.
Result<void> MakeClearedEntry(ConfigState& state, const ConfigEntry& original,
                              const ClearSegments& segments, UniquePtr<ConfigEntry>& out) noexcept {
    Allocator& allocator = state.allocator;
    const JsonValue root = original.document->Root();
    if (EmptyAfterClear(root, segments, 0)) {
        out = UniquePtr<ConfigEntry>();
        return Result<void>::Success();
    }

    StringBuilder<512> text(allocator);
    JsonWriterOptions options;
    options.mode = JsonNumberMode::Preserve;
    JsonWriter writer(text, options);
    Result<void> written = WriteWithoutTarget(writer, root, segments, 0);
    if (written) {
        written = writer.Finish();
    }

    if (!written) {
        return written;
    }

    auto entry = UniquePtr<ConfigEntry>::TryMake(allocator, allocator);
    auto document = UniquePtr<JsonDocument>::TryMake(allocator, allocator);
    if (!entry || !document) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    JsonReadOptions read;
    read.syntax = JsonSyntax::Json5;
    if (const JsonError error = document.Value()->Parse(text.View(), read); !error.Succeeded()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ConfigEntry& made = *entry.Value();
    made.kind = EntryKind::Document;
    made.layer = original.layer;
    made.sequence = original.sequence;
    made.branch = original.branch;
    made.sealedDirectWrite = original.sealedDirectWrite;
    made.groupExpansion = original.groupExpansion;
    made.document = Move(document.Value());
    if (auto assigned = made.tag.TryAssign(original.tag.View()); !assigned) {
        return assigned;
    }

    if (auto assigned = made.sourceName.TryAssign(original.sourceName.View()); !assigned) {
        return assigned;
    }

    out = Move(entry.Value());
    return Result<void>::Success();
}

} // namespace

Result<void> ApplyClearPath(ConfigState& state, Array<ConfigEntry*>& plan,
                            QueuedChange& change) noexcept {
    change.replacements.Clear();
    // branch 파일 입력에서 뺄 경로: 콘솔 이름은 `Settings.<이름>`, 필드는 `<섹션>.<필드 경로>`다.
    ClearSegments segments;
    usize branch = IndexNone;
    if (change.clearConsole) {
        segments.items[0] = ConsoleSettingsSection;
        segments.items[1] = change.path.View();
        segments.count = 2;
    } else {
        const SectionState& section = *state.sections[change.clearSection];
        branch = section.branch;
        segments.items[0] = section.section.View();
        segments.count = 1;
        if (!AppendClearPath(change.path.View(), segments)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument); // ClearPath가 검사했다
        }
    }

    usize kept = 0;
    for (usize index = 0; index < plan.Size(); ++index) {
        ConfigEntry* entry = plan[index];
        bool keep = true;
        if (entry->layer != change.layer) {
            keep = true;
        } else if (entry->kind == EntryKind::Console) {
            keep = !(change.clearConsole && entry->path.View() == change.path.View());
        } else if (entry->kind == EntryKind::Assignment) {
            keep = change.clearConsole || entry->section != change.clearSection ||
                   !AssignmentUnder(entry->path.View(), change.path.View());
        } else if ((change.clearConsole || entry->branch == branch) &&
                   HasClearTarget(entry->document->Root(), segments, 0)) {
            UniquePtr<ConfigEntry> cleared;
            if (auto made = MakeClearedEntry(state, *entry, segments, cleared); !made) {
                if (made.Error() == ErrorCode::OutOfMemory) {
                    return made;
                }

                // 다시 쓸 수 없는 입력은 값을 그대로 두고 알린다(조용한 대체 금지).
                if (auto reported =
                        Report(state, ConfigDiagnosticCode::UnknownTarget, ConfigSeverity::Error,
                               entry->layer, entry->sourceName.View(), nullptr, change.path.View(),
                               "the value could not be cleared from this input");
                    !reported) {
                    return reported;
                }
            } else if (cleared.Get() == nullptr) {
                keep = false;
            } else {
                if (auto pushed = change.replacements.TryPushBack(Move(cleared)); !pushed) {
                    return pushed;
                }

                plan[kept++] = change.replacements[change.replacements.Size() - 1].Get();
                continue;
            }
        }

        if (keep) {
            plan[kept++] = entry;
        }
    }

    static_cast<void>(plan.TryResize(kept)); // 줄이기는 할당하지 않는다
    return Result<void>::Success();
}

} // namespace detail

Result<void> ConfigContext::ClearPath(ConfigLayer layer, StringView target) noexcept {
    detail::ConfigState* state = state_.Get();
    if (state == nullptr || !IsConfigLayer(layer) || layer == ConfigLayer::CodeDefault ||
        layer == ConfigLayer::Quality) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != state->owner) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    auto queued = SharedPtr<detail::QueuedChange>::TryMake(state->allocator, state->allocator);
    if (!queued) {
        return Result<void>::Failure(queued.Error());
    }

    detail::QueuedChange& change = *queued.Value();
    change.layer = layer;
    change.clearPath = true;
    if (IsConsoleSettingName(target)) {
        change.clearConsole = true;
        if (auto assigned = change.path.TryAssign(target); !assigned) {
            return assigned;
        }
    } else {
        StringView branchName;
        StringView rest;
        StringView sectionName;
        StringView path;
        usize section = IndexNone;
        detail::ClearSegments segments;
        segments.count = 1; // 섹션 키 자리
        if (target.Split(".", branchName, rest, StringComparison::CaseSensitive) &&
            rest.Split(".", sectionName, path, StringComparison::CaseSensitive) &&
            detail::AppendClearPath(path, segments)) {
            const usize branch = state->FindBranch(branchName);
            section = branch == IndexNone ? IndexNone : state->FindSection(branch, sectionName);
        }

        if (section == IndexNone) {
            if (auto reported = detail::Report(
                    *state, ConfigDiagnosticCode::UnknownTarget, ConfigSeverity::Error, layer,
                    target, nullptr, target,
                    "a clear target is <Branch>.<Section>.<field.path> of a registered settings "
                    "struct or a console setting name");
                !reported) {
                return reported;
            }

            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        change.clearSection = section;
        if (auto assigned = change.path.TryAssign(path); !assigned) {
            return assigned;
        }
    }

    SharedPtr<detail::QueuedChange> one[1] = {Move(queued.Value())};
    return detail::Enqueue(*state->channel, Span<SharedPtr<detail::QueuedChange>>(one), false);
}

Result<void> ConfigContext::GetSettingsTypes(Array<SettingsTypeInfo>& out) const noexcept {
    const detail::ConfigState* state = state_.Get();
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != state->owner) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    out.Clear();
    for (const UniquePtr<detail::SectionState>& section : state->sections) {
        const SettingsTypeInfo info{.type = section->ops.id,
                                    .branch = state->branches[section->branch].View(),
                                    .section = section->section.View(),
                                    .schema = section->ops.settings};
        if (auto pushed = out.TryPushBack(info); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

StringView ConfigContext::ProjectDirectory() const noexcept {
    const detail::ConfigState* state = state_.Get();
    if (state == nullptr) {
        platform::Fatal("ConfigContext::ProjectDirectory called before a successful Initialize");
    }

    if (platform::CurrentThreadId() != state->owner) {
        platform::Fatal("ConfigContext::ProjectDirectory called on a thread other than its owner");
    }

    return state->directories[static_cast<usize>(ConfigPathToken::ProjectDir)].View();
}

StringView ConfigContext::ProjectName() const noexcept {
    const detail::ConfigState* state = state_.Get();
    if (state == nullptr) {
        platform::Fatal("ConfigContext::ProjectName called before a successful Initialize");
    }

    if (platform::CurrentThreadId() != state->owner) {
        platform::Fatal("ConfigContext::ProjectName called on a thread other than its owner");
    }

    return state->projectName.View();
}

} // namespace rocks::config
