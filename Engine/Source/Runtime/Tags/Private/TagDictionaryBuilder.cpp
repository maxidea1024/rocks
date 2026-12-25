#include <Tags/TagDictionaryBuilder.h>

#include "TagNameRules.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Platform/Fatal.h>

namespace rocks::tags {

namespace {

// 원천 JSON5의 키다(Docs/Design/TagDictionary.ko.md 4절).
constexpr StringView TagSourceTagsKey = "tags";
constexpr StringView TagSourceRedirectsKey = "redirects";
constexpr StringView TagEntryNameKey = "name";
constexpr StringView TagEntryIdKey = "id";
constexpr StringView TagEntryCommentKey = "comment";
constexpr StringView TagRedirectFromKey = "from";
constexpr StringView TagRedirectToKey = "to";

// 사전 내용 해시의 앞머리다(NUL 포함). 해시하는 내용의 모양이 바뀌면 판을 올린다.
constexpr char TagDictionaryHashDomain[] = "rocks.tagdictionary.1";

// 글자 저장소 오프셋·node 번호가 uint32라서 두는 상한이다.
constexpr usize MaxTagStoreBytes = NumericLimits<uint32>::Max();
constexpr usize MaxTagNodes = NumericLimits<uint32>::Max() - 1;

// node 위치가 없음(최상위 태그의 부모)이다.
constexpr uint32 NoTagNodeIndex = NumericLimits<uint32>::Max();

struct TagBuildEntry {
    StringView name;
    uint32 declaration = 0;
    bool isExplicit = false;
};

struct TagBuildRedirect {
    StringView from;
    StringView to;
    StringView origin;
    uint32 sequence = 0;
};

Result<uint32> TryAppendTagText(String& store, StringView text) noexcept {
    const usize offset = store.View().ByteCount();
    if (text.ByteCount() > MaxTagStoreBytes - offset) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto appended = store.TryAppend(text); !appended) {
        return Result<uint32>::Failure(appended.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(offset));
}

template <typename... Args>
void ReportTagBuildProblem(StringBuilderBase& out, uint32& count, StringView origin,
                           StringView format, const Args&... args) noexcept {
    out.AppendFormat("{}: ", origin).AppendFormat(format, args...).Append("\n");
    ++count;
}

void HashTagUint32(ContentHasher& hasher, uint32 value) noexcept {
    uint8 bytes[4];
    for (usize index = 0; index < 4; ++index) {
        bytes[index] = static_cast<uint8>(value >> (8 * index));
    }

    hasher.Update(Span<const uint8>(bytes));
}

void HashTagText(ContentHasher& hasher, StringView text) noexcept {
    HashTagUint32(hasher, static_cast<uint32>(text.ByteCount()));
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

void HashTagGuid(ContentHasher& hasher, const Guid& id) noexcept {
    HashTagUint32(hasher, static_cast<uint32>(id.high >> 32));
    HashTagUint32(hasher, static_cast<uint32>(id.high));
    HashTagUint32(hasher, static_cast<uint32>(id.low >> 32));
    HashTagUint32(hasher, static_cast<uint32>(id.low));
}

} // namespace

TagDictionaryBuilder::TagDictionaryBuilder(Allocator& allocator) noexcept
    : allocator_(&allocator), declarations_(allocator), redirects_(allocator), text_(allocator),
      errors_(allocator) {
}

StringView TagDictionaryBuilder::View(TextRange range) const noexcept {
    return StringView(text_.View().Data() + range.offset, range.bytes);
}

Result<TagDictionaryBuilder::TextRange> TagDictionaryBuilder::TryStore(StringView text) noexcept {
    auto offset = TryAppendTagText(text_, text);
    if (!offset) {
        return Result<TextRange>::Failure(offset.Error());
    }

    return Result<TextRange>::Success(
        TextRange{offset.Value(), static_cast<uint32>(text.ByteCount())});
}

Result<TagDictionaryBuilder::TextRange>
TagDictionaryBuilder::TryStoreLocation(StringView origin, const JsonValue& at) noexcept {
    const JsonPosition position = at.Position();
    StringBuilder<256> location(*allocator_);
    if (auto formatted =
            location.TryAppendFormat("{}:{}:{}", origin, position.line, position.column);
        !formatted) {
        return Result<TextRange>::Failure(formatted.Error());
    }

    return TryStore(location.View());
}

template <typename... Args>
void TagDictionaryBuilder::Report(StringView origin, const JsonValue& at, StringView format,
                                  const Args&... args) noexcept {
    const JsonPosition position = at.Position();
    errors_.AppendFormat("{}:{}:{}: ", origin, position.line, position.column)
        .AppendFormat(format, args...)
        .Append("\n");
    ++errorCount_;
}

Result<void> TagDictionaryBuilder::TryAddText(StringView text, StringView origin) noexcept {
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
        Report(origin, root, "a tag source must be an object with 'tags' and 'redirects' arrays");
        return errors_.Status();
    }

    for (usize index = 0; index < root.Size(); ++index) {
        const StringView key = root.KeyAt(index);
        const JsonValue value = root.ValueAt(index);
        if (key == TagSourceTagsKey) {
            if (auto read = TryReadTags(value, origin); !read) {
                return read;
            }
        } else if (key == TagSourceRedirectsKey) {
            if (auto read = TryReadRedirects(value, origin); !read) {
                return read;
            }
        } else {
            Report(origin, value, "unknown key '{}' (expected 'tags' or 'redirects')", key);
        }
    }

    return errors_.Status();
}

Result<void> TagDictionaryBuilder::TryReadTags(const JsonValue& tags, StringView origin) noexcept {
    if (!tags.IsArray()) {
        Report(origin, tags, "'tags' must be an array");
        return Result<void>::Success();
    }

    for (usize index = 0; index < tags.Size(); ++index) {
        const JsonValue entry = tags.At(index);
        if (!entry.IsObject()) {
            Report(origin, entry, "a 'tags' entry must be an object");
            continue;
        }

        JsonValue name;
        JsonValue id;
        JsonValue comment;
        bool usable = true;
        for (usize field = 0; field < entry.Size(); ++field) {
            const StringView key = entry.KeyAt(field);
            const JsonValue value = entry.ValueAt(field);
            if (key == TagEntryNameKey) {
                name = value;
            } else if (key == TagEntryIdKey) {
                id = value;
            } else if (key == TagEntryCommentKey) {
                comment = value;
            } else {
                Report(origin, value,
                       "unknown key '{}' in a tag entry (expected 'name', 'id' or 'comment')", key);
                usable = false;
            }
        }

        if (!name.IsValid()) {
            Report(origin, entry, "a tag entry has no 'name'");
            continue;
        }

        if (!name.IsString()) {
            Report(origin, name, "'name' must be a string");
            continue;
        }

        const StringView tagName = name.GetString();
        const char* reason = nullptr;
        if (!IsValidTagName(tagName, &reason)) {
            Report(origin, name, "tag name '{}' is invalid: {}", tagName, reason);
            usable = false;
        }

        Guid parsedId;
        bool hasId = false;
        if (id.IsValid()) {
            if (!id.IsString()) {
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
                hasId = true;
            }
        }

        if (comment.IsValid() && !comment.IsString()) {
            Report(origin, comment, "'comment' must be a string");
            usable = false;
        }

        if (!usable) {
            continue;
        }

        Declaration declaration;
        auto storedName = TryStore(tagName);
        if (!storedName) {
            return Result<void>::Failure(storedName.Error());
        }

        auto storedOrigin = TryStoreLocation(origin, name);
        if (!storedOrigin) {
            return Result<void>::Failure(storedOrigin.Error());
        }

        declaration.name = storedName.Value();
        declaration.origin = storedOrigin.Value();
        if (comment.IsValid()) {
            auto storedComment = TryStore(comment.GetString());
            if (!storedComment) {
                return Result<void>::Failure(storedComment.Error());
            }

            declaration.comment = storedComment.Value();
        }

        declaration.id = parsedId;
        declaration.hasId = hasId;
        if (auto pushed = declarations_.TryPushBack(declaration); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> TagDictionaryBuilder::TryReadRedirects(const JsonValue& redirects,
                                                    StringView origin) noexcept {
    if (!redirects.IsArray()) {
        Report(origin, redirects, "'redirects' must be an array");
        return Result<void>::Success();
    }

    for (usize index = 0; index < redirects.Size(); ++index) {
        const JsonValue entry = redirects.At(index);
        if (!entry.IsObject()) {
            Report(origin, entry, "a 'redirects' entry must be an object");
            continue;
        }

        JsonValue from;
        JsonValue to;
        bool usable = true;
        for (usize field = 0; field < entry.Size(); ++field) {
            const StringView key = entry.KeyAt(field);
            const JsonValue value = entry.ValueAt(field);
            if (key == TagRedirectFromKey) {
                from = value;
            } else if (key == TagRedirectToKey) {
                to = value;
            } else {
                Report(origin, value, "unknown key '{}' in a redirect (expected 'from' or 'to')",
                       key);
                usable = false;
            }
        }

        const JsonValue* const ends[] = {&from, &to};
        const StringView endKeys[] = {TagRedirectFromKey, TagRedirectToKey};
        for (usize end = 0; end < 2; ++end) {
            const JsonValue& value = *ends[end];
            const char* reason = nullptr;
            if (!value.IsValid()) {
                Report(origin, entry, "a redirect has no '{}'", endKeys[end]);
                usable = false;
            } else if (!value.IsString()) {
                Report(origin, value, "'{}' must be a string", endKeys[end]);
                usable = false;
            } else if (!IsValidTagName(value.GetString(), &reason)) {
                Report(origin, value, "tag name '{}' is invalid: {}", value.GetString(), reason);
                usable = false;
            }
        }

        if (!usable) {
            continue;
        }

        auto storedFrom = TryStore(from.GetString());
        if (!storedFrom) {
            return Result<void>::Failure(storedFrom.Error());
        }

        auto storedTo = TryStore(to.GetString());
        if (!storedTo) {
            return Result<void>::Failure(storedTo.Error());
        }

        auto storedOrigin = TryStoreLocation(origin, from);
        if (!storedOrigin) {
            return Result<void>::Failure(storedOrigin.Error());
        }

        if (auto pushed = redirects_.TryPushBack(
                RedirectDeclaration{storedFrom.Value(), storedTo.Value(), storedOrigin.Value()});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> TagDictionaryBuilder::TryAddNative(StringView name, StringView origin) noexcept {
    const char* reason = nullptr;
    if (!IsValidTagName(name, &reason)) {
        errors_.AppendFormat("{}: tag name '{}' is invalid: {}\n", origin, name, reason);
        ++errorCount_;
        return errors_.Status();
    }

    Declaration declaration;
    auto storedName = TryStore(name);
    if (!storedName) {
        return Result<void>::Failure(storedName.Error());
    }

    auto storedOrigin = TryStore(origin);
    if (!storedOrigin) {
        return Result<void>::Failure(storedOrigin.Error());
    }

    declaration.name = storedName.Value();
    declaration.origin = storedOrigin.Value();
    return declarations_.TryPushBack(declaration);
}

Result<void> TagDictionaryBuilder::TryBuild(TagDictionary& out,
                                            StringBuilderBase& report) const noexcept {
    using Out = Result<void>;
    Allocator& allocator = *allocator_;
    if (auto status = errors_.Status(); !status) {
        return status;
    }

    StringBuilder<256> problems(allocator);
    uint32 problemCount = 0;

    // 선언과 그 자동 부모를 이름 순으로 늘어놓는다(같은 이름은 선언 먼저, 그다음 선언 순).
    Array<TagBuildEntry> entries(allocator);
    for (usize index = 0; index < declarations_.Size(); ++index) {
        const StringView name = View(declarations_[index].name);
        if (auto pushed =
                entries.TryPushBack(TagBuildEntry{name, static_cast<uint32>(index), true});
            !pushed) {
            return pushed;
        }

        for (usize at = 0; at < name.ByteCount(); ++at) {
            if (name.Data()[at] != '.') {
                continue;
            }

            if (auto pushed = entries.TryPushBack(
                    TagBuildEntry{StringView(name.Data(), at), static_cast<uint32>(index), false});
                !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(entries.View(), [](const TagBuildEntry& left, const TagBuildEntry& right) noexcept {
        const int order = detail::CompareTagNames(left.name, right.name);
        if (order != 0) {
            return order < 0;
        }

        if (left.isExplicit != right.isExplicit) {
            return left.isExplicit;
        }

        return left.declaration < right.declaration;
    });

    // 같은 이름을 한 node로 합친다. nodeSources는 node마다 위치를 알릴 선언(자동 부모면 그 하위
    // 선언)이다.
    TagDictionary built(allocator);
    Array<uint32> nodeSources(allocator);
    for (usize begin = 0; begin < entries.Size();) {
        usize end = begin + 1;
        while (end < entries.Size() && entries[end].name == entries[begin].name) {
            ++end;
        }

        if (built.nodes_.Size() >= MaxTagNodes) {
            return Out::Failure(ErrorCode::CapacityExceeded);
        }

        const TagBuildEntry& lead = entries[begin];
        const Declaration* idSource = nullptr;
        const Declaration* commentSource = nullptr;
        for (usize index = begin; index < end && entries[index].isExplicit; ++index) {
            const Declaration& declaration = declarations_[entries[index].declaration];
            if (declaration.hasId) {
                if (idSource == nullptr) {
                    idSource = &declaration;
                } else if (declaration.id != idSource->id) {
                    ReportTagBuildProblem(
                        problems, problemCount, View(declaration.origin),
                        "tag '{}' is declared with id {} here and with id {} at {}", lead.name,
                        declaration.id, idSource->id, View(idSource->origin));
                }
            }

            if (commentSource == nullptr && declaration.comment.bytes != 0) {
                commentSource = &declaration;
            }
        }

        TagDictionary::Node node;
        auto nameOffset = TryAppendTagText(built.text_, lead.name);
        if (!nameOffset) {
            return Out::Failure(nameOffset.Error());
        }

        node.nameOffset = nameOffset.Value();
        node.nameBytes = static_cast<uint32>(lead.name.ByteCount());
        node.id = idSource != nullptr ? idSource->id : DeriveTagGuid(lead.name);
        node.isExplicit = lead.isExplicit;
#if ROCKS_WITH_EDITOR_DATA
        if (commentSource != nullptr) {
            const StringView comment = View(commentSource->comment);
            auto commentOffset = TryAppendTagText(built.text_, comment);
            if (!commentOffset) {
                return Out::Failure(commentOffset.Error());
            }

            node.commentOffset = commentOffset.Value();
            node.commentBytes = static_cast<uint32>(comment.ByteCount());
        }
#endif
        if (auto pushed = built.nodes_.TryPushBack(node); !pushed) {
            return pushed;
        }

        if (auto pushed = nodeSources.TryPushBack(lead.declaration); !pushed) {
            return pushed;
        }

        begin = end;
    }

    const usize count = built.nodes_.Size();
    const auto nodeName = [&built](usize index) noexcept {
        const TagDictionary::Node& node = built.nodes_[index];
        return built.TextAt(node.nameOffset, node.nameBytes);
    };
    const auto nodeOrigin = [this, &nodeSources](usize index) noexcept {
        return View(declarations_[nodeSources[index]].origin);
    };

    // 부모·깊이·하위 구간. 하위 태그는 이름 순에서 바로 뒤에 붙어 있다('.'이 마디 글자보다 작다).
    Array<uint32> open(allocator);
    for (usize index = 0; index < count; ++index) {
        const StringView name = nodeName(index);
        const usize separator = detail::LastTagSeparator(name);
        uint32 parentIndex = NoTagNodeIndex;
        if (separator < name.ByteCount()) {
            const usize found = built.FindNodeIndex(StringView(name.Data(), separator));
            if (found >= index) {
                platform::Fatal("TagDictionaryBuilder: an implied parent tag is missing");
            }

            parentIndex = static_cast<uint32>(found);
            built.nodes_[index].parent = parentIndex + 1;
            built.nodes_[index].depth = static_cast<uint16>(built.nodes_[found].depth + 1);
        } else {
            built.nodes_[index].parent = 0;
            built.nodes_[index].depth = 1;
        }

        while (!open.IsEmpty() && open[open.Size() - 1] != parentIndex) {
            built.nodes_[open[open.Size() - 1]].subtreeEnd = static_cast<uint32>(index);
            (void)open.TryPopBack();
        }

        if (auto pushed = open.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    while (!open.IsEmpty()) {
        built.nodes_[open[open.Size() - 1]].subtreeEnd = static_cast<uint32>(count);
        (void)open.TryPopBack();
    }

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

    algo::Sort(order.View(), [&nodeName](uint32 left, uint32 right) noexcept {
        const int compared = detail::CompareTagNamesIgnoringCase(nodeName(left), nodeName(right));
        return compared != 0 ? compared < 0 : left < right;
    });
    for (usize index = 1; index < count; ++index) {
        const uint32 previous = order[index - 1];
        const uint32 current = order[index];
        if (detail::CompareTagNamesIgnoringCase(nodeName(previous), nodeName(current)) == 0) {
            ReportTagBuildProblem(problems, problemCount, nodeOrigin(current),
                                  "tag '{}' differs from tag '{}' (at {}) only in letter case",
                                  nodeName(current), nodeName(previous), nodeOrigin(previous));
        }
    }

    // 같은 안정 id.
    if (auto reserved = built.nodesById_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        if (auto pushed = built.nodesById_.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    algo::Sort(built.nodesById_.View(), [&built](uint32 left, uint32 right) noexcept {
        const Guid& leftId = built.nodes_[left].id;
        const Guid& rightId = built.nodes_[right].id;
        if (leftId != rightId) {
            return GuidLess(leftId, rightId);
        }

        return left < right;
    });
    for (usize index = 1; index < count; ++index) {
        const uint32 previous = built.nodesById_[index - 1];
        const uint32 current = built.nodesById_[index];
        if (built.nodes_[previous].id == built.nodes_[current].id) {
            ReportTagBuildProblem(problems, problemCount, nodeOrigin(current),
                                  "tags '{}' and '{}' (at {}) have the same id {}",
                                  nodeName(current), nodeName(previous), nodeOrigin(previous),
                                  built.nodes_[current].id);
        }
    }

    // redirect: 옛 이름마다 하나로 합치고, 옛 이름이 태그가 아닌지 본 뒤 사슬을 따라 대상을 찾는다.
    Array<TagBuildRedirect> redirects(allocator);
    for (usize index = 0; index < redirects_.Size(); ++index) {
        const RedirectDeclaration& redirect = redirects_[index];
        if (auto pushed = redirects.TryPushBack(
                TagBuildRedirect{View(redirect.from), View(redirect.to), View(redirect.origin),
                                 static_cast<uint32>(index)});
            !pushed) {
            return pushed;
        }
    }

    algo::Sort(redirects.View(),
               [](const TagBuildRedirect& left, const TagBuildRedirect& right) noexcept {
                   const int compared = detail::CompareTagNames(left.from, right.from);
                   return compared != 0 ? compared < 0 : left.sequence < right.sequence;
               });

    Array<TagBuildRedirect> kept(allocator);
    for (usize begin = 0; begin < redirects.Size();) {
        usize end = begin + 1;
        const TagBuildRedirect& lead = redirects[begin];
        while (end < redirects.Size() && redirects[end].from == lead.from) {
            if (!(redirects[end].to == lead.to)) {
                ReportTagBuildProblem(problems, problemCount, redirects[end].origin,
                                      "'{}' is redirected to '{}' here and to '{}' at {}",
                                      lead.from, redirects[end].to, lead.to, lead.origin);
            }

            ++end;
        }

        const usize tag = built.FindNodeIndex(lead.from);
        if (tag < count) {
            ReportTagBuildProblem(problems, problemCount, lead.origin,
                                  "redirect source '{}' is still a tag (declared at {}); remove "
                                  "the tag or the redirect",
                                  lead.from, nodeOrigin(tag));
        } else if (auto pushed = kept.TryPushBack(lead); !pushed) {
            return pushed;
        }

        begin = end;
    }

    for (usize index = 0; index < kept.Size(); ++index) {
        const TagBuildRedirect& redirect = kept[index];
        StringView current = redirect.to;
        uint32 target = 0;
        bool reported = false;
        for (usize step = 0; step <= kept.Size(); ++step) {
            const usize tag = built.FindNodeIndex(current);
            if (tag < count) {
                target = static_cast<uint32>(tag + 1);
                break;
            }

            const usize next =
                algo::LowerBound(kept.View(), current,
                                 [](const TagBuildRedirect& candidate, StringView key) noexcept {
                                     return detail::CompareTagNames(candidate.from, key) < 0;
                                 });
            if (next >= kept.Size() || !(kept[next].from == current)) {
                ReportTagBuildProblem(problems, problemCount, redirect.origin,
                                      "redirect target '{}' (from '{}') is not a tag", current,
                                      redirect.from);
                reported = true;
                break;
            }

            current = kept[next].to;
        }

        if (target == 0) {
            if (!reported) {
                ReportTagBuildProblem(problems, problemCount, redirect.origin,
                                      "redirects starting at '{}' form a cycle", redirect.from);
            }

            continue;
        }

        auto fromOffset = TryAppendTagText(built.text_, redirect.from);
        if (!fromOffset) {
            return Out::Failure(fromOffset.Error());
        }

        if (auto pushed = built.redirects_.TryPushBack(TagDictionary::Redirect{
                fromOffset.Value(), static_cast<uint32>(redirect.from.ByteCount()), target});
            !pushed) {
            return pushed;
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

    ContentHasher hasher;
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(TagDictionaryHashDomain),
                                    sizeof(TagDictionaryHashDomain)));
    HashTagUint32(hasher, static_cast<uint32>(count));
    for (usize index = 0; index < count; ++index) {
        HashTagText(hasher, nodeName(index));
        HashTagGuid(hasher, built.nodes_[index].id);
        HashTagUint32(hasher, built.nodes_[index].isExplicit ? 1u : 0u);
    }

    HashTagUint32(hasher, static_cast<uint32>(built.redirects_.Size()));
    for (const TagDictionary::Redirect& redirect : built.redirects_) {
        HashTagText(hasher, built.TextAt(redirect.nameOffset, redirect.nameBytes));
        HashTagUint32(hasher, redirect.target);
    }

    built.hash_ = hasher.Finish();
    out = Move(built);
    return Out::Success();
}

} // namespace rocks::tags
