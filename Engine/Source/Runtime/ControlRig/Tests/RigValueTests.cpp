#include "RigTestHierarchy.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigPinDefault.h>
#include <ControlRig/RigValueComponent.h>
#include <ControlRig/RigValueTraits.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_value_tests_file {

namespace {

constexpr double Nan = platform::PlatformMath::QuietNaN<double>();

struct ValueStorage {
    alignas(MaxRigValueAlignment) uint8 bytes[MaxRigValueSize];

    template <typename T>
    const T& As() const noexcept {
        return *static_cast<const T*>(static_cast<const void*>(bytes));
    }
};

template <typename... Numbers>
bool Reads(RigValueType type, ValueStorage& out, Span<const Name> names,
           Numbers... values) noexcept {
    const double list[] = {static_cast<double>(values)..., 0.0};
    return ReadRigValue(type, Span<const double>(list, sizeof...(values)), names, out.bytes);
}

} // namespace

TEST(RigValue_LayoutsFitTheirTypes) {
    for (uint32 index = 0; index < RigValueTypeCount; ++index) {
        const RigValueLayout layout = RigValueLayoutOf(static_cast<RigValueType>(index));
        // 자세는 상수로 적을 수 없다.
        CHECK(layout.size != 0 && layout.size <= MaxRigValueSize);
        CHECK((layout.numberCount == 0) ==
              (static_cast<RigValueType>(index) == RigValueType::PoseItem));
        CHECK(layout.alignment <= MaxRigValueAlignment && layout.size % layout.alignment == 0);
        CHECK(layout.numberCount <= RigPinDefault::MaxNumbers);
    }

    CHECK(RigValueLayoutOf(static_cast<RigValueType>(RigValueTypeCount)).size == 0);
    CHECK(IsRigValueOf<int32>(RigValueType::Enum) && IsRigValueOf<int32>(RigValueType::Int));
    CHECK(!IsRigValueOf<double>(RigValueType::Int) && !IsRigValueOf<bool>(RigValueType::Enum));
}

// 핀의 기본값을 읽으면 채운 기본값과 같다.
TEST(RigValue_DefaultsMatchThePinDefaults) {
    const Name none;
    for (uint32 index = 0; index < RigValueTypeCount; ++index) {
        const RigValueType type = static_cast<RigValueType>(index);
        const RigPinDefault value = RigPinDefault::Of(type);
        const RigValueLayout layout = RigValueLayoutOf(type);
        ValueStorage filled;
        ValueStorage read;
        platform::MemoryZero(filled.bytes, sizeof(filled.bytes));
        platform::MemoryZero(read.bytes, sizeof(read.bytes));
        FillRigValueDefaults(type, filled.bytes, 1);
        CHECK(ReadRigValue(type, Span<const double>(value.numbers, layout.numberCount),
                           Span<const Name>(&none, 1), read.bytes));
        // 이름이 든 타입에는 뜻이 없는 바이트가 있다.
        if (type == RigValueType::Name) {
            CHECK(filled.As<Name>() == read.As<Name>());
        } else if (type == RigValueType::Element) {
            CHECK(filled.As<RigElementRef>() == read.As<RigElementRef>());
        } else if (type == RigValueType::PoseItem) {
            for (const ValueStorage* const each : {&filled, &read}) {
                const RigPoseItem& item = each->As<RigPoseItem>();
                CHECK(item.element.key.name.IsNone() && IsIdentity(item.local) &&
                      IsIdentity(item.global) && !item.hasCurveValue && item.curveValue == 0.0);
            }
        } else {
            CHECK(platform::MemoryCompare(filled.bytes, read.bytes, layout.size) == 0);
        }
    }
}

TEST(RigValue_ReadsNumbers) {
    RigScene scene;
    const Name names[] = {Name(), scene.Text("hand")};
    ValueStorage out;
    CHECK(Reads(RigValueType::Bool, out, names, 1) && out.As<bool>());
    CHECK(Reads(RigValueType::Int, out, names, -2147483648.0) &&
          out.As<int32>() == NumericLimits<int32>::Min());
    CHECK(Reads(RigValueType::Enum, out, names, 2147483647.0) &&
          out.As<int32>() == NumericLimits<int32>::Max());
    CHECK(Reads(RigValueType::Float, out, names, 0.1) && out.As<double>() == 0.1);
    CHECK(Reads(RigValueType::Name, out, names, 1) && out.As<Name>() == names[1]);
    CHECK(Reads(RigValueType::Vec2, out, names, 1, 2) && out.As<Vec2d>() == Vec2d(1.0, 2.0));
    CHECK(Reads(RigValueType::Vec3, out, names, 1, 2, 3) &&
          out.As<Vec3d>() == Vec3d(1.0, 2.0, 3.0));
    CHECK(Reads(RigValueType::Rotator, out, names, 370, 2, 3) &&
          out.As<Rotator<double>>() == Rotator<double>(370.0, 2.0, 3.0));
    CHECK(Reads(RigValueType::Quaternion, out, names, 0, 0, 1.00004, 0) &&
          out.As<Quatd>() == Quatd(0.0, 0.0, 1.0, 0.0));
    CHECK(Reads(RigValueType::Transform, out, names, 1, 0, 0, 0, 4, 5, 6, 7, 8, 9));
    CHECK(out.As<Transform3d>().rotation == Quatd(1.0, 0.0, 0.0, 0.0) &&
          out.As<Transform3d>().translation == Vec3d(4.0, 5.0, 6.0) &&
          out.As<Transform3d>().scale == Vec3d(7.0, 8.0, 9.0));
    CHECK(Reads(RigValueType::Color, out, names, 0.5, 2, 3, 4) && out.As<LinearColor>().r == 0.5f);
    CHECK(Reads(RigValueType::Element, out, names, 2, 1));
    CHECK(out.As<RigElementRef>().key == (RigElementKey{static_cast<RigElementKind>(2), names[1]}));
}

TEST(RigValue_RefusesNumbersOutsideTheType) {
    RigScene scene;
    const Name names[] = {Name(), scene.Text("hand")};
    ValueStorage out;
    CHECK(!Reads(RigValueType::Bool, out, names, 2) && !out.As<bool>());
    CHECK(!Reads(RigValueType::Bool, out, names, 0.5));
    CHECK(!Reads(RigValueType::Int, out, names, 2147483648.0) && out.As<int32>() == 0);
    CHECK(!Reads(RigValueType::Int, out, names, -2147483649.0));
    CHECK(!Reads(RigValueType::Enum, out, names, 1.5));
    CHECK(!Reads(RigValueType::Float, out, names, Nan) && out.As<double>() == 0.0);
    CHECK(!Reads(RigValueType::Name, out, names, 2));
    CHECK(!Reads(RigValueType::Name, out, names, -1));
    CHECK(!Reads(RigValueType::Name, out, Span<const Name>(), 0));
    CHECK(!Reads(RigValueType::Vec3, out, names, 1, 2, Nan) && out.As<Vec3d>() == Vec3d::Zero());
    CHECK(!Reads(RigValueType::Quaternion, out, names, 0, 0, 0, 0));
    CHECK(!Reads(RigValueType::Quaternion, out, names, 0, 0, 0, 1.001) &&
          out.As<Quatd>() == Quatd::Identity());
    CHECK(!Reads(RigValueType::Transform, out, names, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1));
    CHECK(!Reads(RigValueType::Color, out, names, 1.0e300, 0, 0, 0));
    CHECK(!Reads(RigValueType::Element, out, names, RigElementKeyKindCount, 1));
    CHECK(!Reads(RigValueType::Element, out, names, 0, 2));
    CHECK(!Reads(static_cast<RigValueType>(RigValueTypeCount), out, names));
}

// 타입마다 있는 성분과 그 자리다.
TEST(RigValue_FindsComponents) {
    using Part = RigValueComponent;
    struct Expected {
        RigValueType type;
        Part first;
        uint32 count;
    };

    const Expected groups[] = {
        {RigValueType::Vec2, Part::X, 2},       {RigValueType::Vec3, Part::X, 3},
        {RigValueType::Quaternion, Part::X, 4}, {RigValueType::Rotator, Part::Pitch, 3},
        {RigValueType::Color, Part::Red, 4},    {RigValueType::Transform, Part::Translation, 9},
    };
    for (uint32 index = 0; index < RigValueTypeCount; ++index) {
        const RigValueType type = static_cast<RigValueType>(index);
        const RigValueLayout layout = RigValueLayoutOf(type);
        for (uint32 part = 0; part <= RigValueComponentCount; ++part) {
            bool isExpected = part == 0;
            for (const Expected& group : groups) {
                const uint32 first = static_cast<uint32>(group.first);
                isExpected = isExpected ||
                             (group.type == type && part >= first && part < first + group.count);
            }

            RigComponentLayout found;
            CHECK(FindRigValueComponent(type, static_cast<Part>(part), found) == isExpected);
            if (isExpected) {
                const uint32 size = found.isSinglePrecision ? 4 : RigValueLayoutOf(found.type).size;
                CHECK(found.offset + size <= layout.size);
            }
        }
    }

    RigComponentLayout found;
    CHECK(FindRigValueComponent(RigValueType::Transform, Part::Rotation, found) &&
          found.type == RigValueType::Quaternion);
    Transform3d value;
    value.scale.z = 9.0;
    CHECK(FindRigValueComponent(RigValueType::Transform, Part::ScaleZ, found));
    const uint8* const bytes = static_cast<const uint8*>(static_cast<const void*>(&value));
    CHECK(*static_cast<const double*>(static_cast<const void*>(bytes + found.offset)) == 9.0);
}

TEST(RigArray_ResizesAndCopies) {
    SystemAllocator allocator;
    RigArray array(RigValueType::Transform, allocator);
    REQUIRE(array.Resize(3));
    CHECK(IsIdentity(array.Values<Transform3d>()[2]));
    array.Values<Transform3d>()[0].translation.x = 4.0;
    REQUIRE(array.Resize(1000));
    CHECK(array.Values<Transform3d>()[0].translation.x == 4.0);
    // 줄였다 늘리면 기본값이다.
    array.Values<Transform3d>()[1].translation.x = 5.0;
    REQUIRE(array.Resize(1));
    REQUIRE(array.Resize(2));
    CHECK(IsIdentity(array.Values<Transform3d>()[1]));
    RigArray copy(RigValueType::Transform, allocator);
    REQUIRE(copy.CopyFrom(array));
    REQUIRE(copy.CopyFrom(copy));
    CHECK(copy.Count() == 2 && copy.Values<Transform3d>()[0].translation.x == 4.0);
    REQUIRE(copy.Reset(RigValueType::Bool, 3));
    CHECK(copy.Count() == 3 && !copy.Values<bool>()[2]);
    RigArray moved(Move(array));
    CHECK(moved.Count() == 2 && array.Count() == 0);
    copy = Move(moved);
    CHECK(copy.Type() == RigValueType::Transform && copy.Count() == 2);
}

TEST(RigArray_KeepsContentWhenMemoryRunsOut) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    RigArray array(RigValueType::Float, failing);
    REQUIRE(array.Resize(2));
    array.Values<double>()[1] = 6.0;
    RigArray large(RigValueType::Float, allocator);
    REQUIRE(large.Resize(500));
    failing.FailFromAttempt(1);
    CHECK(array.Resize(500).Error() == ErrorCode::OutOfMemory);
    CHECK(array.CopyFrom(large).Error() == ErrorCode::OutOfMemory);
    CHECK(array.Reset(RigValueType::Transform, 50).Error() == ErrorCode::OutOfMemory);
    CHECK(array.Type() == RigValueType::Float && array.Count() == 2 &&
          array.Values<double>()[1] == 6.0);
    failing.DisableFailure();
    REQUIRE(array.ReserveFor(large));
    failing.FailFromAttempt(1);
    CHECK(array.CopyFrom(large) && array.Count() == 500);
}

} // namespace rig_value_tests_file
