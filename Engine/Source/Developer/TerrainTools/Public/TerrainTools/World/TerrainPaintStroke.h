#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Paint/TerrainPaintTool.h>
#include <TerrainTools/World/TerrainPaintRules.h>

namespace rocks {

class TerrainChangeSink;
class TerrainLayerWeights;
class TerrainPaintStart;
class TerrainWorldEdit;
class World;
struct TerrainPaintValues;
struct TerrainSculptValues;
struct TerrainStrokeBrush;
struct TerrainStrokeValues;

// 칠하기 도구를 누른 채 끄는 동작 하나다(Docs/Design/Terrain 8.10.2절 — UE
// FLandscapeToolStrokePaint 와 weight를 고치는 Smooth, Flatten, Noise). World에 놓인 지형의 edit
// layer 하나에서 칠 layer의 weight를 고친다.
//
// 바꾼 값은 sink가 기록하고 병합은 예약만 한다. 병합 처리와 undo 묶음은 부르는 쪽이 한다.
//
// 사용 예:
//   TerrainPaintStroke stroke(TerrainPaintTool::Paint, terrainGuid, layerGuid, grass);
//   auto kept = stroke.SetPeers(peers.View());          // CollectTerrainBlendPeers
//   const TerrainBrushPosition pressed[] = {{Vec2d(120.5, 64.0)}};
//   auto changed = stroke.Apply(world, shared, paint, TerrainStrokeBrush{}, pressed,
//                               paint.IsExclusive(isCtrlDown), sink);
//
// 게임 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainPaintStroke final {
public:
    TerrainPaintStroke(TerrainPaintTool tool, const Guid& terrainGuid, const Guid& layerGuid,
                       const AssetId& layerInfo) noexcept;
    ~TerrainPaintStroke() noexcept;

    TerrainPaintStroke(const TerrainPaintStroke&) = delete;
    TerrainPaintStroke& operator=(const TerrainPaintStroke&) = delete;

    // 프로젝트 설정의 값이다. 처음 적용하기 전에 정한다.
    void SetRules(const TerrainPaintRules& rules) noexcept {
        rules_ = rules;
    }

    // Paint가 배타로 칠할 때 함께 내릴 칠 layer다(CollectTerrainBlendPeers). 처음 적용하기 전에
    // 정한다. 오류: 할당 실패(비어 있게 된다).
    Result<void> SetPeers(Span<const AssetId> layers) noexcept;

    // positions에 한 번 적용한다. 마지막 자리의 isInverted면 Paint가 고른 layer를 내리고 peers는
    // 그대로 둔다. 세기에는 마지막 자리의 펜 압력을 곱한다. shared에서는 붓 모양, 선택 영역, 잡음,
    // 평균 반경, Flatten 방식을 쓴다. isExclusive는 Paint만 본다. 결과는 달라진 정점의 사각형(max는
    // 들지 않는다)이고, 달라진 것이 없으면 비어 있으며 기록과 예약도 없다.
    // paint.restriction이 막은 component의 정점은 그대로다. 오류:
    // - 유한하지 않은 자리, 유효하지 않은 설정이나 붓, null layerInfo InvalidArgument
    // - World의 다른 편집이 진행 중이면 Busy
    // - 지형, 주인, layer가 없으면 NotFound
    // - 고칠 수 없는 layer PermissionDenied(까닭은 CheckTerrainToolLayer)
    // - 할당 실패 OutOfMemory
    // - 읽기, 기록, 허용 목록, 예약의 오류(Error 로그)
    // 쓰기 시작한 뒤의 실패는 일부를 바꿨을 수 있으므로 부르는 쪽이 기록을 되돌린다.
    Result<IntRect> Apply(World& world, const TerrainSculptValues& shared,
                          const TerrainPaintValues& paint, const TerrainStrokeBrush& brush,
                          Span<const TerrainBrushPosition> positions, bool isExclusive,
                          TerrainChangeSink& sink) noexcept;

    // 같은 인자의 Apply가 고칠 수 있는 정점을 가진 component를 행 우선 순서로 out에 담는다(먼저
    // 비운다). 칠 제한과 layer는 보지 않는다. 오류는 TerrainHoleStroke::FindComponents와 같다.
    Result<void> FindComponents(World& world, const TerrainSculptValues& shared,
                                const TerrainPaintValues& paint, const TerrainStrokeBrush& brush,
                                Span<const TerrainBrushPosition> positions,
                                Array<ObjectHandle>& out) const noexcept;

private:
    // 도구 세기와 펜 압력으로 구한 한 적용의 세기다.
    struct Strength {
        // 설정의 지수를 준 세기다.
        float curved = 0.0f;
        // 지수를 주지 않은 세기다. 목표 값을 쓰는 잡음만 쓴다.
        float plain = 0.0f;
    };

    Result<IntRect> ApplyBrush(World& world, const TerrainSculptValues& shared,
                               const TerrainPaintValues& paint, const TerrainStrokeValues& stroke,
                               Span<const TerrainBrushPosition> positions, bool isExclusive,
                               TerrainChangeSink& sink) noexcept;
    // Paint다. layers의 첫 칸이 고른 layer이고 나머지는 peers_다.
    Result<void> Paint(const TerrainPaintValues& paint, const TerrainStrokeValues& stroke,
                       float strength, bool isLowering, Span<TerrainLayerWeights> layers) noexcept;
    // Smooth, Flatten, Noise다. 결과는 고쳤는지다. Flatten이 읽을 자리가 없으면 거짓이다.
    Result<bool> Reshape(const TerrainWorldEdit& edit, const TerrainSculptValues& shared,
                         const TerrainPaintValues& paint, const TerrainStrokeValues& stroke,
                         const Strength& strength, const Vec2d& pressed,
                         TerrainLayerWeights& weights) noexcept;
    // 누른 자리의 weight를 기준으로 정한다. 읽을 자리가 없으면 거짓이다.
    Result<bool> PrepareFlatten(const TerrainWorldEdit& edit, const TerrainStrokeValues& stroke,
                                const Vec2d& pressed) noexcept;

    TerrainPaintTool tool_ = TerrainPaintTool::Paint;
    Guid terrainGuid_{};
    Guid layerGuid_{};
    AssetId layerInfo_;
    TerrainPaintRules rules_;
    Array<AssetId> peers_{TerrainAllocator()};
    // 고른 layer와 peers_의 시작 값이다. 느린 시작을 쓸 때만 채운다.
    Array<UniquePtr<TerrainPaintStart>> starts_{TerrainAllocator()};
    // Flatten이 처음 적용할 때 읽은 weight다.
    Optional<uint8> flatten_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
