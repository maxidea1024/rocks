#include <StaticLightingCook/LightingDataTags.h>

#include <AssetRuntime/OutermostPackage.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>

#include "LightingTextureRoles.h"

namespace rocks {

namespace {

using static_lighting_cook::AtlasSlot;
using static_lighting_cook::AtlasSlotRole;
using static_lighting_cook::LightmapAtlasSlotCount;
using static_lighting_cook::RoleTagKey;

// AssetId 표준 문자열(Guid 36자)을 담는 칸이다.
constexpr usize LightingTagIdTextBytes = 40;

// index번 atlas의 텍스처 handle 넷이다(칸 번호 순). atlas가 없으면 found가 거짓이다.
struct LightingAtlasHandles {
    ObjectHandle slots[LightmapAtlasSlotCount]{};
    bool found = false;
};

// index번 atlas의 텍스처 handle을 읽는다(읽기 Borrow는 이 안에서만 — 바깥 끝 조회는 Borrow 밖).
Result<LightingAtlasHandles> ReadLightingAtlas(const AssetTypeHookContext& context,
                                               usize index) noexcept {
    auto borrowed = context.registry.Resolve<LevelLightingData>(context.access, context.object);
    if (!borrowed) {
        return Result<LightingAtlasHandles>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<LightingAtlasHandles>::Failure(value.Error());
    }

    LightingAtlasHandles handles;
    const LevelLightingData& data = *value.Value();
    if (index >= data.atlases.Size()) {
        return Result<LightingAtlasHandles>::Success(handles);
    }

    const LightmapAtlas& atlas = data.atlases[index];
    for (uint32 slot = 0; slot < LightmapAtlasSlotCount; ++slot) {
        handles.slots[slot] = AtlasSlot(atlas, slot).Handle();
    }

    handles.found = true;
    return Result<LightingAtlasHandles>::Success(handles);
}

// texture의 패키지 id를 key 태그로 낸다(null·패키지 밖·저장할 패키지 자신이면 내지 않는다).
Result<void> AddLightingTextureTag(const AssetTypeHookContext& context, AssetTagSink& sink,
                                   StringView key, ObjectHandle texture) noexcept {
    if (texture.IsNull()) {
        return Result<void>::Success();
    }

    auto id = OutermostPackageId(context.registry, context.access, texture);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    if (id.Value().IsNull() || id.Value() == context.asset) {
        return Result<void>::Success();
    }

    char storage[LightingTagIdTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("{}", id.Value()); !formatted) {
        return formatted;
    }

    return sink.Add(key, text.View());
}

Result<void> LevelLightingDataTags(const AssetTypeHookContext& context,
                                   AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    for (usize index = 0;; ++index) {
        auto atlas = ReadLightingAtlas(context, index);
        if (!atlas) {
            return Result<void>::Failure(atlas.Error());
        }

        if (!atlas.Value().found) {
            return Result<void>::Success();
        }

        for (uint32 slot = 0; slot < LightmapAtlasSlotCount; ++slot) {
            if (auto added = AddLightingTextureTag(context, sink, RoleTagKey(AtlasSlotRole(slot)),
                                                   atlas.Value().slots[slot]);
                !added) {
                return added;
            }
        }
    }
}

} // namespace

Result<void> RegisterLevelLightingDataTypeHooks(void* state, AssetTypeHookTable& table,
                                                Array<AssetTypeHookRegistration>& tokens) noexcept {
    (void)state;
    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    AssetTypeHooks hooks;
    hooks.tags = &LevelLightingDataTags;
    auto registered = table.Register(GeneratedType<LevelLightingData>::Id(), hooks);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks
