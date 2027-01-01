// 식물 그래프 에셋과 노드 설정의 시험이다(Docs/Design/Foliage 15.3절, 15.6절): 모듈이 타입을
// 등록하고, 새 에셋의 문서는 비었고, 설정은 쓸 수 있는 범위를 지킨다.
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Nodes/PlantGravitySettings.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.h>
#include <PlantGraph/Nodes/PlantRadiusSettings.h>
#include <PlantGraph/Nodes/PlantRotateBranchesSettings.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraph/PlantGraphModule.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks::test::plant_graph_asset_file {

using namespace rocks::plant;

TEST(PlantGraph_RegistersAnEmptyAsset) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterPlantGraphTypes(registration));
    auto isAsset = types.IsA(ObjectTypeIdOf<PlantGraph>(), ObjectTypeIdOf<Asset>());
    CHECK(isAsset && isAsset.Value());
    // 쿠킹에서 빠지고, 게임 콘텐츠가 참조하면 쿠킹 오류가 되는 표시다.
    CHECK(HasFlag(GeneratedType<PlantGraph>::Schema().flags, TypeFlags::EditorOnly));
    {
        ObjectRegistry objects(allocator, types, {0x504c414e54475250ull, 1});
        auto made =
            objects.NewObject<PlantGraph>(objects.OwnerAccess(), ObjectTypeIdOf<PlantGraph>());
        REQUIRE(made);
#if ROCKS_WITH_EDITOR_DATA
        {
            auto borrowed =
                objects.Resolve<PlantGraph>(objects.OwnerAccess(), made.Value().Handle());
            REQUIRE(borrowed && borrowed.Value().Get());
            const PlantGraph& graph = *borrowed.Value().Get().Value();
            CHECK(graph.document.graphs.IsEmpty() && graph.layout.graphs.IsEmpty());
        }
#endif

        made.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(registration.Unregister().IsOk());
}

TEST(PlantGraph_SettingsKeepTheirRange) {
    PlantGravitySettings gravity;
    CHECK(PlantGravitySettings::Validate(gravity));
    gravity.gravity = 10.5f;
    CHECK(!PlantGravitySettings::Validate(gravity));
    gravity.gravity = 1.0f;
    gravity.direction.x = platform::PlatformMath::QuietNaN<float>();
    CHECK(!PlantGravitySettings::Validate(gravity));

    PlantPointScatterSettings scatter;
    CHECK(PlantPointScatterSettings::Validate(scatter));
    scatter.seedRadius = {2.0f, 1.0f};
    CHECK(!PlantPointScatterSettings::Validate(scatter));
}

TEST(PlantGraph_CurveSettingsCopy) {
    SystemAllocator allocator;
    PlantRotateBranchesSettings rotate(allocator);
    CHECK(PlantRotateBranchesSettings::Validate(rotate));
    CHECK(rotate.plantGradient.Evaluate(0.25f) == 0.25f);
    rotate.rotation = 30.0f;
    rotate.alternate = false;
    REQUIRE(rotate.branchGradient.TryAddKey(0.5f, 3.0f));
    PlantRotateBranchesSettings copy(allocator);
    REQUIRE(copy.TryCopyFrom(rotate));
    CHECK(copy.rotation == 30.0f && !copy.alternate);
    CHECK(copy.branchGradient.IsIdenticalTo(rotate.branchGradient));

    PlantRadiusSettings radius(allocator);
    radius.mode = PlantRadiusMode::SmoothTaper;
    radius.taperTolerance = 5.0f;
    PlantRadiusSettings other(allocator);
    REQUIRE(other.TryCopyFrom(radius));
    CHECK(other.mode == PlantRadiusMode::SmoothTaper && other.taperTolerance == 5.0f);
}

} // namespace rocks::test::plant_graph_asset_file
