#include "PlumeEnginePorts.h"
#include "PlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEngineModulePorts.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

// 멤버 포트 핀·exec 핀과 겹치면 안 되는 예약 이름이다(9.7.4절 — 기존 Call 맵 핀 이름).
constexpr StringView ExecInputPinName = "Source";
constexpr StringView ExecOutputPinName = "Dest";

struct PortEntry {
    PlumeTypeId type;
    PlumePortClassDesc desc;
};

// 정적 저장소에 만들고 소멸자를 부르지 않는다(다른 정적 객체의 소멸 중에도 조회가 된다).
struct PortState {
    platform::Mutex mutex;
    PortEntry entries[PlumeMaxPortClasses];
    platform::Atomic<uint32> published{0};
};

struct PortStorage {
    PortStorage() noexcept : state(InitializeAt<PortState>(bytes)) {
    }

    alignas(PortState) unsigned char bytes[sizeof(PortState)];
    PortState* state;
};

PortState& PortRegistryState() noexcept {
    static PortStorage storage;
    return *storage.state;
}

Span<const PortEntry> Published() noexcept {
    PortState& state = PortRegistryState();
    const uint32 count = state.published.Load<platform::MemoryOrder::Acquire>();
    return Span<const PortEntry>(state.entries, count);
}

// 검사 실패 하나를 알리고 InvalidArgument를 돌려준다.
Result<void> Reject(StringView port, StringView function, StringView argument,
                    StringView problem) noexcept {
    Log::Error(LogPlume, "Plume port {Port} function {Function} argument {Argument}: {Problem}",
               port, function, argument, problem);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 리플렉션 클래스 이름에서 namespace를 뺀다("rocks::CurvePort" → "CurvePort").
StringView ShortClassName(StringView name) noexcept {
    const char* text = name.Data();
    usize start = 0;
    for (usize index = 0; index + 1 < name.ByteCount(); ++index) {
        if (text[index] == ':' && text[index + 1] == ':') {
            start = index + 2;
        }
    }

    return name.SliceBytes(start, name.ByteCount() - start);
}

bool Contains(StringView text, char value) noexcept {
    for (const char character : text) {
        if (character == value) {
            return true;
        }
    }

    return false;
}

bool SameDesc(const PlumePortClassDesc& left, const PlumePortClassDesc& right) noexcept {
    return left.objectType == right.objectType && left.functions.Data() == right.functions.Data() &&
           left.functions.Size() == right.functions.Size() &&
           left.memberPinName == right.memberPinName && left.targets == right.targets &&
           left.upgrade == right.upgrade && left.instanceDataSize == right.instanceDataSize &&
           left.runtime == right.runtime && left.classFlags == right.classFlags &&
           left.issueKinds.Data() == right.issueKinds.Data() &&
           left.issueKinds.Size() == right.issueKinds.Size() &&
           left.collectIssues == right.collectIssues && left.gpu == right.gpu;
}

// 문제 종류 테이블을 본다(09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절).
Result<void> CheckIssueKinds(StringView port, const PlumePortClassDesc& desc) noexcept {
    if (desc.issueKinds.IsEmpty() != (desc.collectIssues == nullptr)) {
        return Reject(port, StringView(), StringView(),
                      "the issue kind table and the issue collector must be given together");
    }

    for (usize index = 0; index < desc.issueKinds.Size(); ++index) {
        const PlumePortIssueKindDesc& kind = desc.issueKinds[index];
        if (kind.summary.key.IsEmpty() || kind.message.key.IsEmpty()) {
            return Reject(port, StringView(), StringView(), "an issue kind text key is empty");
        }

        if (static_cast<uint8>(kind.severity) > static_cast<uint8>(PlumePortIssueSeverity::Info)) {
            return Reject(port, StringView(), kind.summary.key, "the issue severity is unknown");
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (desc.issueKinds[earlier].kind == kind.kind) {
                return Reject(port, StringView(), kind.summary.key,
                              "the issue kind number is used twice");
            }
        }
    }

    return Result<void>::Success();
}

// GPU 서술을 본다(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.1절): targets에 Gpu가 있는 함수와 서술
// 함수가 이름으로 하나씩 맞고, class Gpu bit는 GPU 함수가 있을 때만이다.
Result<void> CheckGpu(StringView port, const PlumePortClassDesc& desc) noexcept {
    usize gpuFunctions = 0;
    for (const PlumePortFunction& function : desc.functions) {
        if (!HasAllPlumePortTargets(function.targets, PlumePortTargets::Gpu)) {
            continue;
        }

        ++gpuFunctions;
        if (desc.gpu == nullptr) {
            return Reject(port, function.name, StringView(),
                          "a GPU function needs the port GPU description");
        }

        if (!function.specifiers.IsEmpty()) {
            return Reject(port, function.name, StringView(),
                          "a GPU function cannot have specifiers yet");
        }

        usize matches = 0;
        for (const PlumePortGpuFunction& gpu : desc.gpu->functions) {
            matches += gpu.name == function.name ? 1 : 0;
        }

        if (matches != 1) {
            return Reject(port, function.name, StringView(),
                          "a GPU function must appear once in the port GPU description");
        }
    }

    const bool classGpu = HasAllPlumePortTargets(desc.targets, PlumePortTargets::Gpu);
    if (classGpu != (gpuFunctions > 0)) {
        return Reject(port, StringView(), StringView(),
                      "the port GPU target must match its GPU functions");
    }

    if (desc.gpu == nullptr) {
        return Result<void>::Success();
    }

    const PlumePortGpuDesc& gpu = *desc.gpu;
    if (gpu.include.IsEmpty() || gpu.include.Data()[0] != '/' || gpu.words == 0 ||
        gpu.words > PlumePortGpuMaxWords || gpu.functions.Size() != gpuFunctions) {
        return Reject(port, StringView(), gpu.include,
                      "the port GPU description include, word count or function list is not "
                      "valid");
    }

    for (const PlumePortGpuFunction& function : gpu.functions) {
        if (function.hlsl.IsEmpty()) {
            return Reject(port, function.name, StringView(), "a GPU function HLSL name is empty");
        }
    }

    return Result<void>::Success();
}

bool KnownTargets(PlumePortTargets targets) noexcept {
    const uint8 bits = static_cast<uint8>(targets);
    return bits != 0 && (bits & ~PlumePortKnownTargets) == 0;
}

uint32 ComponentCount(const PlumeTypeLayout& layout) noexcept {
    return static_cast<uint32>(layout.floatOffsets.Size() + layout.halfOffsets.Size() +
                               layout.int32Offsets.Size());
}

// 입력 기본값 성분을 본다(9.7.3절): 비었거나 layout 성분 수와 같고, bool은 0·1, enum은 등록 값.
bool ValidDefault(const PlumePortArgument& argument, PlumeTypeId type,
                  const PlumeTypeLayout& layout) noexcept {
    if (argument.defaultFloats.IsEmpty() && argument.defaultInts.IsEmpty()) {
        return true;
    }

    if (argument.defaultFloats.Size() != layout.floatOffsets.Size() + layout.halfOffsets.Size() ||
        argument.defaultInts.Size() != layout.int32Offsets.Size()) {
        return false;
    }

    if (type == PlumeTypes::Bool) {
        return argument.defaultInts[0] == 0 || argument.defaultInts[0] == 1;
    }

    if (layout.typeClass == PlumeTypeClass::Enum) {
        for (const PlumeEnumValue& value : PlumeTypeRegistry::EnumValues(type)) {
            if (value.value == argument.defaultInts[0]) {
                return true;
            }
        }

        return false;
    }

    return true;
}

// 인자 목록 하나(입력 또는 출력)를 본다. 성분 합을 components에 더한다.
Result<void> CheckArguments(StringView port, const PlumePortClassDesc& desc,
                            const PlumePortFunction& function,
                            Span<const PlumePortArgument> arguments, bool inputs,
                            uint32& components) noexcept {
    for (usize index = 0; index < arguments.Size(); ++index) {
        const PlumePortArgument& argument = arguments[index];
        if (argument.name.IsEmpty()) {
            return Reject(port, function.name, argument.name, "the argument name is empty");
        }

        for (usize other = 0; other < index; ++other) {
            if (EqualsIgnoringAsciiCase(arguments[other].name, argument.name)) {
                return Reject(port, function.name, argument.name,
                              "the argument name is used twice");
            }
        }

        if (EqualsIgnoringAsciiCase(argument.name, desc.memberPinName) ||
            EqualsIgnoringAsciiCase(argument.name, ExecInputPinName) ||
            EqualsIgnoringAsciiCase(argument.name, ExecOutputPinName)) {
            return Reject(port, function.name, argument.name,
                          "the argument name is reserved for the port or exec pins");
        }

        auto type = PlumeTypeRegistry::Find(argument.type);
        const PlumeTypeLayout* layout = type ? PlumeTypeRegistry::Layout(type.Value()) : nullptr;
        if (layout == nullptr || !layout->IsDataSetType()) {
            return Reject(port, function.name, argument.name,
                          "the argument type is not a registered data set type");
        }

        if (!inputs && (!argument.defaultFloats.IsEmpty() || !argument.defaultInts.IsEmpty())) {
            return Reject(port, function.name, argument.name, "an output has a default value");
        }

        if (inputs && !ValidDefault(argument, type.Value(), *layout)) {
            return Reject(port, function.name, argument.name,
                          "the default value does not match the argument type");
        }

        components += ComponentCount(*layout);
    }

    if (components > PlumeMaxPortFunctionComponents) {
        return Reject(port, function.name, StringView(),
                      inputs ? "the inputs have more than 255 components"
                             : "the outputs have more than 255 components");
    }

    return Result<void>::Success();
}

Result<void> CheckFunction(StringView port, const PlumePortClassDesc& desc, usize index) noexcept {
    const PlumePortFunction& function = desc.functions[index];
    if (function.name.IsEmpty() || Contains(function.name, '.')) {
        return Reject(port, function.name, StringView(), "the function name is empty or has a '.'");
    }

    for (usize other = 0; other < index; ++other) {
        if (EqualsIgnoringAsciiCase(desc.functions[other].name, function.name)) {
            return Reject(port, function.name, StringView(), "the function name is used twice");
        }
    }

    if (!KnownTargets(function.targets) ||
        !HasAllPlumePortTargets(desc.targets, function.targets)) {
        return Reject(port, function.name, StringView(),
                      "the function targets are empty or outside the port targets");
    }

    const uint16 flags = static_cast<uint16>(function.flags);
    if ((flags & ~PlumePortKnownFunctionFlags) != 0 ||
        !HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::Member)) {
        return Reject(port, function.name, StringView(),
                      "the function flags have unknown bits or no Member bit");
    }

    if ((function.roles & ~PlumePortAllowedRoleBits) != 0) {
        return Reject(port, function.name, StringView(),
                      "the function roles have a bit that is not a visible stage");
    }

    for (usize specifier = 0; specifier < function.specifiers.Size(); ++specifier) {
        const StringView key = function.specifiers[specifier].key;
        if (key.IsEmpty()) {
            return Reject(port, function.name, key, "a specifier key is empty");
        }

        for (usize other = 0; other < specifier; ++other) {
            if (EqualsIgnoringAsciiCase(function.specifiers[other].key, key)) {
                return Reject(port, function.name, key, "a specifier key is used twice");
            }
        }
    }

    // 태그 생성 함수의 specifier는 하나다(접두 — Docs/Design/Plume/09-DataPorts/
    // 09.19-Pu8g2DebugDrawPort.ko.md 9.19.3절, UE GenerateCompilerTagPrefix).
    if (HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::CompileTagGenerator) &&
        function.specifiers.Size() != 1) {
        return Reject(port, function.name, StringView(),
                      "a compile tag generator does not have exactly one specifier");
    }

    // 가변 핀이 받는 타입은 등록된 static 아닌 타입이고, 가변 flag가 없으면 목록도 없다(12.15.3절).
    const bool variadic =
        HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::VariadicInputs) ||
        HasPlumePortFunctionFlag(function.flags, PlumePortFunctionFlags::VariadicOutputs);
    if (!variadic && !function.variadicTypes.IsEmpty()) {
        return Reject(port, function.name, StringView(),
                      "a function without variadic pins lists variadic types");
    }

    for (const StringView type : function.variadicTypes) {
        auto found = PlumeTypeRegistry::Find(type);
        const PlumeTypeLayout* layout = found ? PlumeTypeRegistry::Layout(found.Value()) : nullptr;
        if (layout == nullptr || !layout->IsDataSetType()) {
            return Reject(port, function.name, type, "a variadic type is not a value type");
        }
    }

    uint32 inputComponents = 0;
    if (auto checked = CheckArguments(port, desc, function, function.inputs, true, inputComponents);
        !checked) {
        return checked;
    }

    uint32 outputComponents = 0;
    return CheckArguments(port, desc, function, function.outputs, false, outputComponents);
}

Result<void> CheckDesc(StringView port, const PlumePortClassDesc& desc) noexcept {
    if (desc.memberPinName.IsEmpty()) {
        return Reject(port, StringView(), StringView(), "the member pin name is empty");
    }

    if (EqualsIgnoringAsciiCase(desc.memberPinName, ExecInputPinName) ||
        EqualsIgnoringAsciiCase(desc.memberPinName, ExecOutputPinName)) {
        return Reject(port, StringView(), desc.memberPinName,
                      "the member pin name is reserved for the exec pins");
    }

    if (!KnownTargets(desc.targets)) {
        return Reject(port, StringView(), StringView(), "the port targets are empty or unknown");
    }

    if (desc.instanceDataSize > PlumePortMaxInstanceDataSize) {
        return Reject(port, StringView(), StringView(), "the instance data size is too large");
    }

    if ((static_cast<uint8>(desc.runtime) & ~PlumePortKnownRuntimeFlags) != 0) {
        return Reject(port, StringView(), StringView(), "the runtime flags are unknown");
    }

    if ((static_cast<uint8>(desc.classFlags) & ~PlumePortKnownClassFlags) != 0) {
        return Reject(port, StringView(), StringView(), "the class flags are unknown");
    }

    for (usize index = 0; index < desc.functions.Size(); ++index) {
        if (auto checked = CheckFunction(port, desc, index); !checked) {
            return checked;
        }
    }

    if (auto gpu = CheckGpu(port, desc); !gpu) {
        return gpu;
    }

    return CheckIssueKinds(port, desc);
}

} // namespace

namespace {

// 다른 include를 쓰는 게시된 GPU 서술과 HLSL 이름이 겹치는지 본다(8.28.1절 — 한 kernel에 두
// 포트가 만나도 재정의·overload가 생기지 않게). 같은 include끼리는 같은 이름을 함께 쓴다.
bool GpuNameClash(const PlumePortGpuDesc& left, const PlumePortGpuDesc& right) noexcept {
    if (left.include == right.include) {
        return false;
    }

    for (const PlumePortGpuFunction& leftFunction : left.functions) {
        for (const PlumePortGpuFunction& rightFunction : right.functions) {
            if (leftFunction.hlsl == rightFunction.hlsl) {
                return true;
            }
        }
    }

    return false;
}

// 검사를 마친 서술을 게시한다. engine이면 엔진 포트 이름 예약을 건너뛴 타입 등록이다(9.11.7절).
Result<PlumeTypeId> PublishDesc(StringView name, const PlumePortClassDesc& desc,
                                bool engine) noexcept {
    if (auto checked = CheckDesc(name, desc); !checked) {
        return Result<PlumeTypeId>::Failure(checked.Error());
    }

    PortState& state = PortRegistryState();
    platform::LockGuard<platform::Mutex> lock(state.mutex);
    const uint32 count = state.published.Load<platform::MemoryOrder::Relaxed>();
    for (uint32 index = 0; index < count; ++index) {
        const PortEntry& existing = state.entries[index];
        if (existing.desc.objectType == desc.objectType) {
            if (SameDesc(existing.desc, desc)) {
                return Result<PlumeTypeId>::Success(existing.type);
            }

            Log::Error(LogPlume,
                       "Plume port class {Port} is already registered with another "
                       "description",
                       name);
            return Result<PlumeTypeId>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (desc.gpu != nullptr) {
        for (uint32 index = 0; index < count; ++index) {
            const PlumePortGpuDesc* existing = state.entries[index].desc.gpu;
            if (existing != nullptr && GpuNameClash(*existing, *desc.gpu)) {
                Log::Error(LogPlume,
                           "Plume port class {Port} uses a GPU HLSL function name of another "
                           "port include",
                           name);
                return Result<PlumeTypeId>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    if (count >= PlumeMaxPortClasses) {
        return Result<PlumeTypeId>::Failure(ErrorCode::CapacityExceeded);
    }

    auto type =
        engine ? detail::RegisterEnginePortType(name) : PlumeTypeRegistry::RegisterDataPort(name);
    if (!type) {
        if (type.Error() == ErrorCode::AlreadyExists) {
            Log::Error(LogPlume, "Plume port type name {Port} is already used by another type",
                       name);
        }

        return type;
    }

    state.entries[count] = PortEntry{type.Value(), desc};
    state.published.Store<platform::MemoryOrder::Release>(count + 1);
    return type;
}

} // namespace

namespace detail {

Result<PlumeTypeId> RegisterEnginePort(const PlumePortClassDesc& desc, StringView name) noexcept {
    // 공개 Register와 같은 차례: 엔진 타입(enum·struct)을 먼저 올린다.
    if (auto engine = RegisterPlumeEngineTypes(); !engine) {
        return Result<PlumeTypeId>::Failure(engine.Error());
    }

    return PublishDesc(name, desc, true);
}

Result<PlumeTypeId> RegisterPlumeEngineModulePortClass(const PlumePortClassDesc& desc,
                                                       TypeId classType, StringView name) noexcept {
    if (desc.objectType != classType) {
        Log::Error(LogPlume, "Plume engine module port {Port} has a description for another class",
                   name);
        return Result<PlumeTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    return RegisterEnginePort(desc, name);
}

} // namespace detail

Result<PlumeTypeId> PlumePortRegistry::Register(TypeRegistry& types,
                                                const PlumePortClassDesc& desc) noexcept {
    // 엔진 타입(enum·struct)을 먼저 올린다. 포트 이름이 나중 엔진 타입 등록을 막지 않게 한다.
    if (auto engine = RegisterPlumeEngineTypes(); !engine) {
        return Result<PlumeTypeId>::Failure(engine.Error());
    }

    // 엔진 포트 class면 엔진 등록을 먼저 한다(같은 서술이면 아래에서 기존 타입 — 9.11.7절).
    if (detail::IsPlumeEnginePortClass(desc.objectType)) {
        if (auto engine = detail::RegisterPlumeEnginePorts(); !engine) {
            return Result<PlumeTypeId>::Failure(engine.Error());
        }
    }

    auto lease = types.AcquireDerivedClass(desc.objectType, TypeIdOf<PlumeDataPort>());
    if (!lease) {
        if (lease.Error() == ErrorCode::NotFound || lease.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogPlume, "Plume port class is not a registered PlumeDataPort class");
            return Result<PlumeTypeId>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<PlumeTypeId>::Failure(lease.Error());
    }

    const TypeLease& classLease = lease.Value();
    const StringView name = ShortClassName(classLease.Name());
    if (!classLease.IsNativeA(NativeTypeKey<PlumeDataPort>()) ||
        HasFlag(classLease.Schema().flags, TypeFlags::Abstract)) {
        Log::Error(LogPlume, "Plume port class {Port} is abstract or not a native PlumeDataPort",
                   name);
        return Result<PlumeTypeId>::Failure(ErrorCode::InvalidArgument);
    }

    return PublishDesc(name, desc, false);
}

uint32 PlumePortRegistry::PublishedCount() noexcept {
    return static_cast<uint32>(Published().Size());
}

PlumeTypeId PlumePortRegistry::PublishedTypeAt(uint32 index) noexcept {
    const Span<const PortEntry> published = Published();
    return index < published.Size() ? published[index].type : PlumeTypeId{};
}

const PlumePortClassDesc* PlumePortRegistry::Find(PlumeTypeId type) noexcept {
    for (const PortEntry& entry : Published()) {
        if (entry.type == type) {
            return &entry.desc;
        }
    }

    return nullptr;
}

namespace {

Result<PlumeTypeId> FindPublishedObjectType(TypeId objectType) noexcept {
    for (const PortEntry& entry : Published()) {
        if (entry.desc.objectType == objectType) {
            return Result<PlumeTypeId>::Success(entry.type);
        }
    }

    return Result<PlumeTypeId>::Failure(ErrorCode::NotFound);
}

} // namespace

Result<PlumeTypeId> PlumePortRegistry::FindByObjectType(TypeId objectType) noexcept {
    auto found = FindPublishedObjectType(objectType);
    if (found || !detail::IsPlumeEnginePortClass(objectType)) {
        return found;
    }

    // 엔진 포트는 처음 찾을 때 등록한다(9.11.7절 — PUD271).
    if (auto registered = detail::RegisterPlumeEnginePorts(); !registered) {
        return Result<PlumeTypeId>::Failure(registered.Error());
    }

    return FindPublishedObjectType(objectType);
}

const PlumePortFunction* PlumePortRegistry::FindFunction(PlumeTypeId type,
                                                         StringView function) noexcept {
    const PlumePortClassDesc* desc = Find(type);
    if (desc == nullptr) {
        return nullptr;
    }

    for (const PlumePortFunction& entry : desc->functions) {
        if (entry.name == function) {
            return &entry;
        }
    }

    return nullptr;
}

const PlumePortIssueKindDesc* PlumePortRegistry::FindIssueKind(PlumeTypeId type,
                                                               uint32 kind) noexcept {
    const PlumePortClassDesc* desc = Find(type);
    if (desc == nullptr) {
        return nullptr;
    }

    for (const PlumePortIssueKindDesc& entry : desc->issueKinds) {
        if (entry.kind == kind) {
            return &entry;
        }
    }

    return nullptr;
}

bool PlumePortRoleAllowed(uint32 roles, PlumeScriptRole role) noexcept {
    // 보간 생성은 입자 생성과 같은 자리다(UE IsEquivalentUsage).
    const PlumeScriptRole effective =
        role == PlumeScriptRole::ParticleSpawnInterpolated ? PlumeScriptRole::ParticleSpawn : role;
    const uint32 bit = PlumePortRoleBit(effective);
    if ((bit & PlumePortAllowedRoleBits) == 0) {
        return false;
    }

    return roles == 0 || (roles & bit) != 0;
}

} // namespace rocks
