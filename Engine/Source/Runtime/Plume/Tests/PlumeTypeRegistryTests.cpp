#include <Base/InitializerList.h>

#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// PU2 타입 등록표 시험이다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.1·5.8.1·5.8.4절): 내장
// 타입 layout 표, 사용자 enum·struct 등록(펼침·offset), 같은 정의 재등록, 다른 정의·금지 성분 거부.
// 등록표는 프로세스에 하나라 시험마다 다른 타입 이름을 쓴다.
namespace plume_type_registry_tests_file {

using namespace rocks;

namespace {

struct BuiltinExpectation {
    PlumeTypeId type;
    const char* name;
    PlumeTypeClass typeClass;
    uint32 valueBytes;
    usize floats;
    usize ints;
    usize halves;
};

constexpr BuiltinExpectation BuiltinTable[] = {
    {PlumeTypes::Float, "float", PlumeTypeClass::Numeric, 4, 1, 0, 0},
    {PlumeTypes::Half, "half", PlumeTypeClass::Numeric, 2, 0, 0, 1},
    {PlumeTypes::Vec2, "vec2", PlumeTypeClass::Numeric, 8, 2, 0, 0},
    {PlumeTypes::Vec3, "vec3", PlumeTypeClass::Numeric, 12, 3, 0, 0},
    {PlumeTypes::Vec4, "vec4", PlumeTypeClass::Numeric, 16, 4, 0, 0},
    {PlumeTypes::HalfVec2, "halfVec2", PlumeTypeClass::Numeric, 4, 0, 0, 2},
    {PlumeTypes::HalfVec3, "halfVec3", PlumeTypeClass::Numeric, 6, 0, 0, 3},
    {PlumeTypes::HalfVec4, "halfVec4", PlumeTypeClass::Numeric, 8, 0, 0, 4},
    {PlumeTypes::Color, "color", PlumeTypeClass::Numeric, 16, 4, 0, 0},
    {PlumeTypes::Quat, "quat", PlumeTypeClass::Numeric, 16, 4, 0, 0},
    {PlumeTypes::Matrix, "matrix", PlumeTypeClass::Numeric, 64, 16, 0, 0},
    {PlumeTypes::Position, "position", PlumeTypeClass::Numeric, 12, 3, 0, 0},
    {PlumeTypes::Int, "int", PlumeTypeClass::Numeric, 4, 0, 1, 0},
    {PlumeTypes::Bool, "bool", PlumeTypeClass::Numeric, 4, 0, 1, 0},
    {PlumeTypes::Id, "id", PlumeTypeClass::Numeric, 8, 0, 2, 0},
    {PlumeTypes::RandInfo, "randInfo", PlumeTypeClass::Numeric, 12, 0, 3, 0},
    {PlumeTypes::Double, "double", PlumeTypeClass::Double, 8, 0, 0, 0},
    {PlumeTypes::Object, "object", PlumeTypeClass::Object, 0, 0, 0, 0},
    {PlumeTypes::Material, "material", PlumeTypeClass::Object, 0, 0, 0, 0},
    {PlumeTypes::StaticMesh, "staticMesh", PlumeTypeClass::Object, 0, 0, 0, 0},
    {PlumeTypes::Texture, "texture", PlumeTypeClass::Object, 0, 0, 0, 0},
    {PlumeTypes::RenderTarget, "renderTarget", PlumeTypeClass::Object, 0, 0, 0, 0},
    {PlumeTypes::DataPort, "dataPort", PlumeTypeClass::DataPort, 0, 0, 0, 0},
    {PlumeTypes::ParameterMap, "parameterMap", PlumeTypeClass::GraphOnly, 0, 0, 0, 0},
    {PlumeTypes::GenericNumeric, "genericNumeric", PlumeTypeClass::GraphOnly, 0, 0, 0, 0},
    {PlumeTypes::Wildcard, "wildcard", PlumeTypeClass::GraphOnly, 0, 0, 0, 0},
};

template <usize Count>
bool SameOffsets(Span<const uint16> actual, const uint16 (&expected)[Count]) noexcept {
    if (actual.Size() != Count) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(Plume_BuiltinTypeLayouts) {
    CHECK(sizeof(BuiltinTable) / sizeof(BuiltinTable[0]) == PlumeTypes::BuiltinCount);
    for (const BuiltinExpectation& expected : BuiltinTable) {
        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(expected.type);
        REQUIRE(layout != nullptr);
        CHECK(PlumeTypeRegistry::Name(expected.type) == StringView(expected.name));
        CHECK(layout->typeClass == expected.typeClass);
        CHECK(layout->valueBytes == expected.valueBytes);
        CHECK(layout->floatOffsets.Size() == expected.floats);
        CHECK(layout->int32Offsets.Size() == expected.ints);
        CHECK(layout->halfOffsets.Size() == expected.halves);
        auto found = PlumeTypeRegistry::Find(expected.name);
        REQUIRE(static_cast<bool>(found));
        CHECK(found.Value() == expected.type);
    }

    CHECK(SameOffsets(PlumeTypeRegistry::Layout(PlumeTypes::Vec3)->floatOffsets, {0, 4, 8}));
    CHECK(SameOffsets(PlumeTypeRegistry::Layout(PlumeTypes::HalfVec3)->halfOffsets, {0, 2, 4}));
    CHECK(SameOffsets(PlumeTypeRegistry::Layout(PlumeTypes::Id)->int32Offsets, {0, 4}));
    CHECK(PlumeTypeRegistry::Layout(PlumeTypes::Float)->IsDataSetType());
    CHECK(!PlumeTypeRegistry::Layout(PlumeTypes::Double)->IsDataSetType());
    CHECK(PlumeTypeRegistry::Layout(PlumeTypes::Double)->IsStoreType());
    CHECK(!PlumeTypeRegistry::Layout(PlumeTypes::Wildcard)->IsStoreType());
    CHECK(PlumeTypeRegistry::Layout(PlumeTypeId{}) == nullptr);
    CHECK(PlumeTypeRegistry::Layout(PlumeTypeId{PlumeTypes::BuiltinCount + 1}) == nullptr);
    CHECK(PlumeTypeRegistry::Layout(PlumeTypeId{PlumeTypes::FirstUserId + 4000}) == nullptr);
    CHECK(PlumeTypeRegistry::Name(PlumeTypeId{}).IsEmpty());
    // 이름 비교는 ASCII 대소문자를 무시한다.
    auto upper = PlumeTypeRegistry::Find("VEC3");
    REQUIRE(static_cast<bool>(upper));
    CHECK(upper.Value() == PlumeTypes::Vec3);
    CHECK(PlumeTypeRegistry::Find("NoSuchPlumeType").Error() == ErrorCode::NotFound);
}

TEST(Plume_RegisterEnum) {
    const PlumeEnumValue values[] = {{"Off", 0}, {"Low", 1}, {"High", 7}};
    auto registered = PlumeTypeRegistry::RegisterEnum("PlumeTestQuality", values);
    REQUIRE(static_cast<bool>(registered));
    const PlumeTypeId type = registered.Value();
    CHECK(type.value >= PlumeTypes::FirstUserId);
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    REQUIRE(layout != nullptr);
    CHECK(layout->typeClass == PlumeTypeClass::Enum);
    CHECK(layout->valueBytes == 4);
    CHECK(SameOffsets(layout->int32Offsets, {0}));
    CHECK(layout->IsDataSetType());
    const Span<const PlumeEnumValue> stored = PlumeTypeRegistry::EnumValues(type);
    REQUIRE(stored.Size() == 3);
    CHECK(stored[2].name == StringView("High"));
    CHECK(stored[2].value == 7);
    CHECK(PlumeTypeRegistry::StructMembers(type).IsEmpty());
    // 등록표는 이름 사본을 가진다(호출자 문자열과 다른 주소).
    CHECK(stored[0].name.Data() != values[0].name.Data());

    auto again = PlumeTypeRegistry::RegisterEnum("plumetestquality", values);
    REQUIRE(static_cast<bool>(again));
    CHECK(again.Value() == type);
    // 값 이름 비교도 ASCII 대소문자를 무시한다.
    const PlumeEnumValue recased[] = {{"OFF", 0}, {"low", 1}, {"HIGH", 7}};
    auto recasedAgain = PlumeTypeRegistry::RegisterEnum("PlumeTestQuality", recased);
    REQUIRE(static_cast<bool>(recasedAgain));
    CHECK(recasedAgain.Value() == type);
    const PlumeEnumValue changed[] = {{"Off", 0}, {"Low", 2}, {"High", 7}};
    CHECK(PlumeTypeRegistry::RegisterEnum("PlumeTestQuality", changed).Error() ==
          ErrorCode::AlreadyExists);
    // 숨김 마커도 정의다(UE UMETA(Hidden)) — 다르면 다른 정의다.
    CHECK(!stored[0].hidden);
    const PlumeEnumValue hidden[] = {{"Off", 0}, {"Low", 1}, {"High", 7, true}};
    CHECK(PlumeTypeRegistry::RegisterEnum("PlumeTestQuality", hidden).Error() ==
          ErrorCode::AlreadyExists);
    auto hiddenType = PlumeTypeRegistry::RegisterEnum("PlumeTestHiddenQuality", hidden);
    REQUIRE(static_cast<bool>(hiddenType));
    CHECK(PlumeTypeRegistry::EnumValues(hiddenType.Value())[2].hidden);
    CHECK(!PlumeTypeRegistry::EnumValues(hiddenType.Value())[1].hidden);
    CHECK(PlumeTypeRegistry::RegisterEnum("float", values).Error() == ErrorCode::AlreadyExists);
    CHECK(PlumeTypeRegistry::RegisterEnum("", values).Error() == ErrorCode::InvalidArgument);
    CHECK(PlumeTypeRegistry::RegisterEnum("PlumeTestEmptyEnum", Span<const PlumeEnumValue>())
              .Error() == ErrorCode::InvalidArgument);
    const PlumeEnumValue duplicate[] = {{"Same", 0}, {"SAME", 1}};
    CHECK(PlumeTypeRegistry::RegisterEnum("PlumeTestDuplicateEnum", duplicate).Error() ==
          ErrorCode::InvalidArgument);
    const PlumeEnumValue unnamed[] = {{"", 0}};
    CHECK(PlumeTypeRegistry::RegisterEnum("PlumeTestUnnamedEnum", unnamed).Error() ==
          ErrorCode::InvalidArgument);
    auto found = PlumeTypeRegistry::Find("PLUMETESTQUALITY");
    REQUIRE(static_cast<bool>(found));
    CHECK(found.Value() == type);
}

TEST(Plume_RegisterStructFlattensMembers) {
    const PlumeStructMember hitMembers[] = {{"Position", PlumeTypes::Position},
                                            {"Normal", PlumeTypes::Vec3},
                                            {"Size", PlumeTypes::Half},
                                            {"Flags", PlumeTypes::Int}};
    auto hit = PlumeTypeRegistry::RegisterStruct("PlumeTestHit", hitMembers);
    REQUIRE(static_cast<bool>(hit));
    const PlumeTypeLayout* hitLayout = PlumeTypeRegistry::Layout(hit.Value());
    REQUIRE(hitLayout != nullptr);
    CHECK(hitLayout->typeClass == PlumeTypeClass::Struct);
    CHECK(SameOffsets(hitLayout->floatOffsets, {0, 4, 8, 12, 16, 20}));
    CHECK(SameOffsets(hitLayout->halfOffsets, {24}));
    // half(2 byte) 뒤 int는 4 byte 정렬로 28에 놓인다.
    CHECK(SameOffsets(hitLayout->int32Offsets, {28}));
    CHECK(hitLayout->valueBytes == 32);
    CHECK(hitLayout->valueAlignment == 4);
    REQUIRE(PlumeTypeRegistry::StructMembers(hit.Value()).Size() == 4);
    CHECK(PlumeTypeRegistry::StructMembers(hit.Value())[3].name == StringView("Flags"));

    const PlumeEnumValue kinds[] = {{"A", 0}, {"B", 1}};
    auto kind = PlumeTypeRegistry::RegisterEnum("PlumeTestHitKind", kinds);
    REQUIRE(static_cast<bool>(kind));
    const PlumeStructMember outerMembers[] = {{"Scale", PlumeTypes::Float},
                                              {"Hit", hit.Value()},
                                              {"Weight", PlumeTypes::Half},
                                              {"Kind", kind.Value()}};
    auto outer = PlumeTypeRegistry::RegisterStruct("PlumeTestOuter", outerMembers);
    REQUIRE(static_cast<bool>(outer));
    const PlumeTypeLayout* outerLayout = PlumeTypeRegistry::Layout(outer.Value());
    REQUIRE(outerLayout != nullptr);
    CHECK(SameOffsets(outerLayout->floatOffsets, {0, 4, 8, 12, 16, 20, 24}));
    CHECK(SameOffsets(outerLayout->halfOffsets, {28, 36}));
    CHECK(SameOffsets(outerLayout->int32Offsets, {32, 40}));
    CHECK(outerLayout->valueBytes == 44);

    auto again = PlumeTypeRegistry::RegisterStruct("PlumeTestHit", hitMembers);
    REQUIRE(static_cast<bool>(again));
    CHECK(again.Value() == hit.Value());
    const PlumeStructMember recased[] = {{"POSITION", PlumeTypes::Position},
                                         {"normal", PlumeTypes::Vec3},
                                         {"Size", PlumeTypes::Half},
                                         {"FLAGS", PlumeTypes::Int}};
    auto recasedAgain = PlumeTypeRegistry::RegisterStruct("plumetesthit", recased);
    REQUIRE(static_cast<bool>(recasedAgain));
    CHECK(recasedAgain.Value() == hit.Value());
    const PlumeStructMember reordered[] = {{"Normal", PlumeTypes::Vec3},
                                           {"Position", PlumeTypes::Position},
                                           {"Size", PlumeTypes::Half},
                                           {"Flags", PlumeTypes::Int}};
    CHECK(PlumeTypeRegistry::RegisterStruct("PlumeTestHit", reordered).Error() ==
          ErrorCode::AlreadyExists);
    // 같은 이름의 enum이 있으면 struct로 등록할 수 없다.
    CHECK(PlumeTypeRegistry::RegisterStruct("PlumeTestHitKind", hitMembers).Error() ==
          ErrorCode::AlreadyExists);
}

TEST(Plume_RegisterStructClearEachFrame) {
    // clearEachFrame 마커는 같은 정의 판정에 든다: 마커까지 같으면 같은 번호, 마커만 다르면
    // AlreadyExists다. ClearsEachFrame은 마커 있는 struct만 참이다(06.12.23절 PUD124).
    const PlumeStructMember members[] = {{"Count", PlumeTypes::Int}, {"Dt", PlumeTypes::Float}};
    PlumeStructOptions cleared;
    cleared.clearEachFrame = true;
    auto info = PlumeTypeRegistry::RegisterStruct("PlumeTestClearInfo", members, cleared);
    REQUIRE(static_cast<bool>(info));
    CHECK(PlumeTypeRegistry::ClearsEachFrame(info.Value()));
    auto again = PlumeTypeRegistry::RegisterStruct("PlumeTestClearInfo", members, cleared);
    REQUIRE(static_cast<bool>(again));
    CHECK(again.Value() == info.Value());
    CHECK(PlumeTypeRegistry::RegisterStruct("PlumeTestClearInfo", members).Error() ==
          ErrorCode::AlreadyExists);

    auto kept = PlumeTypeRegistry::RegisterStruct("PlumeTestKeptInfo", members);
    REQUIRE(static_cast<bool>(kept));
    CHECK(!PlumeTypeRegistry::ClearsEachFrame(kept.Value()));
    CHECK(PlumeTypeRegistry::RegisterStruct("PlumeTestKeptInfo", members, cleared).Error() ==
          ErrorCode::AlreadyExists);

    const PlumeEnumValue kinds[] = {{"A", 0}};
    auto kind = PlumeTypeRegistry::RegisterEnum("PlumeTestClearKind", kinds);
    REQUIRE(static_cast<bool>(kind));
    CHECK(!PlumeTypeRegistry::ClearsEachFrame(kind.Value()));
    CHECK(!PlumeTypeRegistry::ClearsEachFrame(PlumeTypes::Float));
    CHECK(!PlumeTypeRegistry::ClearsEachFrame(PlumeTypeId{}));
}

TEST(Plume_RegisterStructRejectsForbiddenMembers) {
    for (const PlumeTypeId forbidden :
         {PlumeTypes::Double, PlumeTypes::Object, PlumeTypes::Texture, PlumeTypes::DataPort,
          PlumeTypes::ParameterMap, PlumeTypes::Wildcard, PlumeTypeId{},
          PlumeTypeId{PlumeTypes::FirstUserId + 4000}}) {
        const PlumeStructMember members[] = {{"Good", PlumeTypes::Float}, {"Bad", forbidden}};
        CHECK(PlumeTypeRegistry::RegisterStruct("PlumeTestForbidden", members).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(PlumeTypeRegistry::Find("PlumeTestForbidden").Error() == ErrorCode::NotFound);
    const PlumeStructMember duplicate[] = {{"Value", PlumeTypes::Float},
                                           {"value", PlumeTypes::Int}};
    CHECK(PlumeTypeRegistry::RegisterStruct("PlumeTestDuplicateMembers", duplicate).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlumeTypeRegistry::RegisterStruct("PlumeTestNoMembers", Span<const PlumeStructMember>())
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace plume_type_registry_tests_file
