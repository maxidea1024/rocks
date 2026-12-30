#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <TerrainTools/Sculpt/TerrainMirrorOperation.h>

namespace rocks {

// 지형 한쪽을 선 너머로 옮기는 계산이다(Docs/Design/Terrain 8.9.7절 — UE FLandscapeToolMirror).
// 정점마다 어디의 값을 얼마나 섞는지 답한다. 높이와 칠 weight가 같은 답을 쓴다. World를 모르므로
// 에디터, 명령줄, 시험이 같은 식을 쓴다.
//
// 사용 예:
//   const Optional<TerrainMirror> mirror = TerrainMirror::Of(
//       TerrainMirrorOperation::MinusXToPlusX, 4, Vec2d(63.0, 63.0), extent);
//   if (mirror) {
//       // target의 정점 v마다
//       const float amount = mirror->Amount(v);
//       value = TerrainMirror::Blend(value, source(mirror->Source(v)), amount);
//   }
class ROCKS_TERRAINTOOLS_API TerrainMirror final {
public:
    // point(정점 좌표)를 지나는 선을 만든다. 선은 가장 가까운 정점 줄이고 extent(max는 들지
    // 않는다)의 안쪽이어야 한다. 끝 줄이거나 밖이거나 유한하지 않으면 빈 값이다. blendWidth는 선의
    // 양쪽에서 섞는 정점 수이고, 0에서 선부터 먼 쪽 끝까지의 거리 사이로 자른다.
    static Optional<TerrainMirror> Of(TerrainMirrorOperation operation, int32 blendWidth,
                                      Vec2d point, const IntRect& extent) noexcept;

    // 선이 X에 수직인지다(X를 나눈다). 아니면 Y다.
    static bool SplitsX(TerrainMirrorOperation operation) noexcept;

    // 소스가 음수 쪽인지다(-X to +X처럼).
    static bool GoesPositive(TerrainMirrorOperation operation) noexcept;

    // 뒤집는 대신 180도 돌리는지다.
    static bool Rotates(TerrainMirrorOperation operation) noexcept;

    // 선의 자리(나누는 축의 정점 좌표)다.
    int32 Line() const noexcept {
        return line_;
    }

    int32 BlendWidth() const noexcept {
        return blendWidth_;
    }

    // 값이 바뀔 수 있는 정점의 사각형이다(max는 들지 않는다).
    IntRect TargetRect() const noexcept;

    // TargetRect와 그 정점들의 Source를 모두 넣는 사각형이다. extent를 넘지 않는다.
    IntRect ReadRect() const noexcept;

    // vertex로 옮겨 올 정점이다. extent 밖일 수 있다(선이 가운데가 아닐 때).
    IntVec2 Source(IntVec2 vertex) const noexcept;

    // Source의 값이 차지하는 몫이다(0–1). 0이면 vertex는 바뀌지 않는다. 나누는 축의 좌표만 본다.
    float Amount(IntVec2 vertex) const noexcept;

    // 두 값을 amount로 섞어 가장 가까운 정수로 만든다.
    static uint16 Blend(uint16 own, uint16 source, float amount) noexcept;

private:
    TerrainMirror() noexcept = default;

    // 선에서 도착 쪽으로 잰 거리다. 소스 쪽이 음수다.
    int32 Distance(IntVec2 vertex) const noexcept;

    TerrainMirrorOperation operation_ = TerrainMirrorOperation::MinusXToPlusX;
    int32 line_ = 0;
    int32 blendWidth_ = 0;
    IntRect extent_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
