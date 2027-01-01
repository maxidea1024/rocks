#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialParameterCopy.h>
#include <MaterialSchema/MaterialParameterInfo.generated.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <TestSupport/Test.h>

// 파라미터 표 복사 시험이다(Docs/Design/UiToolkit 41.12절 b4 1·2항): 깊은 복사(키의 호출
// 경로까지)와 할당 없는 값 묶음 복사·적용, 그리고 값 묶음이 따라가야 하는 리플렉션 필드 목록.
using namespace rocks;
using namespace rocks::material;

namespace material_parameter_copy_tests_file {

StringView FieldText(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

bool MakeTable(Allocator& allocator, Array<MaterialParameterInfo>& table) noexcept {
    for (uint64 index = 0; index < 2; ++index) {
        if (!table.TryEmplaceBack(allocator)) {
            return false;
        }

        MaterialParameterInfo& parameter = table.Last();
        parameter.key.parameterId = Guid{0x10 + index, 1};
        parameter.key.scope.kind = ParameterScopeKind::FunctionCall;
        if (!parameter.key.scope.callPath.TryPushBack(Guid{0x80 + index, 2})) {
            return false;
        }

        parameter.type =
            index == 0 ? MaterialParameterType::Scalar : MaterialParameterType::Texture;
        parameter.defaults[0] = 1.5 + static_cast<double>(index);
        parameter.texture = index == 0 ? NoMaterialReference : 3;
    }

    return true;
}

// 깊은 복사: 순서·값·키의 호출 경로가 같고, 원본을 바꿔도 사본은 그대로다.
TEST(MaterialSchema_ParameterCopyDeep) {
    SystemAllocator allocator;
    Array<MaterialParameterInfo> table(allocator);
    REQUIRE(MakeTable(allocator, table));
    auto copy = TryCopyMaterialParameters(table.View(), allocator);
    REQUIRE(copy);
    REQUIRE(copy.Value().Size() == 2);
    CHECK(CompareParameterKeys(copy.Value()[1].key, table[1].key) == 0);
    CHECK(copy.Value()[1].texture == 3 && copy.Value()[0].defaults[0] == 1.5);

    table[1].key.scope.callPath[0] = Guid{0x99, 9};
    table[0].defaults[0] = 7.0;
    CHECK(copy.Value()[1].key.scope.callPath[0] == (Guid{0x81, 2}));
    CHECK(copy.Value()[0].defaults[0] == 1.5);
    CHECK(copy.Value()[1].key.scope.callPath.Data() != table[1].key.scope.callPath.Data());
}

// 값 묶음: 번호마다 defaults·texture만 오가고 키·종류는 그대로다. 길이가 다르면 InvalidArgument이고
// 아무것도 바꾸지 않는다.
TEST(MaterialSchema_ParameterValues) {
    SystemAllocator allocator;
    Array<MaterialParameterInfo> table(allocator);
    REQUIRE(MakeTable(allocator, table));
    MaterialParameterValue values[2];
    REQUIRE(CopyMaterialParameterValues(table.View(), Span<MaterialParameterValue>(values)));
    CHECK(values[0].values[0] == 1.5 && values[1].texture == 3);

    values[0].values[0] = 4.0;
    values[1].texture = NoMaterialReference;
    Array<MaterialParameterInfo> target(allocator);
    REQUIRE(MakeTable(allocator, target));
    REQUIRE(
        ApplyMaterialParameterValues(Span<const MaterialParameterValue>(values), target.View()));
    CHECK(target[0].defaults[0] == 4.0 && target[1].texture == NoMaterialReference);
    CHECK(target[1].type == MaterialParameterType::Texture);

    auto shortValues =
        ApplyMaterialParameterValues(Span<const MaterialParameterValue>(values, 1), target.View());
    REQUIRE(!shortValues);
    CHECK(shortValues.Error() == ErrorCode::InvalidArgument);
    CHECK(target[0].defaults[0] == 4.0);
    auto shortCopy =
        CopyMaterialParameterValues(table.View(), Span<MaterialParameterValue>(values, 1));
    REQUIRE(!shortCopy);
    CHECK(shortCopy.Error() == ErrorCode::InvalidArgument);
}

// MaterialParameterInfo에 필드가 늘면 MaterialParameterValue(실행 중 바뀌는 칸)도 따라갈지 정해야
// 한다 — 필드 목록이 바뀌면 이 시험이 알린다.
TEST(MaterialSchema_ParameterValueFieldsFollowInfo) {
    const TypeSchema& schema = GeneratedType<MaterialParameterInfo>::Schema();
    // defaultOwner(기본값을 담은 에셋)와 isFont(글꼴 파라미터인가)는 실행 중 바뀌지 않아 따라가지
    // 않는다.
    const StringView expected[] = {"key",      "name",    "type",         "primitiveDataIndex",
                                   "defaults", "texture", "defaultOwner", "isFont"};
    // 스키마 필드 순서는 선언 순서가 아니다(안정 id 순) — 이름 집합으로 본다.
    REQUIRE(schema.fields.Size() == sizeof(expected) / sizeof(expected[0]));
    for (const StringView name : expected) {
        bool found = false;
        for (const FieldSchema& field : schema.fields) {
            found = found || FieldText(field.name) == name;
        }

        CHECK(found);
    }
}

} // namespace material_parameter_copy_tests_file
