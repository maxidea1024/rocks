#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLightingWorld/Found/LightingAtlasTextures.h>

namespace rocks {

// 인스턴스 찾기 결과다(LevelLightingRegistry::FindInstance — Docs/Design/Ignis 14.6.8절). 포인터는
// 등록부 사본을 가리키고, 자료를 가진 Level(level)의 Unregistering 알림까지 유효하다. 그 뒤에도
// 에셋을 쥐려면 AssetManager::DuplicateLease(*lease)로 자기 lease를 만든다.
//
// - level: 자료를 가진 Level(주 Level — 인스턴스 Level 항목도 주 자료에 있다).
// - entry: 항목(NormalizeLightmapScaleAdd를 거친 값). 없으면 null이다.
// - atlas: entry.atlas의 텍스처 id다. 라이트맵이 없으면(NoLightmapAtlas) null이다.
// - lease: 자료 에셋 lease다(bulk 읽기·DuplicateLease).
struct LightmapInstanceFound {
    ObjectHandle level;
    const LightmapInstanceEntry* entry = nullptr;
    const LightingAtlasTextures* atlas = nullptr;
    const AssetLease* lease = nullptr;

    bool IsFound() const noexcept {
        return entry != nullptr;
    }
};

} // namespace rocks
