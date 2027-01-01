#include "AgentReferences.h"

#include "AgentObjectText.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Text/NumberText.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>

namespace rocks::editor {

using reflection_text::TextReferenceKind;

uint32 ParseAgentId(StringView text) noexcept {
    const usize skip = text.StartsWith("#") ? 1 : 0;
    const auto parsed = TryParseUInt32(text.SliceBytes(skip, text.ByteCount() - skip));
    return parsed ? parsed.Value() : 0;
}

ObjectHandle AgentReferences::ObjectOf(StringView text) const noexcept {
    const usize skip = text.StartsWith("#") ? 1 : 0;
    const StringView name = text.SliceBytes(skip, text.ByteCount() - skip);
    for (const Alias& alias : aliases_) {
        if (alias.name == name) {
            return alias.object;
        }
    }

    return ids_.ObjectOf(ParseAgentId(text), world_);
}

Result<void> AgentReferences::Resolve(StringView text, TypeId, TextReferenceKind kind,
                                      FieldValue& out) noexcept {
    if (kind == TextReferenceKind::Soft) {
        if (assets_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto path = ParseLogicalPath(assets_->GetAllocator(), text);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        const auto found = assets_->FindByPath(path.Value());
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        out.string.Clear();
        out.guid = found.Value()->id.value;
        return Result<void>::Success();
    }

    const ObjectHandle object = ObjectOf(text);
    if (object.IsNull()) {
        return Result<void>::Failure(text.StartsWith("/") ? ErrorCode::Unsupported
                                                          : ErrorCode::NotFound);
    }

    out.reference = object;
    return Result<void>::Success();
}

Result<void> AgentReferences::Format(TextReferenceKind kind, const FieldValue& value,
                                     StringBuilderBase& out) noexcept {
    if (kind == TextReferenceKind::Soft) {
        const auto found = assets_ != nullptr
                               ? assets_->FindById(AssetId{value.guid})
                               : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
        // 색인에 없는 에셋은 ID로 보인다(지워졌거나 아직 색인하지 않았다).
        return found ? out.TryAppend(found.Value()->path.View())
                     : out.TryAppendFormat("{}", value.guid);
    }

    const ObjectHandle object = value.reference;
    if (world_.With<Actor>(object, [](Actor&) noexcept {})) {
        return out.TryAppendFormat("#{}", AgentActorId(world_, ids_, object));
    }

    if (world_.With<Component>(object, [](Component&) noexcept {})) {
        return out.TryAppendFormat("#{}", ids_.IdOf(object));
    }

    static_cast<void>(out.TryAppend("<"));
    WriteAgentTypeName(world_, object, out);
    return out.TryAppend(">");
}

} // namespace rocks::editor
