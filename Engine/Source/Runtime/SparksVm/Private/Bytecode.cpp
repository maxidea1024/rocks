#include <SparksVm/Bytecode.h>

#include <Core/Math/MathUtility.h>

// 참조 표 종류의 이름이다(덤프).

namespace rocks::sparks {

const char* BytecodeCVarKindName(BytecodeCVarKind kind) noexcept {
    switch (kind) {
    case BytecodeCVarKind::Bool:
        return "bool";
    case BytecodeCVarKind::Int:
        return "int";
    case BytecodeCVarKind::Float:
        return "float";
    case BytecodeCVarKind::String:
        return "string";
    case BytecodeCVarKind::Count:
        break;
    }

    return "?";
}

const char* BytecodeEditNumberKindName(BytecodeEditNumberKind kind) noexcept {
    switch (kind) {
    case BytecodeEditNumberKind::Int:
        return "int";
    case BytecodeEditNumberKind::UInt:
        return "uint";
    case BytecodeEditNumberKind::Float:
        return "float";
    case BytecodeEditNumberKind::Count:
        break;
    }

    return "?";
}

const char* BytecodeNetConditionName(BytecodeNetCondition condition) noexcept {
    switch (condition) {
    case BytecodeNetCondition::None:
        return "everyone";
    case BytecodeNetCondition::OwnerOnly:
        return "owner-only";
    case BytecodeNetCondition::SkipOwner:
        return "skip-owner";
    case BytecodeNetCondition::InitialOnly:
        return "initial-only";
    case BytecodeNetCondition::Count:
        break;
    }

    return "?";
}

const char* BytecodeElementEventName(BytecodeElementEvent event) noexcept {
    switch (event) {
    case BytecodeElementEvent::None:
        return "";
    case BytecodeElementEvent::Removed:
        return "ItemRemoved";
    case BytecodeElementEvent::Added:
        return "ItemAdded";
    case BytecodeElementEvent::Changed:
        return "ItemChanged";
    case BytecodeElementEvent::Reset:
        return "Reset";
    case BytecodeElementEvent::Count:
        break;
    }

    return "?";
}

const char* BytecodeRpcTargetName(BytecodeRpcTarget target) noexcept {
    switch (target) {
    case BytecodeRpcTarget::Server:
        return "Server";
    case BytecodeRpcTarget::AllClients:
        return "AllClients";
    case BytecodeRpcTarget::OwnerClient:
        return "OwnerClient";
    case BytecodeRpcTarget::Count:
        break;
    }

    return "?";
}

BytecodeNetContainer BytecodeNetContainerOf(StringView type) noexcept {
    return type.StartsWith("NetArray<")  ? BytecodeNetContainer::Array
           : type.StartsWith("NetList<") ? BytecodeNetContainer::List
           : type.StartsWith("NetMap<")  ? BytecodeNetContainer::Map
           : type.StartsWith("NetSet<")  ? BytecodeNetContainer::Set
                                         : BytecodeNetContainer::None;
}

bool BytecodeHasElementEvent(StringView type, BytecodeElementEvent event) noexcept {
    const BytecodeNetContainer kind = BytecodeNetContainerOf(type);
    return kind != BytecodeNetContainer::None && event != BytecodeElementEvent::None &&
           event < BytecodeElementEvent::Count &&
           (kind != BytecodeNetContainer::Set || event != BytecodeElementEvent::Changed);
}

namespace {

double NetRangeStepCount(double minimum, double maximum, double precision) noexcept {
    constexpr double DoubleEpsilon = 0x1p-52;
    constexpr double MaxTolerance = 0.25;
    const double ratio = (maximum - minimum) / precision;
    const double nearest = math::Floor(ratio + 0.5);
    const double tolerance =
        4.0 * DoubleEpsilon * ((math::Abs(minimum) + math::Abs(maximum)) / precision);
    const bool whole = nearest >= 1.0 && math::Abs(ratio - nearest) <=
                                             (tolerance < MaxTolerance ? tolerance : MaxTolerance);
    return whole ? nearest : math::Ceil(ratio);
}

} // namespace

uint64 BytecodeNetRangeSteps(double minimum, double maximum, double precision) noexcept {
    ROCKS_ASSERT(BytecodeNetRangeFits(minimum, maximum, precision));
    return static_cast<uint64>(NetRangeStepCount(minimum, maximum, precision));
}

bool BytecodeNetRangeFits(double minimum, double maximum, double precision) noexcept {
    constexpr double MaxSteps = 0xFFFF'FFFF;
    const double span = maximum - minimum;
    return math::IsFinite(minimum) && math::IsFinite(maximum) && math::IsFinite(precision) &&
           math::IsFinite(span) && span > 0.0 && precision > 0.0 &&
           NetRangeStepCount(minimum, maximum, precision) <= MaxSteps;
}

const char* BytecodeTickPhaseName(BytecodeTickPhase phase) noexcept {
    switch (phase) {
    case BytecodeTickPhase::PrePhysics:
        return "PrePhysics";
    case BytecodeTickPhase::PostPhysics:
        return "PostPhysics";
    case BytecodeTickPhase::PreRender:
        return "PreRender";
    case BytecodeTickPhase::Count:
        break;
    }

    return "?";
}

const char* BytecodeClassNativeKindName(BytecodeClassNativeKind kind) noexcept {
    switch (kind) {
    case BytecodeClassNativeKind::Override:
        return "override";
    case BytecodeClassNativeKind::Interface:
        return "interface";
    case BytecodeClassNativeKind::Count:
        break;
    }

    return "?";
}

const char* BytecodeHookKindName(BytecodeHookKind kind) noexcept {
    switch (kind) {
    case BytecodeHookKind::Awake:
        return "Awake";
    case BytecodeHookKind::Enable:
        return "Enable";
    case BytecodeHookKind::Start:
        return "Start";
    case BytecodeHookKind::Tick:
        return "Tick";
    case BytecodeHookKind::FixedTick:
        return "FixedTick";
    case BytecodeHookKind::LateTick:
        return "LateTick";
    case BytecodeHookKind::Disable:
        return "Disable";
    case BytecodeHookKind::Destroy:
        return "Destroy";
    case BytecodeHookKind::TriggerEnter:
        return "TriggerEnter";
    case BytecodeHookKind::TriggerExit:
        return "TriggerExit";
    case BytecodeHookKind::CollisionEnter:
        return "CollisionEnter";
    case BytecodeHookKind::CollisionExit:
        return "CollisionExit";
    case BytecodeHookKind::Validate:
        return "Validate";
    case BytecodeHookKind::Count:
        break;
    }

    return "?";
}

const char* BytecodeRefKindName(BytecodeRefKind kind) noexcept {
    switch (kind) {
    case BytecodeRefKind::Function:
        return "function";
    case BytecodeRefKind::ImportedFunction:
        return "import";
    case BytecodeRefKind::VirtualFunction:
        return "virtual";
    case BytecodeRefKind::NativeFunction:
        return "native";
    case BytecodeRefKind::LanguageFunction:
        return "language";
    case BytecodeRefKind::RpcFunction:
        return "rpc";
    case BytecodeRefKind::Field:
        return "field";
    case BytecodeRefKind::StructField:
        return "struct-field";
    case BytecodeRefKind::Type:
        return "type";
    case BytecodeRefKind::Event:
        return "event";
    case BytecodeRefKind::Context:
        return "context";
    case BytecodeRefKind::Literal:
        return "literal";
    case BytecodeRefKind::NativeBaseFunction:
        return "native-base";
    }

    return "?";
}

} // namespace rocks::sparks
