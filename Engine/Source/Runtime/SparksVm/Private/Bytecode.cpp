#include <SparksVm/Bytecode.h>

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
