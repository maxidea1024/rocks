#include <SparksCompiler/LiteralDictionary.h>

#include <Core/Algorithms.h>
#include <Core/Text/EditDistance.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>

#include "SchemaInput.h"

// 리터럴 사전 파일 읽기다(Docs/Design/ScriptRuntime 24장 28.2절 h-D1·h-D2). 형식 오류는 S1121이며
// 오류마다 하나를 내고 끝까지 읽는다.

namespace rocks::sparks {

namespace {

constexpr StringView DictionaryFix = "Export the dictionary again; do not edit it by hand.";
constexpr StringView DictionaryRootKeys[] = {"format", "tags", "actions", "cvars"};
constexpr StringView DictionaryNameSectionKeys[] = {"names", "redirects"};
constexpr StringView DictionaryActionSectionKeys[] = {"names"};
constexpr StringView DictionaryRedirectKeys[] = {"from", "to"};
constexpr StringView DictionaryCVarKeys[] = {"name", "type"};
// 메시지 builder의 inline 크기다.
constexpr usize DictionaryMessageInlineBytes = 160;
// 메시지에 넣는 이름의 byte 상한이다(긴 이름은 자른다).
constexpr usize DictionaryMaxQuotedNameBytes = 64;

struct DictionaryTypeName {
    StringView name;
    LiteralValueType type;
};

constexpr DictionaryTypeName DictionaryTypeNames[] = {
    {"bool", LiteralValueType::Bool},
    {"int", LiteralValueType::Int},
    {"float", LiteralValueType::Float},
    {"string", LiteralValueType::String},
};

constexpr usize DictionaryKindIndex(LiteralKind kind) noexcept {
    return static_cast<usize>(kind);
}

} // namespace

StringView LiteralValueTypeName(LiteralValueType type) noexcept {
    for (const DictionaryTypeName& entry : DictionaryTypeNames) {
        if (entry.type == type) {
            return entry.name;
        }
    }

    return {};
}

LiteralDictionary::LiteralDictionary(Allocator& allocator) noexcept
    : text_(allocator),
      entries_{Array<Entry>(allocator), Array<Entry>(allocator), Array<Entry>(allocator)},
      redirects_(allocator) {
}

bool LiteralDictionary::HasSection(LiteralKind kind) const noexcept {
    return kind < LiteralKind::Count && present_[DictionaryKindIndex(kind)];
}

SourceSpan LiteralDictionary::SectionSpan(LiteralKind kind) const noexcept {
    return kind < LiteralKind::Count ? sections_[DictionaryKindIndex(kind)] : SourceSpan{};
}

usize LiteralDictionary::Count(LiteralKind kind) const noexcept {
    return kind < LiteralKind::Count ? entries_[DictionaryKindIndex(kind)].Size() : 0;
}

StringView LiteralDictionary::Text(uint32 offset, uint32 length) const noexcept {
    return StringView(text_.Data() + offset, length);
}

const LiteralDictionary::Entry* LiteralDictionary::Find(const Array<Entry>& entries,
                                                        StringView name) const noexcept {
    usize low = 0;
    usize high = entries.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order =
            StringView::CompareBytes(Text(entries[middle].offset, entries[middle].length), name);
        if (order == 0) {
            return &entries[middle];
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

StringView LiteralDictionary::NameAt(LiteralKind kind, usize index) const noexcept {
    if (kind >= LiteralKind::Count || index >= entries_[DictionaryKindIndex(kind)].Size()) {
        platform::Fatal("LiteralDictionary: the name index is out of range");
    }

    const Entry& entry = entries_[DictionaryKindIndex(kind)][index];
    return Text(entry.offset, entry.length);
}

LiteralValueType LiteralDictionary::CVarTypeAt(usize index) const noexcept {
    const Array<Entry>& cvars = entries_[DictionaryKindIndex(LiteralKind::CVar)];
    if (index >= cvars.Size()) {
        platform::Fatal("LiteralDictionary: the CVar index is out of range");
    }

    return cvars[index].type;
}

bool LiteralDictionary::Contains(LiteralKind kind, StringView name) const noexcept {
    return kind < LiteralKind::Count && Find(entries_[DictionaryKindIndex(kind)], name) != nullptr;
}

StringView LiteralDictionary::RedirectOf(StringView name) const noexcept {
    const Entry* found = Find(redirects_, name);
    return found == nullptr ? StringView() : Text(found->targetOffset, found->targetLength);
}

LiteralValueType LiteralDictionary::CVarType(StringView name) const noexcept {
    const Entry* found = Find(entries_[DictionaryKindIndex(LiteralKind::CVar)], name);
    return found == nullptr ? LiteralValueType::None : found->type;
}

StringView LiteralDictionary::Nearest(LiteralKind kind, StringView name,
                                      usize maxDistance) const noexcept {
    if (kind >= LiteralKind::Count) {
        return {};
    }

    StringView best;
    usize bestDistance = maxDistance + 1;
    for (const Entry& entry : entries_[DictionaryKindIndex(kind)]) {
        const StringView candidate = Text(entry.offset, entry.length);
        if (EditDistance(candidate, name, 0, EditDistanceCase::AsciiInsensitive) == 0) {
            return candidate; // 대소문자만 다르다
        }

        const usize distance =
            EditDistance(candidate, name, maxDistance, EditDistanceCase::Sensitive);
        if (distance < bestDistance) {
            best = candidate;
            bestDistance = distance;
        }
    }

    return best;
}

namespace detail {

class LiteralDictionaryReader final {
public:
    LiteralDictionaryReader(const SourceSet& sources, SourceId id, DiagnosticList& diagnostics,
                            LiteralDictionary& out) noexcept
        : file_(sources.Get(id)), id_(id), diagnostics_(diagnostics), out_(out),
          allocator_(out.text_.GetAllocator()) {
    }

    Result<bool> Run() noexcept {
        out_.text_.Clear();
        for (usize kind = 0; kind < DictionaryKindIndex(LiteralKind::Count); ++kind) {
            out_.entries_[kind].Clear();
            out_.sections_[kind] = SourceSpan{};
            out_.present_[kind] = false;
        }

        out_.redirects_.Clear();
        out_.source_ = id_;

        JsonDocument document(allocator_);
        const JsonError parsed = document.Parse(file_.Text());
        if (!parsed.Succeeded()) {
            if (parsed.code == JsonErrorCode::OutOfMemory) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            const uint32 at = static_cast<uint32>(parsed.position.byteOffset);
            Report(SourceSpan{at, at}, "The literal dictionary is not valid JSON.",
                   JsonErrorMessage(parsed.code, JsonSyntax::Strict));
            return Finish();
        }

        const JsonValue root = document.Root();
        if (!root.IsObject()) {
            ReportAt(root, "The literal dictionary must be one JSON object.");
            return Finish();
        }

        constexpr StringView Required[] = {"format"};
        CheckKeys(root, "literal dictionary", DictionaryRootKeys, Required);
        const JsonValue format = root.Find("format");
        if (format.IsValid()) {
            const auto number = format.TryGetInt64();
            if (!number || number.Value() != static_cast<int64>(LiteralDictionaryFormat)) {
                ReportAt(format, "The literal dictionary format is not 1.");
            }
        }

        ReadNames(root, "tags", LiteralKind::Tag, true);
        ReadNames(root, "actions", LiteralKind::Action, false);
        ReadCVars(root);
        for (usize kind = 0; kind < DictionaryKindIndex(LiteralKind::Count); ++kind) {
            SortAndCheck(out_.entries_[kind], "name");
        }

        SortAndCheck(out_.redirects_, "redirect");
        CheckRedirects();
        return Finish();
    }

private:
    using Entry = LiteralDictionary::Entry;

    Result<bool> Finish() noexcept {
        if (error_ != ErrorCode::None) {
            return Result<bool>::Failure(error_);
        }

        return Result<bool>::Success(valid_);
    }

    SourceSpan SpanOf(JsonValue value) const noexcept {
        return detail::JsonValueSpan(file_.Text(), value.Position());
    }

    void Report(SourceSpan span, StringView message, StringView explanation) noexcept {
        valid_ = false;
        if (error_ != ErrorCode::None) {
            return;
        }

        if (auto added = diagnostics_.TryAdd(DiagnosticCode::InvalidLiteralDictionary, id_, span,
                                             message, explanation, DictionaryFix);
            !added) {
            error_ = added.Error();
        }
    }

    void ReportAt(JsonValue value, StringView message) noexcept {
        Report(SpanOf(value), message, "");
    }

    // "<앞> '<이름>' <뒤>" 꼴의 문장이다(이름은 인쇄 가능한 ASCII만,
    // DictionaryMaxQuotedNameBytes까지).
    void ReportNamed(SourceSpan span, StringView before, StringView name,
                     StringView after) noexcept {
        constexpr char FirstPrintable = 0x20;
        constexpr char LastPrintable = 0x7e;
        StringBuilder<DictionaryMessageInlineBytes> message(allocator_);
        message.Append(before).Append(" '");
        for (usize index = 0; index < name.ByteCount() && index < DictionaryMaxQuotedNameBytes;
             ++index) {
            const char value = name.Data()[index];
            if (value >= FirstPrintable && value <= LastPrintable) {
                message.Append(StringView(&value, 1));
            }
        }

        message.Append("' ").Append(after);
        if (message.HasFailed()) {
            error_ = message.Status().Error();
            return;
        }

        Report(span, message.View(), "");
    }

    void CheckKeys(JsonValue object, StringView what, Span<const StringView> allowed,
                   Span<const StringView> required) noexcept {
        for (usize index = 0; index < object.Size(); ++index) {
            const StringView key = object.KeyAt(index);
            bool known = false;
            for (const StringView candidate : allowed) {
                known = known || candidate == key;
            }

            if (!known) {
                StringBuilder<DictionaryMessageInlineBytes> after(allocator_);
                after.Append("is not a key of a ").Append(what).Append(".");
                if (after.HasFailed()) {
                    error_ = after.Status().Error();
                    return;
                }

                ReportNamed(SpanOf(object.ValueAt(index)), "Key", key, after.View());
            }
        }

        for (const StringView key : required) {
            if (!object.Find(key).IsValid()) {
                StringBuilder<DictionaryMessageInlineBytes> after(allocator_);
                after.Append("is missing from a ").Append(what).Append(".");
                if (after.HasFailed()) {
                    error_ = after.Status().Error();
                    return;
                }

                ReportNamed(SpanOf(object), "Key", key, after.View());
            }
        }
    }

    // 글자를 사전 text에 둔다.
    bool Store(StringView text, uint32& offset, uint32& length) noexcept {
        offset = static_cast<uint32>(out_.text_.Size());
        length = static_cast<uint32>(text.ByteCount());
        if (auto appended = out_.text_.TryAppend(Span<const char>(text.Data(), text.ByteCount()));
            !appended) {
            error_ = appended.Error();
            return false;
        }

        return true;
    }

    // 이름 문자열 하나다(비어 있지 않은 문자열). 없는 key는 CheckKeys가 이미 알렸다.
    bool NameOf(JsonValue value, StringView what, StringView& out) noexcept {
        if (!value.IsValid()) {
            return false;
        }

        if (!value.IsString() || value.GetString().IsEmpty()) {
            StringBuilder<DictionaryMessageInlineBytes> message(allocator_);
            message.Append("A ").Append(what).Append(" must be a non-empty string.");
            if (message.HasFailed()) {
                error_ = message.Status().Error();
                return false;
            }

            ReportAt(value, message.View());
            return false;
        }

        out = value.GetString();
        return true;
    }

    void Push(Array<Entry>& entries, const Entry& entry) noexcept {
        if (auto pushed = entries.TryPushBack(entry); !pushed) {
            error_ = pushed.Error();
        }
    }

    // `tags`·`actions` 절: { "names": [...], "redirects": [...] (태그만) }.
    void ReadNames(JsonValue root, StringView key, LiteralKind kind, bool redirects) noexcept {
        const JsonValue section = root.Find(key);
        if (!section.IsValid() || error_ != ErrorCode::None) {
            return;
        }

        out_.present_[DictionaryKindIndex(kind)] = true;
        out_.sections_[DictionaryKindIndex(kind)] = SpanOf(section);
        if (!section.IsObject()) {
            ReportAt(section, "A name section must be an object with 'names'.");
            return;
        }

        constexpr StringView Required[] = {"names"};
        CheckKeys(section, "name section",
                  redirects ? Span<const StringView>(DictionaryNameSectionKeys)
                            : Span<const StringView>(DictionaryActionSectionKeys),
                  Required);
        const JsonValue names = section.Find("names");
        if (names.IsValid()) {
            if (!names.IsArray()) {
                ReportAt(names, "'names' must be an array of names.");
            } else {
                for (usize index = 0; index < names.Size() && error_ == ErrorCode::None; ++index) {
                    StringView name;
                    Entry entry;
                    if (NameOf(names.At(index), "name", name) &&
                        Store(name, entry.offset, entry.length)) {
                        entry.span = SpanOf(names.At(index));
                        Push(out_.entries_[DictionaryKindIndex(kind)], entry);
                    }
                }
            }
        }

        const JsonValue list = redirects ? section.Find("redirects") : JsonValue();
        if (!list.IsValid()) {
            return;
        }

        if (!list.IsArray()) {
            ReportAt(list, "'redirects' must be an array.");
            return;
        }

        for (usize index = 0; index < list.Size() && error_ == ErrorCode::None; ++index) {
            const JsonValue item = list.At(index);
            if (!item.IsObject()) {
                ReportAt(item, "A redirect must be an object with 'from' and 'to'.");
                continue;
            }

            CheckKeys(item, "redirect", DictionaryRedirectKeys, DictionaryRedirectKeys);
            StringView from;
            StringView to;
            Entry entry;
            if (NameOf(item.Find("from"), "redirect 'from'", from) &&
                NameOf(item.Find("to"), "redirect 'to'", to) &&
                Store(from, entry.offset, entry.length) &&
                Store(to, entry.targetOffset, entry.targetLength)) {
                entry.span = SpanOf(item.Find("from"));
                Push(out_.redirects_, entry);
            }
        }
    }

    // `cvars` 절: [{ "name": ..., "type": "bool"|"int"|"float"|"string" }].
    void ReadCVars(JsonValue root) noexcept {
        const JsonValue section = root.Find("cvars");
        if (!section.IsValid() || error_ != ErrorCode::None) {
            return;
        }

        const usize kind = DictionaryKindIndex(LiteralKind::CVar);
        out_.present_[kind] = true;
        out_.sections_[kind] = SpanOf(section);
        if (!section.IsArray()) {
            ReportAt(section, "'cvars' must be an array.");
            return;
        }

        for (usize index = 0; index < section.Size() && error_ == ErrorCode::None; ++index) {
            const JsonValue item = section.At(index);
            if (!item.IsObject()) {
                ReportAt(item, "A CVar entry must be an object with 'name' and 'type'.");
                continue;
            }

            CheckKeys(item, "CVar entry", DictionaryCVarKeys, DictionaryCVarKeys);
            const JsonValue type = item.Find("type");
            LiteralValueType valueType = LiteralValueType::None;
            if (type.IsValid() && type.IsString()) {
                for (const DictionaryTypeName& candidate : DictionaryTypeNames) {
                    if (candidate.name == type.GetString()) {
                        valueType = candidate.type;
                    }
                }
            }

            if (type.IsValid() && valueType == LiteralValueType::None) {
                ReportAt(type, "A CVar type is 'bool', 'int', 'float' or 'string'.");
            }

            StringView name;
            Entry entry;
            if (NameOf(item.Find("name"), "CVar name", name) &&
                Store(name, entry.offset, entry.length)) {
                entry.type = valueType;
                entry.span = SpanOf(item.Find("name"));
                Push(out_.entries_[kind], entry);
            }
        }
    }

    // 이름 byte 순으로 정렬하고 겹친 이름을 알린다(뒤쪽 위치).
    void SortAndCheck(Array<Entry>& entries, StringView what) noexcept {
        if (error_ != ErrorCode::None) {
            return;
        }

        const LiteralDictionary& dictionary = out_;
        algo::Sort(entries.View(), [&dictionary](const Entry& left, const Entry& right) noexcept {
            const int order = StringView::CompareBytes(dictionary.Text(left.offset, left.length),
                                                       dictionary.Text(right.offset, right.length));
            return order != 0 ? order < 0 : left.span.begin < right.span.begin;
        });
        for (usize index = 1; index < entries.Size(); ++index) {
            const StringView name = out_.Text(entries[index].offset, entries[index].length);
            if (name == out_.Text(entries[index - 1].offset, entries[index - 1].length)) {
                StringBuilder<DictionaryMessageInlineBytes> before(allocator_);
                before.Append("The ").Append(what);
                if (before.HasFailed()) {
                    error_ = before.Status().Error();
                    return;
                }

                ReportNamed(entries[index].span, before.View(), name, "appears twice.");
            }
        }
    }

    // redirect의 옛 이름은 태그가 아니고 대상은 태그다(사슬은 내보내기가 푼다).
    void CheckRedirects() noexcept {
        for (const Entry& entry : out_.redirects_) {
            if (error_ != ErrorCode::None) {
                return;
            }

            const StringView from = out_.Text(entry.offset, entry.length);
            const StringView to = out_.Text(entry.targetOffset, entry.targetLength);
            if (out_.Contains(LiteralKind::Tag, from)) {
                ReportNamed(entry.span, "The redirect", from, "names a tag that still exists.");
            } else if (!out_.Contains(LiteralKind::Tag, to)) {
                ReportNamed(entry.span, "The redirect", from,
                            "points to a name that is not a tag.");
            }
        }
    }

    const SourceFile& file_;
    SourceId id_;
    DiagnosticList& diagnostics_;
    LiteralDictionary& out_;
    Allocator& allocator_;
    ErrorCode error_ = ErrorCode::None;
    bool valid_ = true;
};

} // namespace detail

Result<bool> ReadLiteralDictionary(const SourceSet& sources, SourceId id,
                                   DiagnosticList& diagnostics, LiteralDictionary& out) noexcept {
    if (id.index >= sources.Count() || !sources.Get(id).IsUsable()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    detail::LiteralDictionaryReader reader(sources, id, diagnostics, out);
    return reader.Run();
}

} // namespace rocks::sparks
