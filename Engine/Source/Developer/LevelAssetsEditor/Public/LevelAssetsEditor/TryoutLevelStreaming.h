#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <LevelAssets/WorldLayerType.h>
#include <LevelAssetsEditor/TryoutLevelHlod.h>
#include <Object/AssetId.h>

namespace rocks {

// Tryout 레벨을 스트리밍 셀로 나누는 데 쓰는 편집 쪽 값이다(Docs/Design/WorldStreaming 4.12절).
// EncodeLevelStreamingForTryout이 채운다.
struct TryoutLevelStreaming {
    // 맵 층 하나다.
    struct Layer {
        AssetId asset;
        WorldLayerType type = WorldLayerType::Runtime;
        // 디버그 그리기가 쓰는 색이다(WorldLayerAsset::debugColor).
        Color debugColor;
    };

    explicit TryoutLevelStreaming(Allocator& allocator) noexcept
        : descriptors(allocator), layers(allocator), navigation(allocator),
          embeddedInstances(allocator), hlod(allocator) {
    }

    void Clear() noexcept {
        enabled = false;
        descriptors.Clear();
        layers.Clear();
        navigation.Clear();
        embeddedInstances.Clear();
        hlod.Clear();
        hooks = nullptr;
    }

    // 거짓이면 나누지 않는다.
    bool enabled = false;
    // 편집 World의 지금 상태로 만든 스트리밍 행이다(레벨 저장이 적는 것과 같다).
    Array<StreamingActorDescriptor> descriptors;
    // WorldStreamingSettings::layers와 같은 순서다.
    Array<Layer> layers;
    // 셀에 나눌 navigation 데이터다(NavLevelDataKind::Whole — Docs/Design/Navigation 8.2절 ND70).
    // 편집 World의 navmesh나 레벨 에셋이 저장한 데이터이고, 비면 레벨에 데이터가 없다.
    Array<uint8> navigation;
    // 본문에 합친 레벨 인스턴스의 Guid다(중첩 포함, World::GetLevelInstanceGuid의 값). 구운 볼륨은
    // 레벨의 조명 자료에 이 Guid로 있다(Docs/Design/Ignis 14.17.7절 —
    // LevelLightingRegistry::SetEmbeddedInstances).
    Array<Guid> embeddedInstances;
    // 마지막으로 구운 HLOD다(Docs/Design/Hlod 7.8절).
    TryoutLevelHlod hlod;
    // 배치 원소를 읽는 hook 표다. 빌린 것이고 Tryout이 끝날 때까지 산다.
    const AssetTypeHookTable* hooks = nullptr;
};

} // namespace rocks
