#include "PlumeAllocator.h"
#include "PlumeEnginePorts.h"
#include "PlumeEngineTypeTable.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

constexpr uint16 FloatOffsets[] = {0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60};
constexpr uint16 Int32Offsets[] = {0, 4, 8};
constexpr uint16 HalfOffsets[] = {0, 2, 4, 6};
constexpr uint32 MaxStructBytes = 0xFFFF; // 성분 offset이 uint16이다
constexpr uint32 StructAlignment = 4;

constexpr PlumeTypeLayout NumericFloats(uint32 count) noexcept {
    PlumeTypeLayout layout;
    layout.typeClass = PlumeTypeClass::Numeric;
    layout.valueBytes = count * 4;
    layout.valueAlignment = 4;
    layout.floatOffsets = Span<const uint16>(FloatOffsets, count);
    return layout;
}

constexpr PlumeTypeLayout NumericInts(uint32 count) noexcept {
    PlumeTypeLayout layout;
    layout.typeClass = PlumeTypeClass::Numeric;
    layout.valueBytes = count * 4;
    layout.valueAlignment = 4;
    layout.int32Offsets = Span<const uint16>(Int32Offsets, count);
    return layout;
}

constexpr PlumeTypeLayout NumericHalves(uint32 count) noexcept {
    PlumeTypeLayout layout;
    layout.typeClass = PlumeTypeClass::Numeric;
    layout.valueBytes = count * 2;
    layout.valueAlignment = 2;
    layout.halfOffsets = Span<const uint16>(HalfOffsets, count);
    return layout;
}

constexpr PlumeTypeLayout OfClass(PlumeTypeClass typeClass, uint32 bytes,
                                  uint32 alignment) noexcept {
    PlumeTypeLayout layout;
    layout.typeClass = typeClass;
    layout.valueBytes = bytes;
    layout.valueAlignment = alignment;
    return layout;
}

struct BuiltinType {
    const char* name;
    PlumeTypeLayout layout;
};

// PlumeTypes 번호 순서다(번호 = index + 1).
constexpr BuiltinType Builtins[] = {
    {"float", NumericFloats(1)},
    {"half", NumericHalves(1)},
    {"vec2", NumericFloats(2)},
    {"vec3", NumericFloats(3)},
    {"vec4", NumericFloats(4)},
    {"halfVec2", NumericHalves(2)},
    {"halfVec3", NumericHalves(3)},
    {"halfVec4", NumericHalves(4)},
    {"color", NumericFloats(4)},
    {"quat", NumericFloats(4)},
    {"matrix", NumericFloats(16)},
    {"position", NumericFloats(3)},
    {"int", NumericInts(1)},
    {"bool", NumericInts(1)},
    {"id", NumericInts(2)},
    {"randInfo", NumericInts(3)},
    {"double", OfClass(PlumeTypeClass::Double, 8, 8)},
    {"object", OfClass(PlumeTypeClass::Object, 0, 1)},
    {"material", OfClass(PlumeTypeClass::Object, 0, 1)},
    {"staticMesh", OfClass(PlumeTypeClass::Object, 0, 1)},
    {"texture", OfClass(PlumeTypeClass::Object, 0, 1)},
    {"renderTarget", OfClass(PlumeTypeClass::Object, 0, 1)},
    {"dataPort", OfClass(PlumeTypeClass::DataPort, 0, 1)},
    {"parameterMap", OfClass(PlumeTypeClass::GraphOnly, 0, 1)},
    {"genericNumeric", OfClass(PlumeTypeClass::GraphOnly, 0, 1)},
    {"wildcard", OfClass(PlumeTypeClass::GraphOnly, 0, 1)},
};

static_assert(sizeof(Builtins) / sizeof(Builtins[0]) == PlumeTypes::BuiltinCount);

// 사용자 타입 하나다. 만든 뒤 게시하므로 게시 뒤에는 바뀌지 않는다(Array 주소 고정).
struct UserType {
    UserType() noexcept
        : name(detail::PlumeAllocator()), floatOffsets(detail::PlumeAllocator()),
          int32Offsets(detail::PlumeAllocator()), halfOffsets(detail::PlumeAllocator()),
          strings(detail::PlumeAllocator()), enumValues(detail::PlumeAllocator()),
          members(detail::PlumeAllocator()) {
    }

    String name;
    PlumeTypeLayout layout;
    Array<uint16> floatOffsets;
    Array<uint16> int32Offsets;
    Array<uint16> halfOffsets;
    Array<String> strings; // 값·성분 이름 사본
    Array<PlumeEnumValue> enumValues;
    Array<PlumeStructMember> members;
    // struct 등록 선택이다(enum은 기본값).
    PlumeStructOptions structOptions;
};

// 정적 저장소에 만들고 소멸자를 부르지 않는다(다른 정적 객체의 소멸 중에도 조회가 된다).
struct RegistryState {
    platform::Mutex mutex;
    UniquePtr<UserType> entries[PlumeTypes::MaxUserTypes];
    platform::Atomic<uint32> published{0};
};

struct RegistryStorage {
    RegistryStorage() noexcept : state(InitializeAt<RegistryState>(bytes)) {
    }

    alignas(RegistryState) unsigned char bytes[sizeof(RegistryState)];
    RegistryState* state;
};

RegistryState& State() noexcept {
    static RegistryStorage storage;
    return *storage.state;
}

const UserType* UserEntry(PlumeTypeId type) noexcept {
    if (type.value < PlumeTypes::FirstUserId) {
        return nullptr;
    }

    const uint32 index = type.value - PlumeTypes::FirstUserId;
    RegistryState& state = State();
    if (index >= state.published.Load<platform::MemoryOrder::Acquire>()) {
        return nullptr;
    }

    return state.entries[index].Get();
}

bool IsBuiltin(PlumeTypeId type) noexcept {
    return type.value >= 1 && type.value <= PlumeTypes::BuiltinCount;
}

bool BuiltinNamed(StringView name) noexcept {
    for (const BuiltinType& builtin : Builtins) {
        if (EqualsIgnoringAsciiCase(name, StringView(builtin.name))) {
            return true;
        }
    }

    return false;
}

uint32 AlignStructOffset(uint32 value, uint32 alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

bool SameEnum(const UserType& existing, Span<const PlumeEnumValue> values) noexcept {
    if (existing.layout.typeClass != PlumeTypeClass::Enum ||
        existing.enumValues.Size() != values.Size()) {
        return false;
    }

    for (usize index = 0; index < values.Size(); ++index) {
        if (!EqualsIgnoringAsciiCase(existing.enumValues[index].name, values[index].name) ||
            existing.enumValues[index].value != values[index].value ||
            existing.enumValues[index].hidden != values[index].hidden) {
            return false;
        }
    }

    return true;
}

bool SameStruct(const UserType& existing, Span<const PlumeStructMember> members,
                PlumeStructOptions options) noexcept {
    if (existing.layout.typeClass != PlumeTypeClass::Struct ||
        existing.members.Size() != members.Size() ||
        existing.structOptions.clearEachFrame != options.clearEachFrame) {
        return false;
    }

    for (usize index = 0; index < members.Size(); ++index) {
        if (!EqualsIgnoringAsciiCase(existing.members[index].name, members[index].name) ||
            existing.members[index].type != members[index].type) {
            return false;
        }
    }

    return true;
}

// 이름들이 비어 있지 않고 서로 다른지 본다(ASCII 대소문자 무시).
template <class Item>
bool DistinctNames(Span<const Item> items) noexcept {
    for (usize index = 0; index < items.Size(); ++index) {
        if (items[index].name.IsEmpty()) {
            return false;
        }

        for (usize other = 0; other < index; ++other) {
            if (EqualsIgnoringAsciiCase(items[index].name, items[other].name)) {
                return false;
            }
        }
    }

    return true;
}

Result<StringView> CopyString(UserType& entry, StringView source) noexcept {
    String copy(detail::PlumeAllocator());
    if (auto assigned = copy.TryAssign(source); !assigned) {
        return Result<StringView>::Failure(assigned.Error());
    }

    // 호출자가 strings 용량을 미리 잡아 두므로 앞 원소가 옮겨지지 않는다. String은 byte를 힙에 두어
    // 이동해도 View가 그대로지만 용량을 잡는 쪽이 가정이 적다.
    if (auto pushed = entry.strings.TryPushBack(Move(copy)); !pushed) {
        return Result<StringView>::Failure(pushed.Error());
    }

    return Result<StringView>::Success(entry.strings[entry.strings.Size() - 1].View());
}

Result<void> AppendOffsets(Array<uint16>& target, Span<const uint16> source, uint32 base) noexcept {
    for (const uint16 offset : source) {
        const uint32 placed = base + offset;
        if (placed > MaxStructBytes) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = target.TryPushBack(static_cast<uint16>(placed)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void FinishLayoutSpans(UserType& entry) noexcept {
    entry.layout.floatOffsets = entry.floatOffsets.View();
    entry.layout.int32Offsets = entry.int32Offsets.View();
    entry.layout.halfOffsets = entry.halfOffsets.View();
}

Result<void> BuildEnum(UserType& entry, Span<const PlumeEnumValue> values) noexcept {
    if (auto reserved = entry.enumValues.TryReserve(values.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = entry.strings.TryReserve(values.Size()); !reserved) {
        return reserved;
    }

    for (const PlumeEnumValue& value : values) {
        auto name = CopyString(entry, value.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = entry.enumValues.TryPushBack({name.Value(), value.value, value.hidden});
            !pushed) {
            return pushed;
        }
    }

    if (auto pushed = entry.int32Offsets.TryPushBack(0); !pushed) {
        return pushed;
    }

    entry.layout.typeClass = PlumeTypeClass::Enum;
    entry.layout.valueBytes = 4;
    entry.layout.valueAlignment = 4;
    FinishLayoutSpans(entry);
    return Result<void>::Success();
}

Result<void> BuildStruct(UserType& entry, Span<const PlumeStructMember> members,
                         PlumeStructOptions options) noexcept {
    if (auto reserved = entry.strings.TryReserve(members.Size()); !reserved) {
        return reserved;
    }

    entry.structOptions = options;
    uint32 offset = 0;
    for (const PlumeStructMember& member : members) {
        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(member.type);
        if (layout == nullptr || !layout->IsDataSetType()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        offset = AlignStructOffset(offset, layout->valueAlignment);
        if (auto placed = AppendOffsets(entry.floatOffsets, layout->floatOffsets, offset);
            !placed) {
            return placed;
        }

        if (auto placed = AppendOffsets(entry.int32Offsets, layout->int32Offsets, offset);
            !placed) {
            return placed;
        }

        if (auto placed = AppendOffsets(entry.halfOffsets, layout->halfOffsets, offset); !placed) {
            return placed;
        }

        offset += layout->valueBytes;
        auto name = CopyString(entry, member.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto pushed = entry.members.TryPushBack({name.Value(), member.type}); !pushed) {
            return pushed;
        }
    }

    const uint32 bytes = AlignStructOffset(offset, StructAlignment);
    if (bytes > MaxStructBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    entry.layout.typeClass = PlumeTypeClass::Struct;
    entry.layout.valueBytes = bytes;
    entry.layout.valueAlignment = StructAlignment;
    FinishLayoutSpans(entry);
    return Result<void>::Success();
}

// 같은 이름이 있으면 같은 정의인지 보고(Same(existing)), 없으면 만들어(Build(entry)) 게시한다.
template <class Same, class Build>
Result<PlumeTypeId> Publish(StringView name, Same same, Build build) noexcept {
    if (BuiltinNamed(name)) {
        return Result<PlumeTypeId>::Failure(ErrorCode::AlreadyExists);
    }

    RegistryState& state = State();
    platform::LockGuard<platform::Mutex> lock(state.mutex);
    const uint32 count = state.published.Load<platform::MemoryOrder::Relaxed>();
    for (uint32 index = 0; index < count; ++index) {
        const UserType& existing = *state.entries[index];
        if (EqualsIgnoringAsciiCase(existing.name.View(), name)) {
            if (same(existing)) {
                return Result<PlumeTypeId>::Success(PlumeTypeId{PlumeTypes::FirstUserId + index});
            }

            return Result<PlumeTypeId>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (count >= PlumeTypes::MaxUserTypes) {
        return Result<PlumeTypeId>::Failure(ErrorCode::CapacityExceeded);
    }

    auto created = UniquePtr<UserType>::TryMake(detail::PlumeAllocator());
    if (!created) {
        return Result<PlumeTypeId>::Failure(created.Error());
    }

    UserType& entry = *created.Value();
    if (auto assigned = entry.name.TryAssign(name); !assigned) {
        return Result<PlumeTypeId>::Failure(assigned.Error());
    }

    if (auto built = build(entry); !built) {
        return Result<PlumeTypeId>::Failure(built.Error());
    }

    // 항목은 프로세스 끝까지 남는다(상태를 소멸시키지 않으므로 조회 결과가 계속 유효하다).
    state.entries[count] = Move(created.Value());
    state.published.Store<platform::MemoryOrder::Release>(count + 1);
    return Result<PlumeTypeId>::Success(PlumeTypeId{PlumeTypes::FirstUserId + count});
}

// 항목(값·성분) 목록이 있는 타입을 검사한 뒤 게시한다.
template <class Item, class Same, class Build>
Result<PlumeTypeId> Register(StringView name, Span<const Item> items, Same same,
                             Build build) noexcept {
    if (name.IsEmpty() || items.IsEmpty() || !DistinctNames(items)) {
        return Result<PlumeTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    return Publish(
        name, [&](const UserType& existing) noexcept { return same(existing, items); },
        [&](UserType& entry) noexcept { return build(entry, items); });
}

} // namespace

namespace {

// 엔진 포트 이름은 늦게 등록되므로 공개 등록에서 예약한다(9.11.7절 — 다른 등록이 먼저 차지하지
// 않게). 내부 엔진 포트 등록(RegisterEnginePortType)만 그 이름을 쓴다.
bool ReservedForEnginePort(StringView name) noexcept {
    return detail::IsPlumeEnginePortName(name);
}

Result<PlumeTypeId> PublishDataPort(StringView name) noexcept {
    if (name.IsEmpty()) {
        return Result<PlumeTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    return Publish(
        name,
        [](const UserType& existing) noexcept {
            // 같은 이름은 늘 겹침이다(포트 등록표가 class마다 한 번만 부른다 — 다른 class가 같은
            // 이름을 조용히 차지하지 않게).
            (void)existing;
            return false;
        },
        [](UserType& entry) noexcept {
            entry.layout.typeClass = PlumeTypeClass::DataPort;
            entry.layout.valueBytes = 0;
            entry.layout.valueAlignment = 1;
            FinishLayoutSpans(entry);
            return Result<void>::Success();
        });
}

} // namespace

Result<PlumeTypeId> PlumeTypeRegistry::RegisterEnum(StringView name,
                                                    Span<const PlumeEnumValue> values) noexcept {
    if (ReservedForEnginePort(name)) {
        return Result<PlumeTypeId>::Failure(ErrorCode::AlreadyExists);
    }

    return Register(name, values, SameEnum, BuildEnum);
}

Result<PlumeTypeId> PlumeTypeRegistry::RegisterStruct(StringView name,
                                                      Span<const PlumeStructMember> members,
                                                      PlumeStructOptions options) noexcept {
    if (ReservedForEnginePort(name)) {
        return Result<PlumeTypeId>::Failure(ErrorCode::AlreadyExists);
    }

    return Register(
        name, members,
        [options](const UserType& existing, Span<const PlumeStructMember> items) noexcept {
            return SameStruct(existing, items, options);
        },
        [options](UserType& entry, Span<const PlumeStructMember> items) noexcept {
            return BuildStruct(entry, items, options);
        });
}

Result<PlumeTypeId> PlumeTypeRegistry::RegisterDataPort(StringView name) noexcept {
    if (ReservedForEnginePort(name)) {
        return Result<PlumeTypeId>::Failure(ErrorCode::AlreadyExists);
    }

    return PublishDataPort(name);
}

Result<PlumeTypeId> detail::RegisterEnginePortType(StringView name) noexcept {
    return PublishDataPort(name);
}

namespace {

Result<PlumeTypeId> RegistryFindRegistered(StringView name) noexcept {
    for (uint32 index = 0; index < PlumeTypes::BuiltinCount; ++index) {
        if (EqualsIgnoringAsciiCase(name, StringView(Builtins[index].name))) {
            return Result<PlumeTypeId>::Success(PlumeTypeId{index + 1});
        }
    }

    RegistryState& state = State();
    const uint32 count = state.published.Load<platform::MemoryOrder::Acquire>();
    for (uint32 index = 0; index < count; ++index) {
        if (EqualsIgnoringAsciiCase(state.entries[index]->name.View(), name)) {
            return Result<PlumeTypeId>::Success(PlumeTypeId{PlumeTypes::FirstUserId + index});
        }
    }

    return Result<PlumeTypeId>::Failure(ErrorCode::NotFound);
}

} // namespace

Result<PlumeTypeId> PlumeTypeRegistry::Find(StringView name) noexcept {
    auto found = RegistryFindRegistered(name);
    if (detail::IsPlumeEnginePortName(name) &&
        (!found || PlumePortRegistry::Find(found.Value()) == nullptr)) {
        // 엔진 포트는 처음 찾을 때 등록한다(9.11.7절 — PUD271). 타입은 있는데 포트 서술이 아직
        // 게시 전이면(다른 스레드가 등록 중) 등록이 그 스레드를 기다려 기존 타입을 돌려준다. 등록
        // 길은 내장 인자 타입만 찾으므로 여기로 되돌아오지 않는다.
        if (auto registered = detail::RegisterPlumeEnginePorts(); !registered) {
            return Result<PlumeTypeId>::Failure(registered.Error());
        }

        return RegistryFindRegistered(name);
    }

    if (found || found.Error() != ErrorCode::NotFound || !detail::IsPlumeEngineTypeName(name)) {
        return found;
    }

    // 엔진 타입은 처음 찾을 때 한꺼번에 등록한다(06.12.15절 라이브러리 enum — 가져오기·편집기가
    // 등록을 따로 부르지 않아도 그래프 핀 타입이 풀린다). 등록은 RegisterEnum·RegisterStruct만
    // 부르므로 여기로 되돌아오지 않는다.
    if (auto registered = RegisterPlumeEngineTypes(); !registered) {
        return Result<PlumeTypeId>::Failure(registered.Error());
    }

    return RegistryFindRegistered(name);
}

const PlumeTypeLayout* PlumeTypeRegistry::Layout(PlumeTypeId type) noexcept {
    if (IsBuiltin(type)) {
        return &Builtins[type.value - 1].layout;
    }

    const UserType* entry = UserEntry(type);
    return entry == nullptr ? nullptr : &entry->layout;
}

StringView PlumeTypeRegistry::Name(PlumeTypeId type) noexcept {
    if (IsBuiltin(type)) {
        return StringView(Builtins[type.value - 1].name);
    }

    const UserType* entry = UserEntry(type);
    return entry == nullptr ? StringView() : entry->name.View();
}

Span<const PlumeEnumValue> PlumeTypeRegistry::EnumValues(PlumeTypeId type) noexcept {
    const UserType* entry = UserEntry(type);
    return entry == nullptr ? Span<const PlumeEnumValue>() : entry->enumValues.View();
}

Span<const PlumeStructMember> PlumeTypeRegistry::StructMembers(PlumeTypeId type) noexcept {
    const UserType* entry = UserEntry(type);
    return entry == nullptr ? Span<const PlumeStructMember>() : entry->members.View();
}

bool PlumeTypeRegistry::ClearsEachFrame(PlumeTypeId type) noexcept {
    const UserType* entry = UserEntry(type);
    return entry != nullptr && entry->layout.typeClass == PlumeTypeClass::Struct &&
           entry->structOptions.clearEachFrame;
}

} // namespace rocks
