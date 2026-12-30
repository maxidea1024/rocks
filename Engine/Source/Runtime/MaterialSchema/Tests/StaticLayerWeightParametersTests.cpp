#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <MaterialSchema/ParameterKey.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <TestSupport/Test.h>

// 칠 layer weight가 만드는 파라미터의 이름과 키 시험이다(Docs/Design/Terrain 14.6.2절). 번역기와
// 지형 런타임이 이 값을 따로 계산하고, 쿠킹한 머티리얼과 저장한 instance에 남으므로 id를 값으로
// 고정한다.
using namespace rocks;
using namespace rocks::material;

namespace static_layer_weight_parameters_tests_file {

// 이름의 BLAKE3 앞 16 byte다. 바뀌면 이미 쿠킹한 지형 머티리얼에 값을 넣지 못한다.
constexpr Guid FirstWeightmapId{0x08528481dbf877f2ull, 0x6c00cf13f794989full};
constexpr Guid LaterWeightmapId{0xf478e9e462a3f837ull, 0x91bf27c736f9434full};
constexpr Guid GrassMaskId{0x1d9b87fe946e6df8ull, 0x2c105a823afaf49dull};
constexpr uint32 LaterWeightmap = 12;

TEST(MaterialSchema_LayerWeightParameterNames) {
    SystemAllocator allocator;
    String name(allocator);
    REQUIRE(MakeWeightmapParameterName(0, name));
    CHECK(name.View() == StringView("Weightmap0"));
    CHECK(GeneratedParameterId(name.View()) == FirstWeightmapId);
    REQUIRE(MakeWeightmapParameterName(LaterWeightmap, name));
    CHECK(name.View() == StringView("Weightmap12"));
    CHECK(GeneratedParameterId(name.View()) == LaterWeightmapId);

    // 대소문자만 다른 layer는 같은 파라미터다.
    REQUIRE(MakeLayerMaskParameterName("Grass", name));
    CHECK(name.View() == StringView("LayerMask_grass"));
    CHECK(GeneratedParameterId(name.View()) == GrassMaskId);
    REQUIRE(MakeLayerMaskParameterName("gRASS", name));
    CHECK(name.View() == StringView("LayerMask_grass"));
    CHECK(MakeLayerMaskParameterName(StringView(), name).Error() == ErrorCode::InvalidArgument);
}

// ASCII 대문자만 접는다. 그 밖의 글자는 byte 그대로다.
TEST(MaterialSchema_LayerNameFolding) {
    SystemAllocator allocator;
    String name(allocator);
    REQUIRE(FoldLayerName("AZaz_09[@`{ 풀", name));
    CHECK(name.View() == StringView("azaz_09[@`{ 풀"));
    REQUIRE(FoldLayerName("젖은Grass흙", name));
    CHECK(name.View() == StringView("젖은grass흙"));
    REQUIRE(FoldLayerName(StringView(), name));
    CHECK(name.IsEmpty());
}

// 키는 이전 내용과 무관하게 전역 키다.
TEST(MaterialSchema_LayerWeightParameterKey) {
    SystemAllocator allocator;
    ParameterKey key(allocator);
    key.scope.kind = ParameterScopeKind::FunctionCall;
    key.scope.layer = Guid{1, 2};
    REQUIRE(key.scope.callPath.TryPushBack(Guid{3, 4}));
    MakeGeneratedParameterKey("LayerMask_grass", key);
    CHECK(key.ownerAssetId == GeneratedMaterialParameterOwner);
    CHECK(key.parameterId == GrassMaskId);
    CHECK(key.scope.kind == ParameterScopeKind::Global);
    CHECK(key.scope.layer == Guid{});
    CHECK(key.scope.callPath.IsEmpty());
}

// 노드 없이 번역이 읽는 정적 스위치는 weightmap 좌표의 배치 하나다.
TEST(MaterialSchema_GeneratedStaticSwitches) {
    CHECK(IsGeneratedStaticSwitch(GeneratedParameterId(WeightmapUvScaleBiasParameterName)));
    CHECK(!IsGeneratedStaticSwitch(FirstWeightmapId) && !IsGeneratedStaticSwitch(Guid{}));
}

} // namespace static_layer_weight_parameters_tests_file
