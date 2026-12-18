#include <AssetTextSource/PrefabArchetypeTexts.h>

#include "AssetTextSourceAllocator.h"
#include "PrefabArchetypeTextsAccess.h"
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>

// prefab 원형 하나의 문구 빼기 열쇠(Docs/Design/Localization 7.3절 "LZ5c3d2d 구현 규칙" d2d2).
namespace rocks {

namespace detail {

Result<String> PrefabTextPairKey(const TextSyncText& text) noexcept {
    return TryFormat(AssetTextSourceAllocator(), "{}:{}{}", text.key.ByteCount(), text.key.View(),
                     text.source.View());
}

bool PlainEditorPrefabArchetype(const PrefabArchetype& archetype) noexcept {
    return archetype.Configuration() == ClassDefaultsConfiguration::Editor &&
           archetype.LayeredNested().IsEmpty();
}

Result<void> PrefabArchetypeTextsAccess::Fill(const SharedPtr<const PrefabArchetype>& archetype,
                                              const AssetTextGatherResult& gathered,
                                              PrefabArchetypeTexts& out) noexcept {
    PrefabArchetypeTexts keys;
    for (const TextSyncText& text : gathered.texts) {
        auto key = PrefabTextPairKey(text);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (auto added = keys.pairs_.Add(Move(key.Value())); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const AssetCodeTextUse& use : gathered.codeTexts) {
        String copy(AssetTextSourceAllocator());
        if (auto copied = copy.TryAppend(use.key.View()); !copied) {
            return copied;
        }

        if (auto added = keys.codeKeys_.Add(Move(copy)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    keys.archetype_ = archetype;
    out = Move(keys);
    return Result<void>::Success();
}

} // namespace detail

PrefabArchetypeTexts::PrefabArchetypeTexts() noexcept
    : pairs_(detail::AssetTextSourceAllocator()), codeKeys_(detail::AssetTextSourceAllocator()) {
}

Result<bool> PrefabArchetypeTexts::Covers(const TextSyncText& text) const noexcept {
    auto key = detail::PrefabTextPairKey(text);
    if (!key) {
        return Result<bool>::Failure(key.Error());
    }

    return Result<bool>::Success(pairs_.Contains(key.Value()));
}

Result<void> GatherPrefabArchetypeTexts(TypeRegistry& types, NamePool& names,
                                        SharedPtr<const PrefabArchetype> archetype,
                                        PrefabArchetypeTexts& out) noexcept {
    out = PrefabArchetypeTexts();
    if (archetype.Get() == nullptr || !detail::PlainEditorPrefabArchetype(*archetype)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetTextGatherResult gathered;
    if (auto done = detail::GatherPrefabArchetypeKeyTexts(types, names, *archetype, gathered);
        !done) {
        return done;
    }

    return detail::PrefabArchetypeTextsAccess::Fill(archetype, gathered, out);
}

} // namespace rocks
