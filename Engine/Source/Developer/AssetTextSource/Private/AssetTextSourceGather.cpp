#include "AssetTextSourceGather.h"

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextMemory.h>

namespace rocks::detail {

WorldBodyLoadOptions MakeAssetTextLoadOptions() noexcept {
    WorldBodyLoadOptions load;
    load.configuration = ClassDefaultsConfiguration::Editor;
    load.keepUnresolvedEventBindings = true;
    return load;
}

Result<void> AppendGuidText(const Guid& id, String& out) noexcept {
    auto text = TryFormat(TextAllocator(), "{}", id);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    return out.TryAppend(text.Value().View());
}

Result<void> GatherNodeTexts(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle node, StringView nodeText, StringView asset,
                             StringView file, reflection_text::TextReferenceResolver* resolver,
                             AssetTextGatherResult& gathered, AssetTextGatherResult& out) noexcept {
    AssetTextGatherInput gather;
    gather.registry = &registry;
    gather.access = &access;
    gather.package = node;
    gather.asset = asset;
    gather.file = file;
    gather.node = nodeText;
    gather.resolver = resolver;
    if (auto done = GatherAssetTexts(gather, gathered); !done) {
        return done;
    }

    if (auto reserved = out.texts.TryEnsureCapacity(out.texts.Size() + gathered.texts.Size());
        !reserved) {
        return reserved;
    }

    if (auto reserved =
            out.codeTexts.TryEnsureCapacity(out.codeTexts.Size() + gathered.codeTexts.Size());
        !reserved) {
        return reserved;
    }

    for (TextSyncText& text : gathered.texts) {
        (void)out.texts.TryPushBack(Move(text));
    }

    for (AssetCodeTextUse& use : gathered.codeTexts) {
        (void)out.codeTexts.TryPushBack(Move(use));
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
