#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainComponentOpsTestSupport.h"
#include "../Private/Tools/TerrainToolTarget.h"
#include "TerrainEditorServiceTestSupport.h"

// 지형 편집 도구와 편집 모드 시험이 함께 쓰는 장면이다(Docs/Design/Terrain 7.9.8절): 열린 레벨에
// 병합까지 끝난 3 × 2 지형이 있고, 칸 자리의 ray를 만들어 준다.
namespace rocks::test::terrain_editor::tool_support {

using namespace service_support;
using namespace terrain_component_ops;

inline constexpr int32 ToolSceneCountX = 3;
inline constexpr int32 ToolSceneCountY = 2;
inline constexpr usize ToolSceneCount = 6;
// component 한 변의 길이(cm)와 (0, 0) 칸 모서리다. 지형 가운데가 월드 원점이다.
inline constexpr double ToolSceneCell = 700.0;
inline constexpr double ToolSceneMinX = -0.5 * ToolSceneCountX * ToolSceneCell;
inline constexpr double ToolSceneMinY = -0.5 * ToolSceneCountY * ToolSceneCell;
// 지형보다 높은 ray 시작 높이다.
inline constexpr double ToolSceneRayHeight = 100000.0;

struct ToolScene {
    explicit ToolScene(AssetEnv& env) noexcept : setup(env) {
    }

    // 레벨을 연다. withTerrain이면 지형을 기록 없이 만든다. settings는 World의 설정 문맥이다.
    bool Start(AssetEnv& env, bool withTerrain = true,
               config::ConfigContext* settings = nullptr) noexcept {
        if (!setup.Start(env, withHoleLayer, settings) || !setup.Register() || !setup.OpenLevel()) {
            return false;
        }

        if (withTerrain) {
            guid = AddTerrain();
        }

        auto made = UniquePtr<TerrainToolTarget>::TryMake(TerrainAllocator(), setup.GetWorld(),
                                                          setup.service, setup.History());
        if (!made || (withTerrain && guid == Guid{})) {
            return false;
        }

        target = Move(made.Value());
        target->SetTerrain(guid);
        return true;
    }

    Guid AddTerrain() noexcept {
        auto scope = setup.History().BeginUnrecorded();
        if (!scope) {
            return Guid{};
        }

        World& world = setup.GetWorld();
        // 도구처럼 연 레벨에 둔다. 그래야 편집이 레벨을 수정됨으로 둔다.
        TerrainCreateParams params = PartsParams(ToolSceneCountX, ToolSceneCountY);
        params.level = setup.level.levels->Level();
        if (!withPaintLayers) {
            return CreateTerrain(world, params);
        }

        const auto intern = [&](StringView name) noexcept {
            auto made = world.Objects().Names()->TryIntern(name);
            CHECK(made);
            return made ? made.Value() : Name{};
        };
        const TerrainCreateTargetLayer layers[] = {
            {intern("Grass"), OpsGrass}, {intern("Rock"), OpsRock}, {intern("Bare"), AssetId{}}};
        params.targetLayers = Span<const TerrainCreateTargetLayer>(layers, withBareLayer ? 3 : 2);
        return CreateTerrain(world, params);
    }

    // 높이 무늬를 가진 지형을 만든다.
    static Guid CreateTerrain(World& world, const TerrainCreateParams& params) noexcept {
        Array<uint16> heights(TerrainAllocator());
        return PartsHeights(params.sizing, heights) ? PartsCreate(world, params, heights.View())
                                                    : Guid{};
    }

    // key 칸 안의 월드 자리다. fraction은 칸 안의 비율이다.
    static Vec3d CellPoint(IntVec2 key, Vec2d fraction = Vec2d(0.5, 0.5)) noexcept {
        return Vec3d(ToolSceneMinX + (key.x + fraction.x) * ToolSceneCell,
                     ToolSceneMinY + (key.y + fraction.y) * ToolSceneCell, 0.0);
    }

    // key 칸으로 똑바로 내려가는 ray다.
    static Ray<double> CellRay(IntVec2 key, Vec2d fraction = Vec2d(0.5, 0.5)) noexcept {
        const Vec3d point = CellPoint(key, fraction);
        return Ray<double>{Vec3d(point.x, point.y, ToolSceneRayHeight), Vec3d(0.0, 0.0, -1.0)};
    }

    ObjectHandle Component(IntVec2 key) noexcept {
        return PartsComponent(setup.GetWorld(), guid, key);
    }

    usize ComponentCount() noexcept {
        const TerrainInfo* info = PartsInfo(setup.GetWorld(), guid);
        return info != nullptr ? info->ComponentCount() : 0;
    }

    TerrainSelection& Selection() noexcept {
        return *setup.Subsystem().FindSelection(guid);
    }

    bool IsSelected(IntVec2 key) noexcept {
        return Selection().IsComponentSelected(Component(key));
    }

    ServiceTerrainScene setup;
    // 구멍 layer의 엔진 패키지를 함께 둔다. Start 전에 정한다.
    bool withHoleLayer = false;
    // 지형의 칠 layer 목록에 풀(OpsGrass)과 바위(OpsRock)를 넣는다. withBareLayer면 layer info가
    // 없는 layer "Bare"도 넣는다. AddTerrain 전에 정한다.
    bool withPaintLayers = false;
    bool withBareLayer = false;
    Guid guid{};
    UniquePtr<TerrainToolTarget> target;
};

} // namespace rocks::test::terrain_editor::tool_support

#endif // ROCKS_WITH_EDITOR_DATA
