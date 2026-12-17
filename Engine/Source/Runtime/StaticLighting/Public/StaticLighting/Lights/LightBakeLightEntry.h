#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <StaticLighting/Lights/StaticShadowDepthMap.h>

namespace rocks {

// 광원 하나의 굽기 결과다(Docs/Design/Ignis 9.3·9.6·14.6.3절 — UE FLightComponentMapBuildData).
// LevelLightingData::lights의 원소이고 key 오름차순이다.
//
// - key: 광원 컴포넌트 굽기 키.
// - shadowMapChannel: Stationary 광원의 정적 그림자 채널 0–3, NoShadowMapChannel(−1)이면 채널이
//   없다(Static·Movable 광원, 또는 겹침으로 넘친 Stationary 광원 — 9.3절, 그 광원은 동적 그림자로
//   그린다).
// - hasStaticLighting: Static 광원의 빛이 결과(라이트맵·볼륨)에 들어 있는지다.
// - depthMap: 정적 그림자 깊이 맵(없으면 비었다).
// - inputFingerprint(에디터 데이터만): 광원 입력 지문(12.5절).
ROCKS_STRUCT()
struct LightBakeLightEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Light") LightBakeKey key;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Light")
    int32 shadowMapChannel = NoShadowMapChannel;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Light") bool hasStaticLighting = false;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Light") StaticShadowDepthMap depthMap;

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Light")
    uint64 inputFingerprint = 0;
#endif
};

} // namespace rocks
