#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <World/Terrain/TerrainHeightChannels.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

// component 하나가 layer 하나(또는 높이)를 읽는 곳이다.
struct SceneTerrainTargetSource {
    // RenderTerrainScene::AddTexture가 준 텍스처다. null이면 그 component에 그 layer가 없다(0).
    SlotHandle texture;
    // weight가 든 채널이다. 0–3이 R, G, B, A다. 높이는 언제나 R과 G라 보지 않는다.
    uint32 channel = 0;
};

// 그릴 component 하나다.
struct SceneTerrainTargetComponent {
    // 첫 정점의 지형 정점 좌표다.
    IntVec2 sectionBase;
    // 텍스처에서 첫 정점이 있는 texel이다(여러 component가 나눠 쓰는 heightmap).
    IntVec2 texelOffset;
    // 거짓이면 범위 밖이라 그리지 않는다. 텍스처는 없어도 된다. 그리는 component가 이웃이 있는지
    // 알도록 목록에는 있어야 한다.
    bool isDrawn = true;
};

// 지형을 render target에 그릴 값이다(Docs/Design/Terrain 17.9.5절). 만드는 곳은 Terrain의
// TerrainWorldSubsystem::RenderHeightmap과 RenderWeightmaps이고 받는 곳은
// RenderTerrainScene::DrawToTarget이다. Span은 부르는 동안만 빌린다.
//
// 사용 예(정점 하나가 texel 하나인 8×8 지형의 높이):
//   SceneTerrainTarget wanted;
//   wanted.target = target;
//   wanted.origin = Vec2d(-0.5, -0.5);
//   wanted.right = Vec2d(8.0, 0.0);
//   wanted.down = Vec2d(0.0, 8.0);
//   wanted.subsectionSizeQuads = 7;
//   wanted.numSubsections = 1;
//   wanted.components = Span<const SceneTerrainTargetComponent>(&component, 1);
//   wanted.sources = Span<const SceneTerrainTargetSource>(&heightmap, 1);
//   auto drawn = scene->DrawToTarget(wanted);
struct SceneTerrainTarget {
    RenderTargetRef target;
    // 대상의 왼쪽 위 모서리와, 거기서 오른쪽 위와 왼쪽 아래 모서리로 가는 벡터다(지형 정점 좌표).
    // 지형의 (x, y) 정점이 (x, y)다.
    Vec2d origin;
    Vec2d right;
    Vec2d down;
    // 모든 component가 같다.
    int32 subsectionSizeQuads = 0;
    int32 numSubsections = 0;
    // 그릴 layer의 수다. 0이면 높이를 그린다.
    uint32 layerCount = 0;
    // 높이를 담는 방법이다. weight면 보지 않는다.
    TerrainHeightChannels channels = TerrainHeightChannels::RedGreen;
    // sectionBase의 행 우선(y 다음 x) 순서다. 겹치지 않는다.
    Span<const SceneTerrainTargetComponent> components;
    // component마다 layer 순서로 max(layerCount, 1)개다.
    Span<const SceneTerrainTargetSource> sources;
};

} // namespace rocks
