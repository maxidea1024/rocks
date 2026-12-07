#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditRanges.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 편집 범위 소비 API 시험이다(Docs/Design/EditorMetadata 2.3절 — CU1e1): 실효 끌기 범위(규칙 1·3)와
// 강제 범위 자르기(규칙 5 — 정수 8종·실수·끝 빼기·NaN·종류 어긋남).
using namespace rocks;
namespace edit_ranges_tests_file {

namespace {

EditNumber Int(int64 value) noexcept {
    EditNumber number;
    number.kind = EditNumber::Kind::Int;
    number.integer = value;
    return number;
}

EditNumber UInt(uint64 value) noexcept {
    EditNumber number;
    number.kind = EditNumber::Kind::UInt;
    number.unsignedValue = value;
    return number;
}

EditNumber Real(double value) noexcept {
    EditNumber number;
    number.kind = EditNumber::Kind::Float;
    number.real = value;
    return number;
}

FieldValue Signed(Allocator& allocator, ValueKind kind, int64 value) noexcept {
    FieldValue field(allocator);
    field.kind = kind;
    field.signedInteger = value;
    return field;
}

} // namespace

// 끌기 범위: 끌기 값이 없으면 강제 값, 양 끝이 있어야 범위 슬라이더다.
TEST(EditRanges_EffectiveSliderRange) {
    FieldEditorMeta meta;
    CHECK(!EffectiveSliderRange(meta).ranged);
    meta.min = Int(0);
    CHECK(!EffectiveSliderRange(meta).ranged);
    meta.max = Int(600);
    EditSliderRange range = EffectiveSliderRange(meta);
    CHECK(range.ranged && range.low.integer == 0 && range.high.integer == 600);
    meta.sliderMax = Int(120);
    range = EffectiveSliderRange(meta);
    CHECK(range.ranged && range.low.integer == 0 && range.high.integer == 120);
    meta.min = EditNumber{};
    meta.sliderMin = Int(10);
    range = EffectiveSliderRange(meta);
    CHECK(range.ranged && range.low.integer == 10);
}

// 정수: 부호 있는 종류·부호 없는 종류, 한쪽 끝만, 끝 빼기(±1), 범위 안은 그대로.
TEST(EditRanges_ClampIntegers) {
    SystemAllocator allocator;
    FieldEditorMeta meta;
    meta.min = Int(-5);
    meta.max = Int(10);
    const ValueKind signedKinds[] = {ValueKind::Int8, ValueKind::Int16, ValueKind::Int32,
                                     ValueKind::Int64};
    for (ValueKind kind : signedKinds) {
        FieldValue low = Signed(allocator, kind, -9);
        auto clamped = ClampToEditRange(meta, low);
        CHECK(clamped && clamped.Value() && low.signedInteger == -5);
        FieldValue high = Signed(allocator, kind, 11);
        CHECK(ClampToEditRange(meta, high) && high.signedInteger == 10);
        FieldValue inside = Signed(allocator, kind, 3);
        auto same = ClampToEditRange(meta, inside);
        CHECK(same && !same.Value() && inside.signedInteger == 3);
    }

    meta.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMin) |
                 static_cast<uint32>(FieldEditFlags::ExclusiveMax);
    FieldValue edge = Signed(allocator, ValueKind::Int32, -5);
    CHECK(ClampToEditRange(meta, edge) && edge.signedInteger == -4);
    edge.signedInteger = 10;
    CHECK(ClampToEditRange(meta, edge) && edge.signedInteger == 9);

    FieldEditorMeta onlyMax;
    onlyMax.max = UInt(100);
    const ValueKind unsignedKinds[] = {ValueKind::UInt8, ValueKind::UInt16, ValueKind::UInt32,
                                       ValueKind::UInt64};
    for (ValueKind kind : unsignedKinds) {
        FieldValue value(allocator);
        value.kind = kind;
        value.unsignedInteger = 200;
        CHECK(ClampToEditRange(onlyMax, value) && value.unsignedInteger == 100);
        value.unsignedInteger = 0;
        CHECK(ClampToEditRange(onlyMax, value) && value.unsignedInteger == 0);
    }

    // uint64 위 끝 근처와 끝 뺀 빈 범위.
    FieldEditorMeta top;
    top.min = UInt(NumericLimits<uint64>::Max());
    top.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMin);
    FieldValue big(allocator);
    big.kind = ValueKind::UInt64;
    big.unsignedInteger = 1;
    CHECK(ClampToEditRange(top, big).Error() == ErrorCode::InvalidArgument);
    CHECK(big.unsignedInteger == 1);
    FieldEditorMeta empty;
    empty.min = Int(3);
    empty.max = Int(3);
    empty.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMax);
    FieldValue three = Signed(allocator, ValueKind::Int32, 3);
    CHECK(ClampToEditRange(empty, three).Error() == ErrorCode::InvalidArgument);
}

// 실수: Float64·Float32, 끝 빼기는 그 형식의 바로 안쪽 표현 값, NaN 거부, 무한대는 끝으로.
TEST(EditRanges_ClampReals) {
    SystemAllocator allocator;
    FieldEditorMeta meta;
    meta.min = Real(0.0);
    meta.max = Real(static_cast<double>(0.1f));
    FieldValue single(allocator);
    single.kind = ValueKind::Float32;
    single.float32 = 0.1f;
    auto same = ClampToEditRange(meta, single);
    CHECK(same && !same.Value() && single.float32 == 0.1f);
    single.float32 = 2.0f;
    CHECK(ClampToEditRange(meta, single) && single.float32 == 0.1f);

    meta.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMin);
    single.float32 = -1.0f;
    CHECK(ClampToEditRange(meta, single));
    CHECK(single.float32 > 0.0f && single.float32 == platform::BitCast<float>(uint32(1)));

    FieldValue wide(allocator);
    wide.kind = ValueKind::Float64;
    wide.float64 = -3.0;
    CHECK(ClampToEditRange(meta, wide));
    CHECK(wide.float64 > 0.0 && wide.float64 == platform::BitCast<double>(uint64(1)));

    FieldEditorMeta exclusiveMax;
    exclusiveMax.max = Real(1.0);
    exclusiveMax.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMax);
    wide.float64 = 1.0;
    CHECK(ClampToEditRange(exclusiveMax, wide));
    CHECK(wide.float64 < 1.0 &&
          wide.float64 == platform::BitCast<double>(platform::BitCast<uint64>(1.0) - 1));
    wide.float64 = platform::BitCast<double>(uint64(0x7ff0000000000000ull));
    CHECK(ClampToEditRange(exclusiveMax, wide) && wide.float64 < 1.0);

    wide.float64 = platform::BitCast<double>(uint64(0x7ff8000000000000ull));
    CHECK(ClampToEditRange(exclusiveMax, wide).Error() == ErrorCode::InvalidArgument);
}

// 경계: int64·uint64 끝의 끝 빼기는 빈 범위, Float32 위 끝 빼기, -0.0은 Min 0 안, ±Inf는 끝으로,
// 형식 최대 유한값 끝 빼기는 빈 범위, unset Optional 값은 그대로.
TEST(EditRanges_ClampEdges) {
    SystemAllocator allocator;
    FieldEditorMeta top;
    top.min = Int(NumericLimits<int64>::Max());
    top.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMin);
    FieldValue big = Signed(allocator, ValueKind::Int64, 0);
    CHECK(ClampToEditRange(top, big).Error() == ErrorCode::InvalidArgument);
    FieldEditorMeta bottom;
    bottom.max = Int(NumericLimits<int64>::Min());
    bottom.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMax);
    CHECK(ClampToEditRange(bottom, big).Error() == ErrorCode::InvalidArgument);
    FieldEditorMeta zero;
    zero.max = UInt(0);
    zero.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMax);
    FieldValue unsignedValue(allocator);
    unsignedValue.kind = ValueKind::UInt32;
    CHECK(ClampToEditRange(zero, unsignedValue).Error() == ErrorCode::InvalidArgument);

    FieldEditorMeta single;
    single.max = Real(static_cast<double>(1.0f));
    single.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMax);
    FieldValue value(allocator);
    value.kind = ValueKind::Float32;
    value.float32 = 1.0f;
    CHECK(ClampToEditRange(single, value));
    CHECK(value.float32 == platform::BitCast<float>(platform::BitCast<uint32>(1.0f) - 1));

    FieldEditorMeta nonNegative;
    nonNegative.min = Real(0.0);
    FieldValue negativeZero(allocator);
    negativeZero.kind = ValueKind::Float64;
    negativeZero.float64 = -0.0;
    auto same = ClampToEditRange(nonNegative, negativeZero);
    CHECK(same && !same.Value());
    negativeZero.float64 = platform::BitCast<double>(uint64(0xfff0000000000000ull));
    CHECK(ClampToEditRange(nonNegative, negativeZero) && negativeZero.float64 == 0.0);

    FieldEditorMeta largest;
    largest.min = Real(static_cast<double>(NumericLimits<float>::Max()));
    largest.flags = static_cast<uint32>(FieldEditFlags::ExclusiveMin);
    value.float32 = 0.0f;
    CHECK(ClampToEditRange(largest, value).Error() == ErrorCode::InvalidArgument);

    FieldEditorMeta range;
    range.min = Int(0);
    range.max = Int(10);
    FieldValue unset = Signed(allocator, ValueKind::Int32, 50);
    unset.present = false;
    auto untouched = ClampToEditRange(range, unset);
    CHECK(untouched && !untouched.Value() && unset.signedInteger == 50);

    // 정수 값에 부호 없는 한정자는 종류 어긋남이다.
    FieldEditorMeta unsignedLimits;
    unsignedLimits.max = UInt(5);
    FieldValue signedValue = Signed(allocator, ValueKind::Int32, 9);
    CHECK(ClampToEditRange(unsignedLimits, signedValue).Error() == ErrorCode::TypeMismatch);
}

// 값 종류와 한정자 종류가 어긋나면 TypeMismatch, 숫자가 아닌 값도 같다. 범위가 없으면 그대로다.
TEST(EditRanges_ClampRejectsMismatchedKinds) {
    SystemAllocator allocator;
    FieldEditorMeta meta;
    meta.max = Real(1.0);
    FieldValue integer = Signed(allocator, ValueKind::Int32, 5);
    CHECK(ClampToEditRange(meta, integer).Error() == ErrorCode::TypeMismatch);
    CHECK(integer.signedInteger == 5);
    FieldValue text(allocator);
    text.kind = ValueKind::Bool;
    CHECK(ClampToEditRange(meta, text).Error() == ErrorCode::TypeMismatch);
    FieldEditorMeta none;
    FieldValue untouched = Signed(allocator, ValueKind::Int64, 1234);
    auto same = ClampToEditRange(none, untouched);
    CHECK(same && !same.Value() && untouched.signedInteger == 1234);
}

} // namespace edit_ranges_tests_file
