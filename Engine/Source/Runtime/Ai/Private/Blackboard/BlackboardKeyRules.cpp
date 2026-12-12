#include "../AiLog.h"
#include "BlackboardKeyRules.h"

#include <Ai/AiTypes.h>
#include <Base/PlacementNew.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/Object.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextLines.h>
#include <World/World.h>

namespace rocks {

namespace blackboard {

namespace {

// UE KINDA_SMALL_NUMBER(Float key 비교 — BlackboardKeyType_Float::CompareValues)다.
constexpr float FloatKeyCompareTolerance = 1.e-4f;
// UE Vector·Rotator key 비교 허용 오차(CompareValues의 Equals(…, 1e-4f))다.
constexpr double VectorKeyCompareTolerance = 1.e-4;
// 설명 숫자 한 개를 담는 임시 buffer 크기(byte)다.
constexpr usize BlackboardNumberTextBytes = 128;

template <class T>
T& ValueAt(void* memory) noexcept {
    return *static_cast<T*>(memory);
}

template <class T>
const T& ValueAt(const void* memory) noexcept {
    return *static_cast<const T*>(memory);
}

template <class T>
BlackboardCompare CompareOrdered(T left, T right) noexcept {
    if (left == right) {
        return BlackboardCompare::Equal;
    }

    return left < right ? BlackboardCompare::Less : BlackboardCompare::Greater;
}

template <class T>
bool ArithmeticHolds(T value, T other, ArithmeticKeyOperation operation) noexcept {
    switch (operation) {
    case ArithmeticKeyOperation::Equal:
        return value == other;
    case ArithmeticKeyOperation::NotEqual:
        return value != other;
    case ArithmeticKeyOperation::Less:
        return value < other;
    case ArithmeticKeyOperation::LessOrEqual:
        return value <= other;
    case ArithmeticKeyOperation::Greater:
        return value > other;
    case ArithmeticKeyOperation::GreaterOrEqual:
        return value >= other;
    }

    return false;
}

bool TextHolds(StringView value, StringView other, TextKeyOperation operation) noexcept {
    switch (operation) {
    case TextKeyOperation::Equal:
        return EqualsIgnoringAsciiCase(value, other);
    case TextKeyOperation::NotEqual:
        return !EqualsIgnoringAsciiCase(value, other);
    case TextKeyOperation::Contain:
        return value.Contains(other, StringComparison::IgnoreAsciiCase);
    case TextKeyOperation::NotContain:
        return !value.Contains(other, StringComparison::IgnoreAsciiCase);
    }

    return false;
}

bool FloatBitsAreZero(float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits == 0;
}

// 리플렉션 타입 이름의 마지막 "::" 뒤다(UE GetNameSafe(Class)처럼 namespace 없는 이름).
StringView ShortTypeName(StringView name) noexcept {
    StringView scope;
    StringView shortName;
    if (name.Split("::", scope, shortName, StringComparison::CaseSensitive,
                   StringSearchDirection::FromEnd)) {
        return shortName;
    }

    return name;
}

template <class... Args>
Result<void> AppendFormatted(String& out, StringView format, const Args&... args) noexcept {
    char storage[BlackboardNumberTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    auto formatted = text.TryAppendFormat(format, args...);
    if (!formatted) {
        return formatted;
    }

    return out.TryAppend(text.View());
}

// enum 값의 열거자 표시 이름(없으면 C++ 이름)이다. enum·열거자를 못 찾으면 거짓이다.
bool FindEnumeratorText(TypeRegistry* types, const Guid& enumType, int64 value,
                        StringView& text) noexcept {
    if (!types || enumType == Guid{}) {
        return false;
    }

    auto lease = types->AcquireValueType(enumType, TypeKind::Enum);
    if (!lease) {
        return false;
    }

    for (const EnumeratorSchema& enumerator : lease.Value().Enum().values) {
        if (enumerator.value != value) {
            continue;
        }

        // 스키마 문자열은 등록이 끝날 때까지 산다(lease보다 오래 — TypeRegistry 수명).
        const Span<const char> chosen =
            enumerator.displayName.Size() != 0 ? enumerator.displayName : enumerator.name;
        text = StringView(chosen.Data(), chosen.Size());
        return true;
    }

    return false;
}

Result<void> AppendEnumValue(TypeRegistry* types, const Guid& enumType, int64 value,
                             String& out) noexcept {
    StringView text;
    if (!FindEnumeratorText(types, enumType, value, text)) {
        // UE DescribeValue: EnumType ? DisplayName : "UNKNOWN!"(없는 열거자 값도 같은 표지).
        return out.TryAppend("UNKNOWN!");
    }

    return out.TryAppend(text);
}

// Struct key의 struct 연산 표다(빈 Struct key·다른 종류면 null — 2.11.1절).
const RuntimeStructOps* BlackboardStructOps(const BlackboardKeyType& type) noexcept {
    if (type.kind != BlackboardKeyKind::Struct || type.structDefault.IsEmpty()) {
        return nullptr;
    }

    return &type.structDefault.Type().StructOps();
}

// struct 값의 기본 생성 값과 같은지다(Struct key IsEmpty — 2.11.1절). 임시 값을 만들지 못하면
// Error 로그 뒤 거짓이다.
bool IsDefaultConstructedStruct(const BlackboardKeyType& type, const RuntimeStructOps& ops,
                                const void* memory, const ValueContext& context) noexcept {
    if (!context.allocator) {
        Log::Error(LogBlackboard, "Blackboard struct value can't be checked without an allocator");
        return false;
    }

    Allocator& allocator = *context.allocator;
    auto block = allocator.Allocate(ops.size, ops.alignment, 0);
    if (!block) {
        Log::Error(LogBlackboard, "Blackboard struct value can't be checked ({Code})",
                   ErrorCodeName(block.Error()));
        return false;
    }

    bool same = false;
    if (auto made = detail::ConstructValue(ops, block.Value(), allocator); made) {
        same = SameStructValues(context, type.structDefault.Type(), memory, block.Value());
        ops.destroy(block.Value());
    } else {
        Log::Error(LogBlackboard, "Blackboard struct value can't be checked ({Code})",
                   ErrorCodeName(made.Error()));
    }

    (void)allocator.Deallocate(block.Value());
    return same;
}

// Record 줄 출력("a=1\nb=2\n")을 UE ExportText 모양 "(a=1,b=2)"로 out 끝에 붙인다.
Result<void> AppendJoinedLines(StringView lines, String& out) noexcept {
    auto appended = out.TryAppend("(");
    bool first = true;
    StringView rest = lines;
    while (appended && rest.ByteCount() != 0) {
        StringView line;
        StringView after;
        if (!rest.Split("\n", line, after, StringComparison::CaseSensitive)) {
            line = rest;
            after = StringView();
        }

        if (!first) {
            appended = out.TryAppend(",");
        }

        if (appended) {
            appended = out.TryAppend(line);
        }

        first = false;
        rest = after;
    }

    if (appended) {
        appended = out.TryAppend(")");
    }

    return appended;
}

// Struct 값 설명이다(UE DescribeValue — ExportText, 2.11.1절). 줄로 쓸 수 없는 값은 struct 이름 뒤
// 원인이다.
Result<void> AppendStructDescription(const BlackboardKeyType& type, const void* memory,
                                     const ValueContext& context, String& out) noexcept {
    const TypeLease& lease = type.structDefault.Type();
    ErrorCode failure = ErrorCode::InvalidArgument;
    if (context.world && context.allocator) {
        World& world = *context.world;
        String lines(*context.allocator);
        reflection_text::TextCodecOptions options;
        options.use = reflection_text::TextUse::Report;
        // ExportLines는 값을 읽기만 한다(Value 대상이 쓰기 가능 포인터를 받을 뿐이다).
        const auto target = reflection_text::AssignmentTarget::Value(
            world.Objects(), world.Access(), lease, const_cast<void*>(memory), *context.allocator);
        auto written = reflection_text::ExportLines(target, lines, options);
        if (written) {
            return AppendJoinedLines(lines.View(), out);
        }

        failure = written.Error();
    }

    auto named = out.TryAppend(ShortTypeName(lease.Name()));
    if (named) {
        named = out.TryAppend(" (not describable: ");
    }

    if (named) {
        named = out.TryAppend(ErrorCodeName(failure));
    }

    if (named) {
        named = out.TryAppend(")");
    }

    return named;
}

} // namespace

bool FindEnumeratorName(TypeRegistry* types, const Guid& enumType, int64 value,
                        StringView& text) noexcept {
    return FindEnumeratorText(types, enumType, value, text);
}

bool FindEnumeratorValue(TypeRegistry* types, const Guid& enumType, StringView name,
                         int64& value) noexcept {
    if (!types || enumType == Guid{}) {
        return false;
    }

    auto lease = types->AcquireValueType(enumType, TypeKind::Enum);
    if (!lease) {
        return false;
    }

    for (const EnumeratorSchema& enumerator : lease.Value().Enum().values) {
        if (StringView(enumerator.name.Data(), enumerator.name.Size()) == name) {
            value = enumerator.value;
            return true;
        }
    }

    return false;
}

usize ValueSize(const BlackboardKeyType& type) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        return sizeof(bool);
    case BlackboardKeyKind::Int:
        return sizeof(int32);
    case BlackboardKeyKind::Float:
        return sizeof(float);
    case BlackboardKeyKind::Enum:
        return sizeof(uint8);
    case BlackboardKeyKind::Name:
        return sizeof(Name);
    case BlackboardKeyKind::String:
        return sizeof(String);
    case BlackboardKeyKind::Vector:
        return sizeof(Vec3d);
    case BlackboardKeyKind::Rotator:
        return sizeof(Rotator<double>);
    case BlackboardKeyKind::Object:
        return sizeof(ObjectHandle);
    case BlackboardKeyKind::Class:
        return sizeof(Guid);
    case BlackboardKeyKind::Struct: {
        const RuntimeStructOps* ops = BlackboardStructOps(type);
        return ops ? ops->size : 0;
    }
    }

    return 0;
}

usize ValueAlignment(const BlackboardKeyType& type) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        return alignof(bool);
    case BlackboardKeyKind::Int:
        return alignof(int32);
    case BlackboardKeyKind::Float:
        return alignof(float);
    case BlackboardKeyKind::Enum:
        return alignof(uint8);
    case BlackboardKeyKind::Name:
        return alignof(Name);
    case BlackboardKeyKind::String:
        return alignof(String);
    case BlackboardKeyKind::Vector:
        return alignof(Vec3d);
    case BlackboardKeyKind::Rotator:
        return alignof(Rotator<double>);
    case BlackboardKeyKind::Object:
        return alignof(ObjectHandle);
    case BlackboardKeyKind::Class:
        return alignof(Guid);
    case BlackboardKeyKind::Struct: {
        const RuntimeStructOps* ops = BlackboardStructOps(type);
        return ops ? ops->alignment : 1;
    }
    }

    return 1;
}

BlackboardKeyOperation TestOperation(BlackboardKeyKind kind) noexcept {
    switch (kind) {
    case BlackboardKeyKind::Int:
    case BlackboardKeyKind::Float:
    case BlackboardKeyKind::Enum:
        return BlackboardKeyOperation::Arithmetic;
    case BlackboardKeyKind::Name:
    case BlackboardKeyKind::String:
        return BlackboardKeyOperation::Text;
    default:
        return BlackboardKeyOperation::Basic;
    }
}

Result<void> ConstructDefault(const BlackboardKeyType& type, void* memory,
                              Allocator& allocator) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        new (memory) bool(type.boolDefault);
        break;
    case BlackboardKeyKind::Int:
        new (memory) int32(type.intDefault);
        break;
    case BlackboardKeyKind::Float:
        new (memory) float(type.floatDefault);
        break;
    case BlackboardKeyKind::Enum:
        new (memory) uint8(type.enumDefault);
        break;
    case BlackboardKeyKind::Name:
        new (memory) Name(type.nameDefault);
        break;
    case BlackboardKeyKind::String: {
        auto* value = new (memory) String(allocator);
        auto assigned = value->TryAssign(type.stringDefault.View());
        if (!assigned) {
            value->~String();
            return assigned;
        }

        break;
    }
    case BlackboardKeyKind::Vector:
        new (memory) Vec3d(type.useDefaultValue ? type.vectorDefault : AiInvalidLocation);
        break;
    case BlackboardKeyKind::Rotator:
        new (memory)
            Rotator<double>(type.useDefaultValue ? type.rotatorDefault : AiInvalidRotation);
        break;
    case BlackboardKeyKind::Object:
        // AID4: Object key는 기본값이 없다(World handle).
        new (memory) ObjectHandle();
        break;
    case BlackboardKeyKind::Class:
        new (memory) Guid(type.classDefault);
        break;
    case BlackboardKeyKind::Struct: {
        // UE InitializeMemory = SetValue(DefaultValue): 기본 생성 뒤 기본값 복사다.
        const RuntimeStructOps* ops = BlackboardStructOps(type);
        if (!ops) {
            break;
        }

        if (!ops->copy) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (auto made = detail::ConstructValue(*ops, memory, allocator); !made) {
            return made;
        }

        if (auto copied = ops->copy(memory, type.structDefault.Data(), allocator); !copied) {
            ops->destroy(memory);
            return copied;
        }

        break;
    }
    }

    return Result<void>::Success();
}

void DestroyValue(const BlackboardKeyType& type, void* memory) noexcept {
    if (type.kind == BlackboardKeyKind::String) {
        ValueAt<String>(memory).~String();
        return;
    }

    if (const RuntimeStructOps* ops = BlackboardStructOps(type)) {
        ops->destroy(memory);
    }
}

Result<void> ClearValue(const BlackboardKeyType& type, void* memory,
                        const ValueContext& context) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        ValueAt<bool>(memory) = false;
        break;
    case BlackboardKeyKind::Int:
        ValueAt<int32>(memory) = 0;
        break;
    case BlackboardKeyKind::Float:
        ValueAt<float>(memory) = 0.0f;
        break;
    case BlackboardKeyKind::Enum:
        ValueAt<uint8>(memory) = 0;
        break;
    case BlackboardKeyKind::Name:
        ValueAt<Name>(memory) = Name{};
        break;
    case BlackboardKeyKind::String:
        ValueAt<String>(memory).Clear();
        break;
    case BlackboardKeyKind::Vector:
        ValueAt<Vec3d>(memory) = AiInvalidLocation;
        break;
    case BlackboardKeyKind::Rotator:
        ValueAt<Rotator<double>>(memory) = AiInvalidRotation;
        break;
    case BlackboardKeyKind::Object:
        ValueAt<ObjectHandle>(memory) = ObjectHandle{};
        break;
    case BlackboardKeyKind::Class:
        ValueAt<Guid>(memory) = Guid{};
        break;
    case BlackboardKeyKind::Struct: {
        // UE Clear = InitializeMemory(기본값으로 되돌림).
        const RuntimeStructOps* ops = BlackboardStructOps(type);
        if (!ops) {
            break;
        }

        if (!ops->copy) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (!context.allocator) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ops->copy(memory, type.structDefault.Data(), *context.allocator);
    }
    }

    return Result<void>::Success();
}

bool IsEmptyValue(const BlackboardKeyType& type, const void* memory,
                  const ValueContext& context) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        return !ValueAt<bool>(memory);
    case BlackboardKeyKind::Int:
        return ValueAt<int32>(memory) == 0;
    case BlackboardKeyKind::Float:
        // UE는 값 메모리가 모두 0인지 본다(-0은 비지 않다).
        return FloatBitsAreZero(ValueAt<float>(memory));
    case BlackboardKeyKind::Enum:
        return ValueAt<uint8>(memory) == 0;
    case BlackboardKeyKind::Name:
        return ValueAt<Name>(memory).IsNone();
    case BlackboardKeyKind::String:
        return ValueAt<String>(memory).IsEmpty();
    case BlackboardKeyKind::Vector:
        return !IsValidAiLocation(ValueAt<Vec3d>(memory));
    case BlackboardKeyKind::Rotator:
        return !IsValidAiRotation(ValueAt<Rotator<double>>(memory));
    case BlackboardKeyKind::Object:
        // UE memzero 검사: 죽었지만 null 아닌 handle은 비지 않다.
        return ValueAt<ObjectHandle>(memory).IsNull();
    case BlackboardKeyKind::Class:
        return ValueAt<Guid>(memory) == Guid{};
    case BlackboardKeyKind::Struct: {
        // UE는 값 메모리 0 검사다. Rocks struct는 할당 멤버가 있어 기본 생성 값과 비교한다.
        const RuntimeStructOps* ops = BlackboardStructOps(type);
        return !ops || IsDefaultConstructedStruct(type, *ops, memory, context);
    }
    }

    return true;
}

bool IsObjectAlive(const ValueContext& context, ObjectHandle object) noexcept {
    if (object.IsNull() || !context.world) {
        return false;
    }

    World& world = *context.world;
    if (!world.Resolve<Object>(object)) {
        return false;
    }

    return !world.IsPendingDestroy(object);
}

bool SameStructValues(const ValueContext& context, const TypeLease& type, const void* left,
                      const void* right) noexcept {
    if (!context.world || !context.allocator) {
        Log::Error(LogBlackboard,
                   "Blackboard struct values of {Struct} can't be compared without a world",
                   type.Name());
        return false;
    }

    World& world = *context.world;
    auto leftRecord =
        SaveStructRecord(*context.allocator, world.Objects(), world.Access(), type, left);
    auto rightRecord = leftRecord ? SaveStructRecord(*context.allocator, world.Objects(),
                                                     world.Access(), type, right)
                                  : Result<Array<uint8>>::Failure(leftRecord.Error());
    if (!rightRecord) {
        Log::Error(LogBlackboard, "Blackboard struct values of {Struct} can't be compared ({Code})",
                   type.Name(), ErrorCodeName(rightRecord.Error()));
        return false;
    }

    const Span<const uint8> a = leftRecord.Value().View();
    const Span<const uint8> b = rightRecord.Value().View();
    return a.Size() == b.Size() &&
           (a.Size() == 0 || platform::MemoryCompare(a.Data(), b.Data(), a.Size()) == 0);
}

Result<void> AssignValue(const BlackboardKeyType& type, void* destination, const void* source,
                         const ValueContext& context, bool& changed) noexcept {
    changed = false;
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        changed = ValueAt<bool>(destination) != ValueAt<bool>(source);
        ValueAt<bool>(destination) = ValueAt<bool>(source);
        break;
    case BlackboardKeyKind::Int:
        changed = ValueAt<int32>(destination) != ValueAt<int32>(source);
        ValueAt<int32>(destination) = ValueAt<int32>(source);
        break;
    case BlackboardKeyKind::Float:
        changed = ValueAt<float>(destination) != ValueAt<float>(source);
        ValueAt<float>(destination) = ValueAt<float>(source);
        break;
    case BlackboardKeyKind::Enum:
        changed = ValueAt<uint8>(destination) != ValueAt<uint8>(source);
        ValueAt<uint8>(destination) = ValueAt<uint8>(source);
        break;
    case BlackboardKeyKind::Name:
        changed = !(ValueAt<Name>(destination) == ValueAt<Name>(source));
        ValueAt<Name>(destination) = ValueAt<Name>(source);
        break;
    case BlackboardKeyKind::String: {
        String& target = ValueAt<String>(destination);
        // String의 source는 StringView다(쓰기 인자·다른 값의 View를 할당 없이 받는다).
        const StringView value = ValueAt<StringView>(source);
        if (target.View() == value) {
            break;
        }

        auto assigned = target.TryAssign(value);
        if (!assigned) {
            return assigned;
        }

        changed = true;
        break;
    }
    case BlackboardKeyKind::Vector:
        changed = ValueAt<Vec3d>(destination) != ValueAt<Vec3d>(source);
        ValueAt<Vec3d>(destination) = ValueAt<Vec3d>(source);
        break;
    case BlackboardKeyKind::Rotator:
        changed = ValueAt<Rotator<double>>(destination) != ValueAt<Rotator<double>>(source);
        ValueAt<Rotator<double>>(destination) = ValueAt<Rotator<double>>(source);
        break;
    case BlackboardKeyKind::Object: {
        // UE SetWeakObjectInMemory: 가리키는 객체가 다르거나 생사가 다르면 바뀜이다.
        const ObjectHandle previous = ValueAt<ObjectHandle>(destination);
        const ObjectHandle next = ValueAt<ObjectHandle>(source);
        changed =
            !(previous == next) || IsObjectAlive(context, previous) != IsObjectAlive(context, next);
        ValueAt<ObjectHandle>(destination) = next;
        break;
    }
    case BlackboardKeyKind::Class:
        changed = !(ValueAt<Guid>(destination) == ValueAt<Guid>(source));
        ValueAt<Guid>(destination) = ValueAt<Guid>(source);
        break;
    case BlackboardKeyKind::Struct: {
        const RuntimeStructOps* ops = BlackboardStructOps(type);
        if (!ops) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (!ops->copy) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (!context.allocator) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto copied = ops->copy(destination, source, *context.allocator);
        if (!copied) {
            return copied;
        }

        // UE Struct SetValue는 같은 struct면 늘 true다(바뀜 판정 없음).
        changed = true;
        break;
    }
    }

    return Result<void>::Success();
}

BlackboardCompare CompareValues(const BlackboardKeyType& type, const void* left, const void* right,
                                const ValueContext& context) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        return ValueAt<bool>(left) == ValueAt<bool>(right) ? BlackboardCompare::Equal
                                                           : BlackboardCompare::NotEqual;
    case BlackboardKeyKind::Int:
        return CompareOrdered(ValueAt<int32>(left), ValueAt<int32>(right));
    case BlackboardKeyKind::Float: {
        const float difference = ValueAt<float>(left) - ValueAt<float>(right);
        if (math::Abs(difference) < FloatKeyCompareTolerance) {
            return BlackboardCompare::Equal;
        }

        return difference > 0.0f ? BlackboardCompare::Greater : BlackboardCompare::Less;
    }
    case BlackboardKeyKind::Enum:
        return CompareOrdered(ValueAt<uint8>(left), ValueAt<uint8>(right));
    case BlackboardKeyKind::Name:
        return ValueAt<Name>(left) == ValueAt<Name>(right) ? BlackboardCompare::Equal
                                                           : BlackboardCompare::NotEqual;
    case BlackboardKeyKind::String:
        return ValueAt<String>(left).View() == ValueAt<String>(right).View()
                   ? BlackboardCompare::Equal
                   : BlackboardCompare::NotEqual;
    case BlackboardKeyKind::Vector:
        return ValueAt<Vec3d>(left).Equals(ValueAt<Vec3d>(right), VectorKeyCompareTolerance)
                   ? BlackboardCompare::Equal
                   : BlackboardCompare::NotEqual;
    case BlackboardKeyKind::Rotator:
        return ValueAt<Rotator<double>>(left).Equals(ValueAt<Rotator<double>>(right),
                                                     VectorKeyCompareTolerance)
                   ? BlackboardCompare::Equal
                   : BlackboardCompare::NotEqual;
    case BlackboardKeyKind::Object:
        return ValueAt<ObjectHandle>(left) == ValueAt<ObjectHandle>(right)
                   ? BlackboardCompare::Equal
                   : BlackboardCompare::NotEqual;
    case BlackboardKeyKind::Class:
        return ValueAt<Guid>(left) == ValueAt<Guid>(right) ? BlackboardCompare::Equal
                                                           : BlackboardCompare::NotEqual;
    case BlackboardKeyKind::Struct: {
        // UE CompareScriptStruct.
        if (!BlackboardStructOps(type)) {
            return BlackboardCompare::NotEqual;
        }

        return SameStructValues(context, type.structDefault.Type(), left, right)
                   ? BlackboardCompare::Equal
                   : BlackboardCompare::NotEqual;
    }
    }

    return BlackboardCompare::NotEqual;
}

bool TestBasic(const BlackboardKeyType& type, const void* memory, BasicKeyOperation operation,
               const ValueContext& context) noexcept {
    bool set = false;
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        set = ValueAt<bool>(memory);
        break;
    case BlackboardKeyKind::Vector:
        set = IsValidAiLocation(ValueAt<Vec3d>(memory));
        break;
    case BlackboardKeyKind::Rotator:
        set = IsValidAiRotation(ValueAt<Rotator<double>>(memory));
        break;
    case BlackboardKeyKind::Object:
        set = IsObjectAlive(context, ValueAt<ObjectHandle>(memory));
        break;
    case BlackboardKeyKind::Class:
        set = !(ValueAt<Guid>(memory) == Guid{});
        break;
    case BlackboardKeyKind::Struct:
        // UE: Set은 값이 DefaultValue와 다름, struct 없는 key는 NotSet.
        set = BlackboardStructOps(type) && !SameStructValues(context, type.structDefault.Type(),
                                                             memory, type.structDefault.Data());
        break;
    default:
        return false;
    }

    return operation == BasicKeyOperation::Set ? set : !set;
}

bool TestArithmetic(BlackboardKeyKind kind, const void* memory, ArithmeticKeyOperation operation,
                    int32 intValue, float floatValue) noexcept {
    switch (kind) {
    case BlackboardKeyKind::Int:
        return ArithmeticHolds(ValueAt<int32>(memory), intValue, operation);
    case BlackboardKeyKind::Float:
        // UE BlackboardKeyType_Float::TestArithmeticOperation: 정확 비교다.
        return ArithmeticHolds(ValueAt<float>(memory), floatValue, operation);
    case BlackboardKeyKind::Enum:
        return ArithmeticHolds(static_cast<int32>(ValueAt<uint8>(memory)), intValue, operation);
    default:
        return false;
    }
}

bool TestText(BlackboardKeyKind kind, const void* memory, TextKeyOperation operation,
              StringView text, const ValueContext& context) noexcept {
    if (kind == BlackboardKeyKind::String) {
        return TextHolds(ValueAt<String>(memory).View(), text, operation);
    }

    if (kind != BlackboardKeyKind::Name) {
        return false;
    }

    const Name value = ValueAt<Name>(memory);
    if (value.IsNone()) {
        // UE FName::ToString은 None을 "None"으로 쓴다.
        return TextHolds("None", text, operation);
    }

    if (!context.names) {
        return false;
    }

    auto lease = context.names->Acquire(value);
    if (!lease) {
        return false;
    }

    return TextHolds(lease.Value().View(), text, operation);
}

StringView KindName(BlackboardKeyKind kind) noexcept {
    switch (kind) {
    case BlackboardKeyKind::Bool:
        return "Bool";
    case BlackboardKeyKind::Int:
        return "Int";
    case BlackboardKeyKind::Float:
        return "Float";
    case BlackboardKeyKind::Enum:
        return "Enum";
    case BlackboardKeyKind::Name:
        return "Name";
    case BlackboardKeyKind::String:
        return "String";
    case BlackboardKeyKind::Vector:
        return "Vector";
    case BlackboardKeyKind::Rotator:
        return "Rotator";
    case BlackboardKeyKind::Object:
        return "Object";
    case BlackboardKeyKind::Class:
        return "Class";
    case BlackboardKeyKind::Struct:
        return "Struct";
    }

    return "Unknown";
}

Result<void> AppendNameText(NamePool* names, Name name, String& out) noexcept {
    if (name.IsNone()) {
        return out.TryAppend("None");
    }

    if (!names) {
        return out.TryAppend("(unknown name)");
    }

    auto lease = names->Acquire(name);
    if (!lease) {
        return out.TryAppend("(unknown name)");
    }

    return out.TryAppend(lease.Value().View());
}

Result<void> AppendTypeName(TypeRegistry* types, const Guid& type, String& out) noexcept {
    if (type == Guid{}) {
        return out.TryAppend("None");
    }

    if (!types) {
        return out.TryAppend("(unknown type)");
    }

    auto lease = types->Acquire(type);
    if (!lease) {
        return out.TryAppend("(unknown type)");
    }

    return out.TryAppend(ShortTypeName(lease.Value().Name()));
}

Result<void> AppendValueDescription(const BlackboardKeyType& type, const void* memory,
                                    const ValueContext& context, String& out) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Bool:
        return out.TryAppend(ValueAt<bool>(memory) ? "true" : "false");
    case BlackboardKeyKind::Int:
        return AppendFormatted(out, "{}", ValueAt<int32>(memory));
    case BlackboardKeyKind::Float:
        return AppendFormatted(out, "{:.6f}", ValueAt<float>(memory));
    case BlackboardKeyKind::Enum:
        return AppendEnumValue(context.types, type.enumType, ValueAt<uint8>(memory), out);
    case BlackboardKeyKind::Name:
        return AppendNameText(context.names, ValueAt<Name>(memory), out);
    case BlackboardKeyKind::String:
        return out.TryAppend(ValueAt<String>(memory).View());
    case BlackboardKeyKind::Vector: {
        const Vec3d& value = ValueAt<Vec3d>(memory);
        if (!IsValidAiLocation(value)) {
            return out.TryAppend("(invalid)");
        }

        return AppendFormatted(out, "X={:.3f} Y={:.3f} Z={:.3f}", value.x, value.y, value.z);
    }
    case BlackboardKeyKind::Rotator: {
        const Rotator<double>& value = ValueAt<Rotator<double>>(memory);
        if (!IsValidAiRotation(value)) {
            return out.TryAppend("(invalid)");
        }

        return AppendFormatted(out, "P={:.6f} Y={:.6f} R={:.6f}", value.pitch, value.yaw,
                               value.roll);
    }
    case BlackboardKeyKind::Object: {
        const ObjectHandle object = ValueAt<ObjectHandle>(memory);
        if (!IsObjectAlive(context, object)) {
            return out.TryAppend("None");
        }

        // UE GetNameSafe: 객체 이름이다. 이름 없는 객체는 타입 이름이다.
        World& world = *context.world;
        const usize before = out.ByteCount();
        auto named = world.Objects().GetName(world.Access(), object, out);
        if (named && out.ByteCount() != before) {
            return named;
        }

        auto typeName = world.With<Object>(object, [&out](Object& value) noexcept -> Result<void> {
            const TypeLease type = value.GetType();
            return out.TryAppend(ShortTypeName(type.Name()));
        });
        return typeName;
    }
    case BlackboardKeyKind::Class:
        return AppendTypeName(context.types, ValueAt<Guid>(memory), out);
    case BlackboardKeyKind::Struct:
        // UE: struct가 없으면 DescribeSelf(GetNameSafe(null) = "None").
        if (!BlackboardStructOps(type)) {
            return out.TryAppend("None");
        }

        return AppendStructDescription(type, memory, context, out);
    }

    return Result<void>::Success();
}

Result<void> AppendTypeDescription(const BlackboardKeyType& type, const ValueContext& context,
                                   String& out) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Object:
    case BlackboardKeyKind::Class:
        // baseClass 0은 Object다(UE BaseClass 기본 UObject).
        if (type.baseClass == Guid{}) {
            return out.TryAppend("Object");
        }

        return AppendTypeName(context.types, type.baseClass, out);
    case BlackboardKeyKind::Enum:
        return AppendTypeName(context.types, type.enumType, out);
    case BlackboardKeyKind::Struct:
        // UE GetNameSafe(DefaultValue.GetScriptStruct()). 담긴 lease의 이름이다(World 타입
        // 등록과 무관).
        if (type.structDefault.IsEmpty()) {
            return out.TryAppend("None");
        }

        return out.TryAppend(ShortTypeName(type.structDefault.Type().Name()));
    default:
        return Result<void>::Success();
    }
}

Result<void> AppendArithmeticParamDescription(const BlackboardKeyType& type, int32 intValue,
                                              float floatValue, const ValueContext& context,
                                              String& out) noexcept {
    switch (type.kind) {
    case BlackboardKeyKind::Int:
        return AppendFormatted(out, "{}", intValue);
    case BlackboardKeyKind::Float:
        return AppendFormatted(out, "{:.6f}", floatValue);
    case BlackboardKeyKind::Enum:
        return AppendEnumValue(context.types, type.enumType, intValue, out);
    default:
        return Result<void>::Success();
    }
}

} // namespace blackboard

} // namespace rocks
