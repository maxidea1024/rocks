#include "../Private/Instances/MaterialInstanceCreation.h"
#include "../Private/Instances/MaterialInstanceRow.h"
#include "../Private/Layers/MaterialLayerChildValues.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// 레이어의 Save Child가 함수 인스턴스로 옮길 값의 시험이다(Docs/Design/MaterialEditor 15.8절).
#if ROCKS_WITH_EDITOR_DATA

namespace material_layer_child_values_tests_file {

using namespace rocks;
using editor::MaterialInstanceRow;
using editor::MaterialParameterAssignment;
using material::MaterialParameterType;
using material::ParameterScopeKind;

namespace {

constexpr Guid MossLayer{0x61, 1};
constexpr Guid OtherLayer{0x61, 2};
constexpr Guid CallNode{0x61, 3};
constexpr AssetId Owner{Guid{0x61, 4}};
constexpr uint64 ParameterHigh = 0x62;

struct RowSpec {
    uint64 id = 0;
    MaterialParameterType type = MaterialParameterType::Scalar;
    ParameterScopeKind kind = ParameterScopeKind::Layer;
    Guid layer = MossLayer;
    bool isInCall = false;
    bool isOverridden = true;
};

bool AddRow(Array<MaterialInstanceRow>& rows, const RowSpec& spec) noexcept {
    MaterialInstanceRow row(rows.GetAllocator());
    row.parameter.type = spec.type;
    row.parameter.key.ownerAssetId = Owner;
    row.parameter.key.parameterId = Guid{ParameterHigh, spec.id};
    row.parameter.key.scope.kind = spec.kind;
    row.parameter.key.scope.layer = spec.layer;
    row.own.isOverridden = spec.isOverridden;
    row.own.value.numbers[0] = static_cast<double>(spec.id);
    return (!spec.isInCall || row.parameter.key.scope.callPath.TryPushBack(CallNode)) &&
           rows.TryPushBack(Move(row));
}

} // namespace

// 그 자리에서 덮은 것만 옮긴다. 레이어 id는 버리고 함수 안의 호출 경로는 남긴다. static 값은
// 경로도 버린다.
TEST(MaterialLayerChildValues_RewritesTheKeys) {
    SystemAllocator allocator;
    Array<MaterialInstanceRow> rows(allocator);
    REQUIRE(AddRow(rows, {.id = 1}));
    REQUIRE(AddRow(rows, {.id = 2, .isInCall = true}));
    REQUIRE(AddRow(rows, {.id = 3, .type = MaterialParameterType::StaticSwitch, .isInCall = true}));
    REQUIRE(AddRow(rows, {.id = 4, .isOverridden = false}));
    REQUIRE(AddRow(rows, {.id = 5, .kind = ParameterScopeKind::LayerBlend}));
    REQUIRE(AddRow(rows, {.id = 6, .layer = OtherLayer}));
    REQUIRE(AddRow(rows, {.id = 7, .kind = ParameterScopeKind::Global, .layer = {}}));
    REQUIRE(AddRow(rows, {.id = 8, .type = MaterialParameterType::DynamicBool}));

    Array<MaterialParameterAssignment> values(allocator);
    REQUIRE(editor::CollectMaterialLayerChildValues(
        rows.View(), {ParameterScopeKind::Layer, MossLayer}, values));
    REQUIRE(values.Size() == 3);
    for (usize index = 0; index < values.Size(); ++index) {
        const material::ParameterKey& key = values[index].parameter.key;
        CHECK(key.ownerAssetId == Owner);
        CHECK(key.parameterId == Guid(ParameterHigh, index + 1));
        CHECK(key.scope.layer == Guid{});
        CHECK(values[index].value.numbers[0] == static_cast<double>(index + 1));
    }

    CHECK(values[0].parameter.key.scope.kind == ParameterScopeKind::Global);
    CHECK(values[1].parameter.key.scope.kind == ParameterScopeKind::FunctionCall);
    REQUIRE(values[1].parameter.key.scope.callPath.Size() == 1);
    CHECK(values[1].parameter.key.scope.callPath[0] == CallNode);
    CHECK(values[2].parameter.type == MaterialParameterType::StaticSwitch);
    CHECK(values[2].parameter.key.scope.kind == ParameterScopeKind::Global);
    CHECK(values[2].parameter.key.scope.callPath.IsEmpty());

    // 뒤에 붙인다.
    REQUIRE(editor::CollectMaterialLayerChildValues(
        rows.View(), {ParameterScopeKind::LayerBlend, MossLayer}, values));
    REQUIRE(values.Size() == 4);
    CHECK(values[3].parameter.key.parameterId == Guid(ParameterHigh, 5));
}

} // namespace material_layer_child_values_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
