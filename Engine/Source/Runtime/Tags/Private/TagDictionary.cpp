#include <Tags/TagDictionary.h>

#include "TagNameRules.h"

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>

namespace rocks::tags {

TagDictionary::TagDictionary(Allocator& allocator) noexcept
    : nodes_(allocator), nodesById_(allocator), redirects_(allocator), text_(allocator), hash_() {
}

const TagDictionary::Node& TagDictionary::NodeAt(TagId tag) const noexcept {
    if (!Contains(tag)) {
        platform::Fatal("TagDictionary: the tag id is not a tag of this dictionary");
    }

    return nodes_[tag.value - 1];
}

StringView TagDictionary::TextAt(uint32 offset, uint32 bytes) const noexcept {
    return StringView(text_.View().Data() + offset, bytes);
}

usize TagDictionary::FindNodeIndex(StringView name) const noexcept {
    const usize at =
        algo::LowerBound(nodes_.View(), name, [this](const Node& node, StringView key) noexcept {
            return detail::CompareTagNames(TextAt(node.nameOffset, node.nameBytes), key) < 0;
        });
    if (at < nodes_.Size() && TextAt(nodes_[at].nameOffset, nodes_[at].nameBytes) == name) {
        return at;
    }

    return nodes_.Size();
}

TagId TagDictionary::Find(StringView name) const noexcept {
    const usize index = FindNodeIndex(name);
    if (index < nodes_.Size()) {
        return TagId{static_cast<uint32>(index + 1)};
    }

    const usize at = algo::LowerBound(
        redirects_.View(), name, [this](const Redirect& redirect, StringView key) noexcept {
            return detail::CompareTagNames(TextAt(redirect.nameOffset, redirect.nameBytes), key) <
                   0;
        });
    if (at < redirects_.Size() &&
        TextAt(redirects_[at].nameOffset, redirects_[at].nameBytes) == name) {
        return TagId{redirects_[at].target};
    }

    return {};
}

TagId TagDictionary::FindById(const Guid& id) const noexcept {
    if (id == Guid{}) {
        return {};
    }

    const usize at =
        algo::LowerBound(nodesById_.View(), id, [this](uint32 index, const Guid& key) noexcept {
            return GuidLess(nodes_[index].id, key);
        });
    if (at < nodesById_.Size() && nodes_[nodesById_[at]].id == id) {
        return TagId{nodesById_[at] + 1};
    }

    return {};
}

TagRedirectEntry TagDictionary::RedirectAt(uint32 index) const noexcept {
    if (index >= redirects_.Size()) {
        platform::Fatal("TagDictionary: the redirect index is out of range");
    }

    const Redirect& redirect = redirects_[index];
    return TagRedirectEntry{TextAt(redirect.nameOffset, redirect.nameBytes),
                            TagId{redirect.target}};
}

StringView TagDictionary::Name(TagId tag) const noexcept {
    const Node& node = NodeAt(tag);
    return TextAt(node.nameOffset, node.nameBytes);
}

Guid TagDictionary::IdOf(TagId tag) const noexcept {
    return NodeAt(tag).id;
}

TagId TagDictionary::Parent(TagId tag) const noexcept {
    return TagId{NodeAt(tag).parent};
}

uint32 TagDictionary::Depth(TagId tag) const noexcept {
    return NodeAt(tag).depth;
}

bool TagDictionary::IsExplicit(TagId tag) const noexcept {
    return NodeAt(tag).isExplicit;
}

bool TagDictionary::Matches(TagId tag, TagId parentOrSelf) const noexcept {
    if (!tag.IsValid() || !parentOrSelf.IsValid()) {
        return false;
    }

    (void)NodeAt(tag);
    const Node& ancestor = NodeAt(parentOrSelf);
    return parentOrSelf.value <= tag.value && tag.value - 1 < ancestor.subtreeEnd;
}

Result<void> TagDictionary::Describe(TagId tag, StringBuilderBase& out) const noexcept {
    if (!tag.IsValid()) {
        return out.TryAppend("<no tag>");
    }

    if (!Contains(tag)) {
        return out.TryAppendFormat("<unknown tag #{}>", tag.value);
    }

    return out.TryAppend(Name(tag));
}

#if ROCKS_WITH_EDITOR_DATA
StringView TagDictionary::Comment(TagId tag) const noexcept {
    const Node& node = NodeAt(tag);
    return TextAt(node.commentOffset, node.commentBytes);
}
#endif

} // namespace rocks::tags
