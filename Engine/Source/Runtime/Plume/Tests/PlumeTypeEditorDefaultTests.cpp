#include <Base/InitializerList.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Plume/PlumeTypeEditorDefault.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// PU8g2 타입 편집기 기본값 시험이다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.9절 PUD340·9.19.11절 "등록·자산·기본값"): color (1,1,1,1), quat (0,0,0,1), matrix 단위,
// 나머지 데이터셋 타입(float·half·vector·position·int·bool·id·randInfo·enum)은 모든 byte 0, 그래프
// 전용·double·객체·모르는 타입은 InvalidArgument(out 빔), IsZero 판정.
namespace plume_type_editor_default_tests_file {

using namespace rocks;

namespace {

constexpr float EditorOne = 1.0f;
constexpr usize EditorQuatW = 3;
constexpr usize EditorMatrixSide = 4;
constexpr uint32 EditorUnknownType = 9999;
constexpr uint8 EditorStale = 0xAB;

Allocator& EditorAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

float FloatAt(const Array<uint8>& bytes, usize offset) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, bytes.Data() + offset, sizeof(value));
    return value;
}

// type의 기본값이 layout 크기이고 float 성분 index마다 expected(index)이며 나머지 byte가 0인가.
template <typename Expected>
bool DefaultIs(PlumeTypeId type, Expected expected) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    Array<uint8> bytes(EditorAllocator());
    if (layout == nullptr || !PlumeTypeEditorDefaultBytes(type, bytes) ||
        bytes.Size() != layout->valueBytes) {
        return false;
    }

    Array<uint8> rest(EditorAllocator());
    if (!rest.TryAppend(bytes.View())) {
        return false;
    }

    const Span<const uint16> floats = layout->floatOffsets;
    for (usize index = 0; index < floats.Size(); ++index) {
        if (FloatAt(bytes, floats[index]) != expected(index)) {
            return false;
        }

        platform::MemoryZero(rest.Data() + floats[index], sizeof(float));
    }

    for (const uint8 value : rest) {
        if (value != 0) {
            return false;
        }
    }

    return true;
}

bool AllZero(PlumeTypeId type) noexcept {
    return DefaultIs(type, [](usize) noexcept { return 0.0f; });
}

} // namespace

TEST(Plume_TypeEditorDefaultSpecial) {
    // color는 성분 넷이 1, quat는 w만 1, matrix는 대각만 1이다(UE FLinearColor::White·
    // FQuat4f::Identity·FMatrix44f::Identity).
    CHECK(DefaultIs(PlumeTypes::Color, [](usize) noexcept { return EditorOne; }));
    CHECK(DefaultIs(PlumeTypes::Quat,
                    [](usize index) noexcept { return index == EditorQuatW ? EditorOne : 0.0f; }));
    CHECK(DefaultIs(PlumeTypes::Matrix, [](usize index) noexcept {
        return index / EditorMatrixSide == index % EditorMatrixSide ? EditorOne : 0.0f;
    }));
    CHECK(!PlumeTypeEditorDefaultIsZero(PlumeTypes::Color));
    CHECK(!PlumeTypeEditorDefaultIsZero(PlumeTypes::Quat));
    CHECK(!PlumeTypeEditorDefaultIsZero(PlumeTypes::Matrix));
}

TEST(Plume_TypeEditorDefaultZero) {
    // 나머지 내장 데이터셋 타입과 사용자 enum은 모든 byte 0이다.
    for (const PlumeTypeId type :
         {PlumeTypes::Float, PlumeTypes::Half, PlumeTypes::Vec2, PlumeTypes::Vec3, PlumeTypes::Vec4,
          PlumeTypes::HalfVec2, PlumeTypes::HalfVec3, PlumeTypes::HalfVec4, PlumeTypes::Position,
          PlumeTypes::Int, PlumeTypes::Bool, PlumeTypes::Id, PlumeTypes::RandInfo}) {
        CHECK(AllZero(type));
        CHECK(PlumeTypeEditorDefaultIsZero(type));
    }

    const PlumeEnumValue values[] = {{"First", 1}, {"Second", 2}};
    auto registered = PlumeTypeRegistry::RegisterEnum("PlumeTestEditorDefaultEnum", values);
    REQUIRE(static_cast<bool>(registered));
    CHECK(AllZero(registered.Value()));
    CHECK(PlumeTypeEditorDefaultIsZero(registered.Value()));
}

TEST(Plume_TypeEditorDefaultInvalid) {
    // 데이터셋 타입이 아니면(그래프 전용·double·객체·포트·모르는 번호) InvalidArgument이고 out은
    // 빈다(double은 Double 분류라 데이터셋 타입이 아니다).
    for (const PlumeTypeId type :
         {PlumeTypes::ParameterMap, PlumeTypes::Wildcard, PlumeTypes::Double, PlumeTypes::Object,
          PlumeTypes::DataPort, PlumeTypeId{EditorUnknownType}}) {
        Array<uint8> bytes(EditorAllocator());
        REQUIRE(static_cast<bool>(bytes.TryPushBack(EditorStale)));
        auto made = PlumeTypeEditorDefaultBytes(type, bytes);
        CHECK(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(bytes.IsEmpty());
    }

    // 앞 내용은 지우고 새로 쓴다.
    Array<uint8> bytes(EditorAllocator());
    REQUIRE(static_cast<bool>(bytes.TryPushBack(EditorStale)));
    REQUIRE(static_cast<bool>(PlumeTypeEditorDefaultBytes(PlumeTypes::Float, bytes)));
    REQUIRE(bytes.Size() == sizeof(float));
    CHECK(FloatAt(bytes, 0) == 0.0f);
}

} // namespace plume_type_editor_default_tests_file
