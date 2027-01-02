#include <ScriptRuntime/ScriptHost.h>

#include "ScriptMath.h"
#include "ScriptTagValues.h"
#include "ScriptOverrideFlags.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Object/ConstructionContext.h>
#include <Object/EditorScriptScope.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Object/RefusedRequestCapture.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <Tags/Tag.h>

// Sparks VM의 엔진 host다(Docs/Design/ScriptRuntime/README.ko.md SR-D2·SR-D4–SR-D6): handle
// 변환·생존, 엔진 함수·필드·타입을 안정 ID로 묶고 서술자를 대조하며, 창의 값과 FieldValue를 오가며
// 부른다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptHost{"ScriptHost"};
// 스크립트가 `Log.*`로 남긴 기록의 범주다(48장 lg-D3).
constexpr LogCategory LogSparks{"Sparks"};
// 스크립트 로그 한 줄의 템플릿이다(lg-D3 — 스크립트 문자열은 인자 Message로만 들어간다).
constexpr char SparksLogTemplate[] = "{Message} ({Module}:{Line}:{Column} in {Function})";
// fault와 실행을 끝낸 `try` 실패의 템플릿이다(48장 35.4절 lg-D6·lg-D7). slot 0도 쓰는 번호라
// 객체 없는 실행(최상위 함수)은 번호 대신 `no object`인 템플릿을 쓴다.
constexpr char SparksFaultTemplate[] =
    "Script fault {Fault} ({Module}:{Line}:{Column} in {Function}, object #{Object}). Later "
    "faults here are counted, not logged";
constexpr char SparksTryTemplate[] =
    "'try' failed with Error.{Error} and ended the execution ({Module}:{Line}:{Column} in "
    "{Function}, object #{Object}). Later failures here are counted, not logged";
constexpr char SparksFaultNoObjectTemplate[] =
    "Script fault {Fault} ({Module}:{Line}:{Column} in {Function}, no object). Later faults here "
    "are counted, not logged";
constexpr char SparksTryNoObjectTemplate[] =
    "'try' failed with Error.{Error} and ended the execution ({Module}:{Line}:{Column} in "
    "{Function}, no object). Later failures here are counted, not logged";

// 기록 위치의 모듈 원문 경로와 함수 이름이다(없으면 빈 값 — OnIgnored·OnFault·OnTryFailed·
// OnScriptLog).
void SiteNames(const sparks::VmLinkedModule* link, uint32 functionIndex, StringView& module,
               StringView& function) noexcept {
    module = StringView();
    function = StringView();
    if (link == nullptr) {
        return;
    }

    const sparks::BytecodeModule& code = link->Module();
    module = code.path != sparks::NoBytecodeIndex ? code.String(code.path) : StringView();
    function = functionIndex < code.functions.Size()
                   ? code.String(code.functions[functionIndex].name)
                   : StringView();
}

// VmHostCall::Ignore의 host 번호다(42장 34.3절 ls3-D3 — 0은 없음, VM은 뜻을 모른다). 권한 없는
// `@net` 쓰기 무시는 Networking 단계가 다음 번호로 더한다.
enum class ScriptIgnoredReason : uint32 {
    LevelScriptDestroy = 1
};

// World가 레벨 스크립트 파괴 요청을 거부할 때 적는 진단 이름이다(World
// DiagLevelScriptDestroyRejected — ScriptRuntime은 World에 의존하지 않는다).
constexpr StringView LevelScriptDestroyRejectedCode = "LevelScriptDestroyRejected";

// 돌지 않은 RPC를 알리는 말이다(sparks::VmRpcDrop 순서).
constexpr StringView RpcDropTexts[] = {
    "was dropped: it does not run on this machine and Sparks cannot send it yet",
    "was dropped: its object was destroyed or isolated before it ran",
    "was dropped: a reload changed or removed it before it ran",
    "was dropped: an object argument that cannot be null was destroyed before it ran",
    "was dropped: its body is not in this build",
    "was dropped: too many calls already wait for its object to start",
    "was refused by its Validate function; this call still ran, but one from the network would be "
    "dropped",
};
static_assert(sizeof(RpcDropTexts) / sizeof(RpcDropTexts[0]) ==
                  static_cast<usize>(sparks::VmRpcDrop::Count),
              "RpcDropTexts must cover every VmRpcDrop");

RpcTarget EngineRpcTarget(sparks::BytecodeRpcTarget target) noexcept {
    switch (target) {
    case sparks::BytecodeRpcTarget::Server:
        return RpcTarget::Server;
    case sparks::BytecodeRpcTarget::AllClients:
        return RpcTarget::AllClients;
    case sparks::BytecodeRpcTarget::OwnerClient:
    case sparks::BytecodeRpcTarget::Count:
        break;
    }

    return RpcTarget::OwnerClient;
}

// 돌지 않은 RPC 하나를 알린다. 위치의 명령은 CALLRPC라 그 참조가 RPC 이름이다.
void ReportRpcDrop(const sparks::VmIgnoredSite& site, uint32 drop) noexcept {
    StringView module;
    StringView function;
    SiteNames(site.module, site.function, module, function);
    const sparks::BytecodeModule& code = site.module->Module();
    const uint32 word = code.words[code.functions[site.function].firstWord + site.address];
    const StringView rpc = code.String(code.refs[sparks::DecodeBx(word)].name);
    Log::Warning(LogSparks,
                 "RPC {Rpc} {Reason} ({Module}:{Line}:{Column} in {Function}). Later calls here "
                 "are counted, not logged",
                 rpc, RpcDropTexts[drop], module, site.location.line, site.location.column,
                 function);
}

// VM Ref 값의 slot 칸 위치다(상위 32비트 — SR-D2).
constexpr uint32 SlotShift = 32;
constexpr uint64 GenerationMask = NumericLimits<uint32>::Max();

// 객체 handle의 최댓값이 host 값 공간(bit 63)에 닿지 않는다(20장 24.5절 c2-D1).
static_assert((uint64(RegistryOptions::ClusterSlotLimit - 1) << SlotShift | GenerationMask) <
                  ScriptHostValueBit,
              "object handles must stay below the script host value bit");

// VM bank 번호다(BytecodeBank 순 — Scalar·Ref·Buf). NoBank는 대응하지 않는 형식이다.
constexpr uint8 ScalarBank = 0;
constexpr uint8 RefBank = 1;
constexpr uint8 BufBank = 2;
constexpr uint8 NoBank = NumericLimits<uint8>::Max();

// 문맥 종류의 Sparks 이름이다(ScriptContextKind 순서 — 19.1절 f1-D1).
constexpr StringView ContextNames[] = {"World", "Input"};
static_assert(sizeof(ContextNames) / sizeof(ContextNames[0]) ==
                  static_cast<usize>(ScriptContextKind::Count),
              "ContextNames must name every ScriptContextKind");

// 서술자 글자를 만드는 임시 버퍼 크기다(함수 시그니처 하나 — 넘치면 builder가 늘린다).
constexpr usize DescriptorBytes = 128;
// host 정의 함수 bind의 거부 사유 inline 크기다(25장 29.18절 b-D6).
constexpr usize HostFunctionReasonBytes = 256;

Guid GuidOf(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

bool HasFunctionFlag(uint32 flags, FunctionFlags flag) noexcept {
    return (flags & static_cast<uint32>(flag)) != 0;
}

// 엔진 값 형식의 VM 서술자 글자다(SR-D6 — SparksVm 6a절, 컴파일러 AppendDescriptor와 같다). 객체
// 참조는 Sparks에서 늘 `T?`라(SparksBinding B4·B14·B23) `?<x>`다. 대응하지 않으면 null이다.
const char* LetterOfKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
        return "b";
    case ValueKind::Int8:
        return "i8";
    case ValueKind::Int16:
        return "i16";
    case ValueKind::Int32:
        return "i32";
    case ValueKind::Int64:
        return "i64";
    case ValueKind::UInt8:
        return "u8";
    case ValueKind::UInt16:
        return "u16";
    case ValueKind::UInt32:
        return "u32";
    case ValueKind::UInt64:
        return "u64";
    case ValueKind::Float32:
        return "f32";
    case ValueKind::Float64:
        return "f64";
    case ValueKind::Enum:
        return "e";
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        return "?<x>";
    case ValueKind::Utf8String:
        return "s";
    case ValueKind::Text:
        // 엔진 Text는 VM Text 버퍼다(19장 b-D9 — 빈 Text는 null, `Text?` 내부는 없다).
        return "zb1";
    case ValueKind::SoftObjectReference:
        // 최상위 엔진 소프트 참조는 `Soft<T>?`다(SparksBinding B4 — 12절 EI2f3).
        return "?<zs2>";
    case ValueKind::ClassReference:
        // 최상위 엔진 클래스 참조는 `Class<T>?`다(SparksBinding B4 개정 12 — 23장 27.9절 g4c1-D2).
        return "?<zs1>";
    default:
        return nullptr;
    }
}

// 엔진 값 형식의 VM 서술자 글자다(수학 미러 struct는 미러 테이블 — 12절 EI2f4, 그 밖의 struct는
// 대응이 없다).
const char* LetterOf(const ValueType& type) noexcept {
    // 태그 저장 값은 언어 값이다(최상위 Tag는 `Tag?`, TagSet은 버퍼 — 18장 22.5절 a2-D2).
    if (const script_tags::TagValueKind tag = script_tags::TagValueOf(type);
        tag != script_tags::TagValueKind::None) {
        return tag == script_tags::TagValueKind::Tag ? "?<n>" : "zb1";
    }

    if (type.kind == ValueKind::Struct) {
        // 수학 미러가 아닌 엔진 struct는 struct 버퍼(`st` — Buf 1, 12절 EI2f5c·d).
        const script_math::MathMirror* mirror = script_math::FindMathMirror(type.type);
        return mirror == nullptr ? "st" : mirror->letter;
    }

    return LetterOfKind(type.kind);
}

// Scalar 값 형식의 slot 수다(Soft는 있음·AssetLo·AssetHi — 12절 EI2f3, 클래스 참조는 있음·번호 —
// 23장 g4c1-D3, 수학 미러는 성분 수 — EI2f4, 그 밖은 1).
usize SlotsOf(const ValueType& type) noexcept {
    if (const script_tags::TagValueKind tag = script_tags::TagValueOf(type);
        tag != script_tags::TagValueKind::None) {
        return tag == script_tags::TagValueKind::Tag ? script_tags::TagSlots : 1;
    }

    if (type.kind == ValueKind::Struct) {
        const script_math::MathMirror* mirror = script_math::FindMathMirror(type.type);
        return mirror == nullptr ? 1 : mirror->slots;
    }

    if (type.kind == ValueKind::ClassReference) {
        return ScriptOptionalClassSlots;
    }

    return type.kind == ValueKind::SoftObjectReference ? 3 : 1;
}

// null이 될 수 있는 값 형식(객체 참조·Soft·클래스 참조)인지다. Result 결과로 쓸 수 없다
// (SparksBinding B14).
bool IsNullableKind(ValueKind kind) noexcept {
    return kind == ValueKind::ObjectReference || kind == ValueKind::WeakObjectReference ||
           kind == ValueKind::SoftObjectReference || kind == ValueKind::ClassReference;
}

uint8 BankOf(const ValueType& type) noexcept {
    switch (type.kind) {
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        return RefBank;
    case ValueKind::Utf8String:
    case ValueKind::Text:
        return BufBank;
    case ValueKind::Struct:
        if (script_tags::TagValueOf(type) == script_tags::TagValueKind::Tag) {
            return ScalarBank;
        }

        return script_math::FindMathMirror(type.type) == nullptr ? BufBank : ScalarBank;
    default:
        return LetterOf(type) == nullptr ? NoBank : ScalarBank;
    }
}

// 수학 미러가 아닌 엔진 struct 값 형식인지다(12절 EI2f5).
bool IsEngineStruct(const ValueType& type) noexcept {
    return type.kind == ValueKind::Struct && script_math::FindMathMirror(type.type) == nullptr &&
           script_tags::TagValueOf(type) == script_tags::TagValueKind::None;
}

// 태그 저장 값 형식인지다(18장 22.5절 — Optional 내부로는 받지 않는다, 컨테이너 원소는 Tag만).
bool IsTagValue(const ValueType& type) noexcept {
    return script_tags::TagValueOf(type) != script_tags::TagValueKind::None;
}

// Optional 내부가 Buf(문자열·엔진 struct — null이 없음)인지다(12절 EI2f5e).
bool IsBufInner(const ValueType& element) noexcept {
    return element.kind == ValueKind::Utf8String || IsEngineStruct(element);
}

// Optional 내부로 대응하는 값 종류인지다(B4 — 내부는 값 종류뿐: 참조·Soft·Optional은 아니다).
bool IsOptionalInner(const ValueType& element) noexcept {
    return element.kind != ValueKind::ObjectReference &&
           element.kind != ValueKind::WeakObjectReference &&
           element.kind != ValueKind::SoftObjectReference &&
           element.kind != ValueKind::ClassReference && element.kind != ValueKind::Optional &&
           element.kind != ValueKind::Text && !IsTagValue(element) && LetterOf(element) != nullptr;
}

// 컨테이너 필드 종류인지다(12절 EI2f6).
bool IsContainerKind(ValueKind kind) noexcept {
    return kind == ValueKind::Array || kind == ValueKind::Map || kind == ValueKind::Set;
}

// 컨테이너 원소·키의 VM 서술자 글자다(원소에는 `?`가 없다 — B4): Soft는 `zs2`, 약한 참조는 `x`.
// 대응이 없으면(강한 참조·Name·Guid·Optional·컨테이너 원소 등) null이다.
const char* ElementLetter(const ValueType& type) noexcept {
    switch (type.kind) {
    case ValueKind::SoftObjectReference:
        return "zs2";
    case ValueKind::ClassReference:
        return "zs1"; // 원소 `Class<T>`는 이름 번호 하나다(23장 g4c1-D3)
    case ValueKind::WeakObjectReference:
    case ValueKind::ObjectReference:
        return "x"; // 객체 원소는 Ref 1(Registry 컨테이너 — 12절 EI2f6b)
    case ValueKind::Optional:
    case ValueKind::Array:
    case ValueKind::Map:
    case ValueKind::Set:
        return nullptr;
    default:
        // Tag 원소는 `n`(없음이 없다), TagSet 원소는 중첩 컨테이너라 대응이 없다(18장 22.5절
        // a2-D1·a2-D2).
        if (const script_tags::TagValueKind tag = script_tags::TagValueOf(type);
            tag != script_tags::TagValueKind::None) {
            return tag == script_tags::TagValueKind::Tag ? "n" : nullptr;
        }

        return LetterOf(type);
    }
}

// Map 키·Set 원소로 받는 종류인지다(컴파일러 IsEquatable과 같은 집합 — 12절 EI2f6a: 정수·bool·
// 문자열·enum·Soft, 클래스 참조는 23장 27.11절 g4d-D4. 실수·수학·struct·약한 참조는 아니다).
bool IsKeyKind(const ValueType& type) noexcept {
    switch (type.kind) {
    case ValueKind::Bool:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Utf8String:
    case ValueKind::Enum:
    case ValueKind::SoftObjectReference:
    case ValueKind::ClassReference:
        return true;
    default:
        return false;
    }
}

bool IsUnsignedKind(ValueKind kind) noexcept {
    return kind == ValueKind::UInt8 || kind == ValueKind::UInt16 || kind == ValueKind::UInt32 ||
           kind == ValueKind::UInt64;
}

bool IsHidden(const EnumeratorSchema& entry) noexcept {
    return (entry.flags & static_cast<uint32>(EnumeratorFlags::Hidden)) != 0;
}

// 엔진 enum 값의 Sparks case 번호다(Hidden을 뺀 선언 순 — SparksBinding B4, binding schema
// `cases`와 같은 순). Hidden 값·없는 값이면 거짓이다(Sparks에 그 case가 없다).
bool CaseOfValue(const EnumSchema& schema, int64 value, uint64& index) noexcept {
    uint64 at = 0;
    for (const EnumeratorSchema& entry : schema.values) {
        if (IsHidden(entry)) {
            continue;
        }

        if (entry.value == value) {
            index = at;
            return true;
        }

        ++at;
    }

    return false;
}

// Sparks case 번호의 엔진 enum 열거자다(없으면 null).
const EnumeratorSchema* EnumeratorOfCase(const EnumSchema& schema, uint64 index) noexcept {
    uint64 at = 0;
    for (const EnumeratorSchema& entry : schema.values) {
        if (IsHidden(entry)) {
            continue;
        }

        if (at == index) {
            return &entry;
        }

        ++at;
    }

    return nullptr;
}

// 값 변환의 계약 위반에 멤버 이름을 남긴다(값의 원인은 ScalarsOf가 먼저 남긴다 — 조용히 넘기지
// 않는다). 그 밖의 결과는 그대로 돌려준다.
sparks::VmFaultKind Reported(sparks::VmFaultKind fault, StringView member,
                             const char* operation) noexcept {
    if (fault == sparks::VmFaultKind::ContractViolation) {
        Log::Error(LogScriptHost,
                   "Script use of engine member '{Member}' failed to {Operation}: the value has no "
                   "Sparks mapping or does not fit the call window",
                   member, StringView(operation));
    }

    return fault;
}

// ReadArgument가 거짓일 때의 반환이다(할당 실패를 이미 알렸으면 None, 아니면 원인 로그 뒤 계약
// 위반).
sparks::VmFaultKind StopOf(const sparks::VmHostCall& call, StringView member) noexcept {
    return call.Error() != ErrorCode::None
               ? sparks::VmFaultKind::None
               : Reported(sparks::VmFaultKind::ContractViolation, member, "convert a script value");
}

} // namespace

namespace {

// 엔진 실패 코드 → Sparks `Error` case 테이블이다(12절 EI2f1 — case 순서는 SL 03.08). 앞선 분류(VM
// 실패 OutOfMemory, 계약 위반 WrongThread·WrongContext·ShuttingDown)에 없는 모든 ErrorCode가 여기
// 있어야 한다(시험 ScriptResult_ErrorTableCoversEveryCode).
struct ErrorCase {
    ErrorCode code;
    sparks::VmScriptError script;
};

constexpr ErrorCase ErrorCases[] = {
    {ErrorCode::NotFound, sparks::VmScriptError::NotFound},
    {ErrorCode::InvalidArgument, sparks::VmScriptError::InvalidArgument},
    {ErrorCode::Overflow, sparks::VmScriptError::InvalidArgument},
    {ErrorCode::TypeMismatch, sparks::VmScriptError::InvalidArgument},
    {ErrorCode::AlreadyExists, sparks::VmScriptError::InvalidArgument},
    {ErrorCode::AlreadyRegistered, sparks::VmScriptError::InvalidArgument},
    {ErrorCode::CycleDetected, sparks::VmScriptError::InvalidArgument},
    {ErrorCode::Unsupported, sparks::VmScriptError::Unsupported},
    {ErrorCode::UnsupportedCapability, sparks::VmScriptError::Unsupported},
    {ErrorCode::Busy, sparks::VmScriptError::Busy},
    {ErrorCode::NotReady, sparks::VmScriptError::Busy},
    {ErrorCode::StaleHandle, sparks::VmScriptError::Failed},
    {ErrorCode::Destroyed, sparks::VmScriptError::Failed},
    {ErrorCode::ScopeClosed, sparks::VmScriptError::Failed},
    {ErrorCode::Cancelled, sparks::VmScriptError::Failed},
    {ErrorCode::CapacityExceeded, sparks::VmScriptError::Failed},
    {ErrorCode::DependencyFailed, sparks::VmScriptError::Failed},
    {ErrorCode::IoError, sparks::VmScriptError::Failed},
    {ErrorCode::CorruptData, sparks::VmScriptError::Failed},
    {ErrorCode::AuthenticationFailed, sparks::VmScriptError::Failed},
    {ErrorCode::PermissionDenied, sparks::VmScriptError::Failed},
};

// Sparks `Error` case → 엔진 실패 코드 테이블이다(44장 d-D7 — 재정의 `Result<T>`의 실패 칸).
// ErrorCases는 여러 코드가 한 case로 모이므로 역은 따로 정한다(case마다 하나 — 시험
// ScriptOverride_ResultWriting).
constexpr ErrorCase ScriptErrorCodes[] = {
    {ErrorCode::NotFound, sparks::VmScriptError::NotFound},
    {ErrorCode::InvalidArgument, sparks::VmScriptError::InvalidArgument},
    {ErrorCode::IoError, sparks::VmScriptError::LoadFailed},
    {ErrorCode::DependencyFailed, sparks::VmScriptError::SpawnFailed},
    {ErrorCode::PermissionDenied, sparks::VmScriptError::NotAuthority},
    {ErrorCode::Busy, sparks::VmScriptError::AlreadyTraveling},
    {ErrorCode::ShuttingDown, sparks::VmScriptError::ModuleUnloading},
    {ErrorCode::Unsupported, sparks::VmScriptError::Unsupported},
    {ErrorCode::Busy, sparks::VmScriptError::Busy},
    {ErrorCode::DependencyFailed, sparks::VmScriptError::Failed},
};

// Sparks `Result`의 코드(0은 성공)를 엔진 오류로 옮긴다. 대응이 없는 코드는 CorruptData다.
Result<ErrorCode> ErrorOfResultCode(uint64 code) noexcept {
    if (code == 0) {
        return Result<ErrorCode>::Success(ErrorCode::None);
    }

    for (const ErrorCase& entry : ScriptErrorCodes) {
        if (sparks::VmErrorResultCode(entry.script) == code) {
            return Result<ErrorCode>::Success(entry.code);
        }
    }

    return Result<ErrorCode>::Failure(ErrorCode::CorruptData);
}

// 값 형식이 수학 미러면 그 테이블 항목이다(12절 EI2f4).
const script_math::MathMirror* MirrorOf(const ValueType& type) noexcept {
    return type.kind == ValueKind::Struct ? script_math::FindMathMirror(type.type) : nullptr;
}

// 호출의 수학 반환 값을 VM slot(mirror.slots개)으로 읽는다. 반환 칸 형식이 미러와 다르면
// TypeMismatch, 유한하지 않은 성분이면 InvalidArgument다(원인 로그는 SlotsFromValues).
Result<void> ReadMathResult(const FunctionCall& invocation, const script_math::MathMirror& mirror,
                            uint64* slots) noexcept {
    double values[script_math::MaxMathSlots] = {};
    if (!mirror.readResult(invocation, values)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return script_math::SlotsFromValues(mirror, values, slots)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool StopsExecution(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::WrongThread ||
           error == ErrorCode::WrongContext || error == ErrorCode::ShuttingDown;
}

} // namespace

ScriptHost::ScriptHost(Allocator& allocator, ObjectRegistry& registry,
                       const ObjectAccessContext& access) noexcept
    : allocator_(&allocator), registry_(&registry), access_(access), bindings_(allocator),
      scriptClasses_(allocator), mathLeaves_(allocator), structLayouts_(allocator),
      structMembers_(allocator), images_(allocator), imageSlots_(allocator),
      imageChildren_(allocator), imageStrings_(allocator), imageTexts_(allocator),
      imageBoxes_(allocator), eventBindings_(allocator), hostEvents_(allocator),
      hostFunctions_(allocator), literalProviders_(allocator), languageFunctions_(allocator),
      languageEvents_(allocator), locPatterns_(allocator), locKeys_(allocator),
      locLiterals_(allocator), classNames_(allocator), classNumbers_(allocator) {
}

void ScriptHost::BindRegistry(ObjectRegistry* registry,
                              const ObjectAccessContext& access) noexcept {
    registry_ = registry;
    access_ = access;
    for (ObjectHandle& context : contexts_) {
        context = ObjectHandle{};
    }
}

Result<uint64> ScriptHost::ToVm(ObjectHandle handle) const noexcept {
    if (handle.IsNull()) {
        return Result<uint64>::Success(0);
    }

    if (registry_ == nullptr || !registry_->OwnsHandle(handle)) {
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success((uint64(handle.slot) << SlotShift) | handle.generation);
}

ObjectHandle ScriptHost::FromVm(uint64 value) const noexcept {
    if (value == 0 || registry_ == nullptr) {
        return ObjectHandle{};
    }

    // host 값은 객체가 아니다(c2-D2 — 계약 위반: 객체 경로에 InputAction 등이 왔다).
    if (IsScriptHostValue(value)) {
        Log::Error(
            LogScriptHost,
            "A script host value (kind {Kind}) was used as an object handle; it reads as "
            "null",
            static_cast<uint32>((value >> ScriptHostValueKindShift) & ScriptHostValueKindMask));
        return ObjectHandle{};
    }

    return ObjectHandle{registry_->HandleDomain(), static_cast<uint32>(value >> SlotShift),
                        static_cast<uint32>(value & GenerationMask)};
}

Result<void> ScriptHost::SetContext(ScriptContextKind kind, ObjectHandle context) noexcept {
    const usize index = static_cast<usize>(kind);
    if (index >= static_cast<usize>(ScriptContextKind::Count)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!context.IsNull() && !registry_->OwnsHandle(context)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    contexts_[index] = context;
    contextMissingReported_[index] = false;
    return Result<void>::Success();
}

ObjectHandle ScriptHost::Context(ScriptContextKind kind) const noexcept {
    const usize index = static_cast<usize>(kind);
    return index < static_cast<usize>(ScriptContextKind::Count) ? contexts_[index] : ObjectHandle{};
}

Result<void> ScriptHost::AddScriptClasses(const sparks::BytecodeModule& module) noexcept {
    if (auto reserved = scriptClasses_.TryReserve(scriptClasses_.Size() + module.classes.Size());
        !reserved) {
        return reserved;
    }

    for (const sparks::BytecodeClass& entry : module.classes) {
        if (!entry.id.IsZero()) {
            static_cast<void>(scriptClasses_.TryPushBack(GuidOf(entry.id)));
        }
    }

    return Result<void>::Success();
}

bool ScriptHost::IsScriptClass(Guid id) const noexcept {
    for (const Guid& script : scriptClasses_) {
        if (script == id) {
            return true;
        }
    }

    return false;
}

void ScriptHost::TruncateScriptClasses(usize count) noexcept {
    if (count < scriptClasses_.Size()) {
        static_cast<void>(scriptClasses_.TryRemoveAt(count, scriptClasses_.Size() - count));
    }
}

void ScriptHost::TruncateBindings(usize count) noexcept {
    if (count < bindings_.Size()) {
        // 끝 구간 제거는 실패하지 않는다(범위 안 — capacity 유지).
        (void)bindings_.TryRemoveAt(count, bindings_.Size() - count);
    }
}

void ScriptHost::ReleaseBindings(usize begin, usize end) noexcept {
    for (usize at = begin; at < end && at < bindings_.Size(); ++at) {
        bindings_[at] = Binding{};
        bindings_[at].released = true;
    }

    usize live = bindings_.Size();
    while (live > 0 && bindings_[live - 1].released) {
        --live;
    }

    TruncateBindings(live);
}

// name의 마지막 '.' 자리다(없으면 NotFound — 가상 호출 묶음 이름 `Owner.Method`, 33.8.14).
usize VirtualMemberDot(StringView name) noexcept {
    for (usize at = name.ByteCount(); at > 0; --at) {
        if (name.Data()[at - 1] == '.') {
            return at - 1;
        }
    }

    return StringView::NotFound;
}

// 에셋 클래스 대상 객체 참조 멤버의 거부 사유다(25장 29.9절 a2b-D1 — 에셋 값은 World Registry
// 객체가 아니다).
constexpr const char* AssetObjectReference =
    "refers to an asset class by object reference; expose it as a soft reference (Soft<T>)";

// type이 host 값 종류가 맡는 대상(에셋 클래스)의 객체 참조(강·약)인지다(a2b-D1).
bool IsAssetObjectReference(const ScriptHost& host, const ValueType& type) noexcept {
    return (type.kind == ValueKind::ObjectReference ||
            type.kind == ValueKind::WeakObjectReference) &&
           type.type != TypeId{} &&
           host.HostValueKindOfType(type.type) != ScriptHostValueKind::None;
}

// 값·원소·키 중 에셋 클래스 대상 객체 참조가 있는지다(필드·매개변수 schema).
template <class Schema>
bool HoldsAssetObjectReference(const ScriptHost& host, const Schema& schema) noexcept {
    return IsAssetObjectReference(host, schema.value) ||
           IsAssetObjectReference(host, schema.element) || IsAssetObjectReference(host, schema.key);
}

// 엔진 객체 참조 결과(`?<x>`)를 null 금지 `x`(ScriptNonNull — SparksBinding B14 개정 10)로 쓴
// 서술자인지다(19.7절 f2c-D3). resultAt은 expected에서 결과 글자가 시작하는 byte 위치다.
bool IsNonNullResultOf(StringView expected, usize resultAt, StringView actual) noexcept {
    return actual.ByteCount() == resultAt + 1 &&
           actual.StartsWith(expected.SliceBytes(0, resultAt), StringComparison::CaseSensitive) &&
           actual.EndsWith("x", StringComparison::CaseSensitive);
}

Result<usize> ScriptHost::EngineDescriptor(const FunctionSchema& schema,
                                           const RuntimeFunctionOps& ops, usize firstParameter,
                                           StringBuilderBase& expected,
                                           const char*& refusal) noexcept {
    using Out = Result<usize>;
    refusal = nullptr;
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        refusal = why;
        return Out::Failure(error);
    };
    // Result 반환 함수는 결과가 `R<T>`다(12절 EI2f1 — `Result<void>`는 `R<void>`).
    const bool returnsResult = HasFunctionFlag(schema.flags, FunctionFlags::ReturnsResult);
    if (HoldsAssetObjectReference(*this, schema.result)) {
        return refuse(ErrorCode::Unsupported, AssetObjectReference);
    }

    for (const ParameterSchema& parameter : schema.parameters) {
        if (HoldsAssetObjectReference(*this, parameter)) {
            return refuse(ErrorCode::Unsupported, AssetObjectReference);
        }
    }

    // 수신자 `x` 먼저 — static은 없음(SparksVm 6.1절).
    const bool isStatic = HasFunctionFlag(schema.flags, FunctionFlags::Static);
    bool first = isStatic;
    if (!isStatic) {
        expected.Append("x");
    }

    // 값 Array의 원소 글자다(결과와 인자가 같은 형식을 받는다 — 27장 31.4절 i3-D2·31.6절). 받지
    // 않으면 null이고 why에 원인 글자를 둔다.
    const auto arrayElementLetter = [&](const ParameterSchema& slot, const RuntimeArrayView* view,
                                        const char*& why) noexcept -> const char* {
        const char* letter = ElementLetter(slot.element);
        if (letter == nullptr || IsTagValue(slot.element) || view == nullptr) {
            why = "an Array must hold numbers, enums, strings, Soft or class references, weak "
                  "object references, math values or engine structs";
            return nullptr;
        }

        if (IsEngineStruct(slot.element) && !StructLayoutIndex(slot.element.type)) {
            why = "the Array struct element has no script layout";
            return nullptr;
        }

        return letter;
    };
    for (usize index = firstParameter; index < schema.parameters.Size(); ++index) {
        const char* why = nullptr;
        // 값 Array 인자는 엔진 함수 호출만 받는다(31.6절 — 이벤트·재정의 인자는 엔진 → VM 방향이라
        // AppendParameterLetter가 거부한다).
        if (schema.parameters[index].value.kind == ValueKind::Array) {
            const char* letter =
                arrayElementLetter(schema.parameters[index], ops.parameters[index].array, why);
            if (letter == nullptr) {
                return refuse(ErrorCode::Unsupported, why);
            }

            // 원소 경로 쓰기는 강한 참조를 막는다(struct 매개변수와 같다 — 12절 EI2f5f).
            if (IsEngineStruct(schema.parameters[index].element)) {
                auto layout = StructLayoutIndex(schema.parameters[index].element.type);
                if (!layout || LayoutHasStrongReference(layout.Value())) {
                    return refuse(ErrorCode::Unsupported,
                                  "an Array parameter of structs holding object references is not "
                                  "supported");
                }
            }

            expected.Append(first ? "A<" : ",A<").Append(letter).Append(">");
            first = false;
            continue;
        }

        if (!AppendParameterLetter(schema.parameters[index], first, expected, why)) {
            return refuse(ErrorCode::Unsupported, why);
        }

        first = false;
    }

    if (IsEngineStruct(schema.result.value) && !StructLayoutIndex(schema.result.value.type)) {
        return refuse(ErrorCode::Unsupported, "the struct result has no script layout");
    }

    // 태그 결과는 사전이 있어야 하고 Result 안에는 둘 수 없다(18장 22.5절 a2-D1·a2-D4).
    if (IsTagValue(schema.result.value)) {
        if (returnsResult) {
            return refuse(ErrorCode::Unsupported,
                          "a Result of a tag value is not exposed to scripts");
        }

        const char* why = nullptr;
        if (auto prepared = PrepareTagValues(why); !prepared) {
            return refuse(prepared.Error(), why);
        }
    }

    expected.Append(returnsResult ? ">R<" : ">");
    const usize resultAt = expected.View().ByteCount();
    if (returnsResult && (IsNullableKind(schema.result.value.kind) ||
                          schema.result.value.kind == ValueKind::Optional)) {
        // 성공 값이 null일 수 있는 Result는 Sparks에 없다(SparksBinding B14 — RMC2601).
        return refuse(ErrorCode::Unsupported,
                      "a Result of an object or Soft reference is not exposed to scripts");
    }

    if (schema.result.value.kind == ValueKind::Opaque) {
        expected.Append("void");
    } else if (schema.result.value.kind == ValueKind::Optional) {
        // 엔진 struct 내부는 버퍼(없으면 null)로, 수학 값은 [있음, 성분…]으로 읽기만 한다(27장
        // 31.1절 i-D5·31.5절).
        if (!IsOptionalInner(schema.result.element)) {
            return refuse(ErrorCode::Unsupported,
                          "an Optional result must hold a number, enum, string, math value or "
                          "engine struct");
        }

        if (IsEngineStruct(schema.result.element) &&
            !StructLayoutIndex(schema.result.element.type)) {
            return refuse(ErrorCode::Unsupported,
                          "the Optional struct result has no script layout");
        }

        expected.Append("?<").Append(LetterOf(schema.result.element)).Append(">");
    } else if (schema.result.value.kind == ValueKind::Array) {
        // Array 결과는 원소마다 VM 배열로 읽는다(27장 31.4절 i3-D2 — Map·Set은 아직 없다).
        if (returnsResult) {
            return refuse(ErrorCode::Unsupported, "a Result of an Array is not exposed to scripts");
        }

        const char* why = nullptr;
        const char* element = arrayElementLetter(schema.result, ops.result.array, why);
        if (element == nullptr) {
            return refuse(ErrorCode::Unsupported, why);
        }

        expected.Append("A<").Append(element).Append(">");
    } else if (const char* letter = LetterOf(schema.result.value); letter != nullptr) {
        expected.Append(letter);
    } else {
        return refuse(ErrorCode::Unsupported,
                      "the result type has no script value mapping yet (EI2f)");
    }

    expected.Append(returnsResult ? ">" : "");

    if (expected.HasFailed()) {
        return Out::Failure(expected.Status().Error());
    }

    return Out::Success(resultAt);
}

Result<sparks::VmHostBinding> ScriptHost::Bind(const sparks::VmBindRequest& request,
                                               StringBuilderBase& reason) noexcept {
    using Out = Result<sparks::VmHostBinding>;
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        reason.AppendFormat("'{}': {}", request.name, why);
        return Out::Failure(error);
    };

    Binding binding;
    binding.kind = request.kind;
    binding.name = request.name;
    sparks::VmHostBinding out;
    TypeRegistry& types = registry_->Types();
    // 묶은 선언의 Sparks 노출 마커다(저장 필드·struct 멤버는 FieldFlags, 엔진 함수는
    // FunctionFlags — 모양 검사 뒤 switch 끝에서 본다, 10장 g-D4).
    uint32 exposure = 0;
    switch (request.kind) {
    case sparks::BytecodeRefKind::NativeFunction:
    case sparks::BytecodeRefKind::NativeBaseFunction: {
        // 엔진 함수는 주인 TypeId·FunctionId로 찾는다(이름으로 대신 찾지 않는다 — ID가 없으면
        // 거부). 조회는 자기·기반 사슬·구현 interface다(FindFunction). 기반 구현 호출
        // (NativeBaseFunction — 44장 33.10절 d-D5)도 같은 조회·서술자 대조이고 부를 때
        // InvokeBase다.
        if (request.id.IsZero() || request.owner.IsZero()) {
            return refuse(ErrorCode::InvalidArgument, "the engine function has no stable ID");
        }

        binding.baseCall = request.kind == sparks::BytecodeRefKind::NativeBaseFunction;
        // host 정의 함수가 reflection 함수보다 먼저다(25장 29.18절 b-D2). 기반 구현 호출은 재정의
        // 가능한 reflection 함수만이다.
        for (usize at = 0; !binding.baseCall && at < hostFunctions_.Size(); ++at) {
            if (hostFunctions_[at].owner == GuidOf(request.owner) &&
                hostFunctions_[at].id == GuidOf(request.id)) {
                return BindHostFunction(request, at, reason);
            }
        }

        auto function = types.FindFunction(GuidOf(request.owner), GuidOf(request.id));
        if (!function) {
            return refuse(function.Error(), "no engine function with this stable ID");
        }

        const FunctionSchema& schema = function.Value().Schema();
        // 기반 구현 호출은 인스턴스의 재정의 가능 함수만이다(컴파일러가 막는다 — 손상 방어). IR-D14
        // 재정의는 ID로 찾으면 interface 함수라 아래 노출 검사가 구현 클래스의 표시를 본다.
        if (binding.baseCall && HasFunctionFlag(schema.flags, FunctionFlags::Static)) {
            return refuse(ErrorCode::InvalidArgument,
                          "a base implementation call needs an instance function");
        }

        // Result 반환 함수는 결과가 `R<T>`다(12절 EI2f1 — `Result<void>`는 `R<void>`).
        const bool returnsResult = HasFunctionFlag(schema.flags, FunctionFlags::ReturnsResult);
        // generic 함수(19.7절 f2c-D3): 타입 인자는 C++ 첫 ClassRef 매개변수로 넣으므로 서술자에
        // 없다. ID는 Type 참조처럼 등록된 타입이거나 이 runtime의 Sparks 클래스여야 한다(기반
        // 대조는 호출의 SetArgument — Sparks 클래스는 링크 뒤에 등록된다).
        usize firstParameter = 0;
        if (!request.typeArgument.IsEmpty()) {
            if (schema.parameters.Size() == 0 ||
                schema.parameters[0].value.kind != ValueKind::ClassReference) {
                return refuse(ErrorCode::InvalidArgument,
                              "a type argument needs a ClassRef first parameter");
            }

            if (request.typeArgumentId.IsZero()) {
                return refuse(ErrorCode::InvalidArgument, "the type argument has no stable ID");
            }

            const TypeId argument = GuidOf(request.typeArgumentId);
            bool known = static_cast<bool>(types.Acquire(argument));
            for (const Guid& script : scriptClasses_) {
                known = known || script == argument;
            }

            if (!known) {
                return refuse(ErrorCode::NotFound, "no class with the type argument's stable ID");
            }

            binding.typeArgument = argument;
            firstParameter = 1;
        }

        // 함수 schema 시그니처를 같은 문법으로 만들어 글자로 대조한다(EngineDescriptor — 재정의
        // 링크 대조도 같은 함수다, 44장 33.10.2 d-D3 (c)).
        StringBuilder<DescriptorBytes> expected(*allocator_);
        const char* refusal = nullptr;
        auto described =
            EngineDescriptor(schema, function.Value().Ops(), firstParameter, expected, refusal);
        if (!described) {
            if (refusal == nullptr) {
                return Out::Failure(described.Error());
            }

            return refuse(described.Error(), refusal);
        }

        const usize resultAt = described.Value();

        // 객체 참조 결과는 `?<x>`와 null 금지 `x`(ScriptNonNull — SparksBinding B14 개정 10)를 모두
        // 받는다(19.7절 f2c-D3).
        if (expected.View() != request.descriptor) {
            const bool objectResult =
                !returnsResult && (schema.result.value.kind == ValueKind::ObjectReference ||
                                   schema.result.value.kind == ValueKind::WeakObjectReference);
            binding.nonNull =
                objectResult && IsNonNullResultOf(expected.View(), resultAt, request.descriptor);
            if (!binding.nonNull) {
                reason.AppendFormat("'{}': descriptor '{}' differs from the engine signature '{}'",
                                    request.name, request.descriptor, expected.View());
                return Out::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 찾은 함수 테이블을 주인 lease와 함께 쥔다(부를 때마다 다시 찾지 않는다 — Binding 설명).
        auto lease = function.Value().Owner().Clone();
        if (!lease) {
            return Out::Failure(lease.Error());
        }

        binding.owner = GuidOf(request.owner);
        binding.member = GuidOf(request.id);
        binding.flags = schema.flags;
        exposure = schema.flags;
        // IR-D14 재정의(ScriptRuntime 41장 33.8.7): 클래스 C의 항목은 interface 함수 ID를 싣고,
        // ID로 찾으면 interface 함수다. 노출은 C의 리플렉션 override가 더한다. interface 함수
        // handle로 부르는 것은 그대로다(thunk가 C의 구현에 닿는다).
        exposure |= ScriptOverrideFlags(types, GuidOf(request.owner), function.Value());
        binding.functionOwner = Move(lease.Value());
        binding.function = &schema;
        binding.functionOps = &function.Value().Ops();
        break;
    }
    case sparks::BytecodeRefKind::Field: {
        // 계산 속성은 getter·setter FunctionId로 묶는다(형식 10 — 12절 EI2f7).
        if (!request.getter.IsZero()) {
            if (auto bound = BindComputed(request, binding, out, reason); !bound) {
                return Out::Failure(bound.Error());
            }

            break;
        }

        // 다른 모듈 Sparks 클래스 필드(`<경로>:Class.Field`)는 VM LinkImports가 묶으므로 여기
        // 오지 않는다(34장 32.92절 EI6e4 e4-D7).
        if (request.id.IsZero() || request.owner.IsZero()) {
            return refuse(ErrorCode::InvalidArgument, "the engine field has no stable ID");
        }

        auto owner = types.Acquire(GuidOf(request.owner));
        if (!owner) {
            return refuse(owner.Error(), "no engine class with the owner stable ID");
        }

        const usize index = owner.Value().FieldIndex(GuidOf(request.id));
        if (index == TypeLease::NoField) {
            return refuse(ErrorCode::NotFound, "no engine field with this stable ID");
        }

        const FieldSchema& field = owner.Value().Schema().fields[index];
        exposure = field.flags;
        if (HoldsAssetObjectReference(*this, field)) {
            return refuse(ErrorCode::Unsupported, AssetObjectReference);
        }

        // 컨테이너 필드는 Buf 1(`A<원소>`·`M<키,값>`·`S<원소>` — 12절 EI2f6a).
        if (IsContainerKind(field.value.kind)) {
            const bool map = field.value.kind == ValueKind::Map;
            const bool set = field.value.kind == ValueKind::Set;
            const char* element = ElementLetter(field.element);
            if (element == nullptr) {
                return refuse(ErrorCode::Unsupported,
                              "the container element has no script value mapping");
            }

            if ((set && !IsKeyKind(field.element)) || (map && !IsKeyKind(field.key))) {
                return refuse(ErrorCode::Unsupported,
                              "a Map key or Set element must be an integer, bool, string, enum, "
                              "Soft reference or class reference");
            }

            if (IsTagValue(field.element)) {
                const char* why = nullptr;
                if (auto prepared = PrepareTagValues(why); !prepared) {
                    return refuse(prepared.Error(), why);
                }
            }

            if (IsEngineStruct(field.element)) {
                auto layout = StructLayoutIndex(field.element.type);
                if (!layout) {
                    return refuse(layout.Error(), "the engine struct has no script layout");
                }

                // Map 값 struct(경로 키 아래 그림)는 f6c로. 참조 struct 원소(StructRefArray)는
                // Registry 컨테이너 쓰기다(EI2f6b).
                if (map) {
                    return refuse(ErrorCode::Unsupported,
                                  "this container of structs is not supported yet");
                }

                binding.structLayout = static_cast<uint32>(layout.Value());
            }

            StringBuilder<DescriptorBytes> expected(*allocator_);
            expected.Append(map ? ">M<" : set ? ">S<" : ">A<");
            if (map) {
                expected.Append(ElementLetter(field.key)).Append(",");
            }

            expected.Append(element).Append(">");
            if (expected.HasFailed()) {
                return Out::Failure(expected.Status().Error());
            }

            if (expected.View() != request.descriptor) {
                reason.AppendFormat("'{}': descriptor '{}' differs from the engine field '{}'",
                                    request.name, request.descriptor, expected.View());
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            binding.owner = GuidOf(request.owner);
            binding.member = GuidOf(request.id);
            binding.value = field.value;
            binding.element = field.element;
            binding.key = field.key;
            binding.maxElements = field.maxElements;
            out.bank = BufBank;
            out.slots = 1;
            break;
        }

        // Optional 필드는 `?<내부>` — 내부가 Buf면 Buf 1(null이 없음), 아니면 Scalar 1 + 내부 slot
        // (12절 EI2f5e).
        if (field.value.kind == ValueKind::Optional) {
            const ValueType& element = field.element;
            if (!IsOptionalInner(element)) {
                return refuse(ErrorCode::Unsupported,
                              "the Optional field holds a type with no script value mapping");
            }

            if (IsEngineStruct(element)) {
                auto layout = StructLayoutIndex(element.type);
                if (!layout) {
                    return refuse(layout.Error(), "the engine struct has no script layout");
                }

                // Optional의 상자 쓰기는 강한 참조를 담은 struct를 분리할 수 없다(12절 EI2f5f).
                if (LayoutHasStrongReference(layout.Value())) {
                    return refuse(ErrorCode::Unsupported,
                                  "an Optional struct holding object references is not supported");
                }

                binding.structLayout = static_cast<uint32>(layout.Value());
            } else if (const script_math::MathMirror* mirror =
                           script_math::FindMathMirror(element.type);
                       element.kind == ValueKind::Struct && mirror != nullptr) {
                if (auto leaves = MathLeafIds(*mirror); !leaves) {
                    return refuse(leaves.Error(), "the math mirror schema lacks a member");
                }

                binding.mirror = mirror;
            }

            StringBuilder<DescriptorBytes> expected(*allocator_);
            expected.Append(">?<").Append(LetterOf(element)).Append(">");
            if (expected.HasFailed()) {
                return Out::Failure(expected.Status().Error());
            }

            if (expected.View() != request.descriptor) {
                reason.AppendFormat("'{}': descriptor '{}' differs from the engine field '{}'",
                                    request.name, request.descriptor, expected.View());
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            binding.owner = GuidOf(request.owner);
            binding.member = GuidOf(request.id);
            binding.value = field.value;
            binding.element = element;
            out.bank = IsBufInner(element) ? BufBank : ScalarBank;
            out.slots = static_cast<uint8>(IsBufInner(element) ? 1 : 1 + SlotsOf(element));
            break;
        }

        // 태그 저장 값 필드는 `?<n>`(Scalar 2)·`zb1`(Buf 1)이다(18장 22.5절 a2-D2).
        if (IsTagValue(field.value)) {
            const char* why = nullptr;
            if (auto prepared = PrepareTagValues(why); !prepared) {
                return refuse(prepared.Error(), why);
            }

            const char* expected =
                script_tags::TagValueOf(field.value) == script_tags::TagValueKind::Tag ? ">?<n>"
                                                                                       : ">zb1";
            if (request.descriptor != StringView(expected)) {
                reason.AppendFormat("'{}': descriptor '{}' differs from the engine field '{}'",
                                    request.name, request.descriptor, StringView(expected));
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            binding.owner = GuidOf(request.owner);
            binding.member = GuidOf(request.id);
            binding.value = field.value;
            binding.tagValue = static_cast<uint8>(script_tags::TagValueOf(field.value));
            out.bank = BankOf(field.value);
            out.slots = static_cast<uint8>(SlotsOf(field.value));
            break;
        }

        // 엔진 struct 필드는 Buf 1 slot(`st` — struct 버퍼)이고 host 배치로 읽고 쓴다(12절 EI2f5c).
        if (field.value.kind == ValueKind::Struct &&
            script_math::FindMathMirror(field.value.type) == nullptr) {
            auto layout = StructLayoutIndex(field.value.type);
            if (!layout) {
                return refuse(layout.Error(), "the engine struct has no script layout");
            }

            if (request.descriptor != StringView(">st")) {
                reason.AppendFormat("'{}': descriptor '{}' differs from the engine field '>st'",
                                    request.name, request.descriptor);
                return Out::Failure(ErrorCode::InvalidArgument);
            }

            binding.owner = GuidOf(request.owner);
            binding.member = GuidOf(request.id);
            binding.value = field.value;
            binding.structLayout = static_cast<uint32>(layout.Value());
            out.bank = BufBank;
            out.slots = 1;
            break;
        }

        const char* letter = LetterOf(field.value);
        if (letter == nullptr) {
            return refuse(ErrorCode::Unsupported,
                          "the field type has no script value mapping yet (EI2f)");
        }

        StringBuilder<DescriptorBytes> expected(*allocator_);
        expected.Append(">").Append(letter);
        if (expected.HasFailed()) {
            return Out::Failure(expected.Status().Error());
        }

        if (expected.View() != request.descriptor) {
            reason.AppendFormat("'{}': descriptor '{}' differs from the engine field '{}'",
                                request.name, request.descriptor, expected.View());
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        binding.owner = GuidOf(request.owner);
        binding.member = GuidOf(request.id);
        binding.value = field.value;
        // 수학 미러 필드는 잎 경로로 읽고 쓴다 — 잎 FieldId를 묶을 때 확인한다(12절 EI2f4).
        if (field.value.kind == ValueKind::Struct) {
            binding.mirror = script_math::FindMathMirror(field.value.type);
            if (auto leaves = MathLeafIds(*binding.mirror); !leaves) {
                return refuse(leaves.Error(), "the math mirror schema lacks a member");
            }
        }

        out.bank = BankOf(field.value);
        out.slots = static_cast<uint8>(SlotsOf(field.value));
        break;
    }
    case sparks::BytecodeRefKind::Type: {
        // TYPE 구역 없는 타입 참조만 host에 온다. ID가 없으면 엔진 의미가 없는 타입(언어 타입 —
        // `Array<int>` 같은 컨테이너 원소 표기, 발급 대기 Sparks 클래스)이라 묶음만 만든다(IsA·
        // AppendEnumName은 거짓). ID가 있으면 등록된 엔진·Sparks 타입이거나, 이 runtime이 더한
        // 모듈의 Sparks 클래스(RegisterClasses가 나중에 등록한다)여야 한다.
        if (request.id.IsZero()) {
            break;
        }

        const TypeId id = GuidOf(request.id);
        bool known = types.Acquire(id) || types.AcquireValueType(id, TypeKind::Enum) ||
                     types.AcquireValueType(id, TypeKind::Interface);
        for (const Guid& script : scriptClasses_) {
            known = known || script == id;
        }

        // 엔진 struct는 host 배치(bank별 slot 수 — NEWS가 그 배치로 버퍼를 만든다, 12절 EI2f5b).
        if (!known && types.AcquireValueType(id, TypeKind::Struct)) {
            auto layout = StructLayoutIndex(id);
            if (!layout) {
                return refuse(layout.Error(), "the engine struct has no script layout");
            }

            for (uint32 bank = 0; bank < sparks::BytecodeBankCount; ++bank) {
                out.structSlots[bank] = structLayouts_[layout.Value()].slots[bank];
            }

            known = true;
        }

        if (!known) {
            return refuse(ErrorCode::NotFound, "no engine type with this stable ID");
        }

        binding.owner = id;
        break;
    }
    case sparks::BytecodeRefKind::StructField: {
        // 엔진 struct 멤버는 host 배치의 (bank, slot 수, 버퍼 전체 기준 절대 위치)다(12절 EI2f5b —
        // GETSF·SETSF가 VM 안에서 읽고 쓴다).
        if (request.id.IsZero() || request.owner.IsZero()) {
            return refuse(ErrorCode::InvalidArgument, "the engine struct field has no stable ID");
        }

        auto layout = StructLayoutIndex(GuidOf(request.owner));
        if (!layout) {
            return refuse(layout.Error(), "no engine struct with a script layout for the owner");
        }

        const StructMember* member = FindStructMember(layout.Value(), GuidOf(request.id));
        // Name 멤버는 칸이 있어도 Sparks에 보이지 않는다(39절).
        if (member == nullptr || member->value.kind == ValueKind::Name) {
            return refuse(ErrorCode::Unsupported,
                          "the struct member has no script value mapping yet (EI2f)");
        }

        if (IsAssetObjectReference(*this, member->value) ||
            IsAssetObjectReference(*this, member->element)) {
            return refuse(ErrorCode::Unsupported, AssetObjectReference);
        }

        // 중첩 엔진 struct 멤버는 `st`(컴파일러 AppendDescriptor와 같다). 태그 멤버는 `?<n>`·`zb1`
        // (LetterOf — 18장 22.5절 a2-D2).
        const bool nested = IsEngineStruct(member->value);
        const char* letter = nested ? "st" : LetterOf(member->value);
        StringBuilder<DescriptorBytes> expected(*allocator_);
        if (member->value.kind == ValueKind::Optional) {
            // Optional 멤버는 `?<내부>`(12절 EI2f5e2).
            expected.Append(">?<").Append(LetterOf(member->element)).Append(">");
        } else {
            expected.Append(">").Append(letter == nullptr ? "" : letter);
        }

        if (expected.HasFailed()) {
            return Out::Failure(expected.Status().Error());
        }

        if (expected.View() != request.descriptor) {
            reason.AppendFormat("'{}': descriptor '{}' differs from the engine struct member '{}'",
                                request.name, request.descriptor, expected.View());
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        binding.owner = GuidOf(request.owner);
        binding.member = GuidOf(request.id);
        binding.value = member->value;
        exposure = member->exposure;
        out.bank = member->bank;
        out.slots = member->slots;
        out.offset = member->offset;
        break;
    }
    case sparks::BytecodeRefKind::Event: {
        // 엔진 Event는 주인 TypeId·FieldId로 찾고 ScriptAssignable·서술자·인자 형식을 본다(13장
        // d1-D2 — EI2g가 미룬 노출 검사). 같은 이벤트는 묶음 하나를 같이 쓴다.
        if (request.id.IsZero() || request.owner.IsZero()) {
            // 안정 ID 없는 이벤트는 언어 이벤트다(SL 부록 B — 20장 24.8절 c3-D3).
            return BindLanguageEvent(request, reason);
        }

        // host 정의 이벤트(15장 19.14절 f3e-D1)는 reflection 필드보다 먼저 본다.
        const TypeId hostOwner = GuidOf(request.owner);
        const Guid hostId = GuidOf(request.id);
        for (usize at = 0; at < hostEvents_.Size(); ++at) {
            if (hostEvents_[at].owner == hostOwner && hostEvents_[at].id == hostId) {
                return BindHostEvent(request, at, reason);
            }
        }

        // 안정 ID 있는 이벤트는 C++ 반사 이벤트다(컴파일러는 엔진 이벤트에만 ID를 싣는다). 주인이
        // Sparks 클래스면 계약 위반이다 — 그 struct 인자 lease가 Sparks 값 타입의 staged revision을
        // 오래 쥘 수 있다(31장 32.66절 c5e1-D1·32.69절 c5d4-D3).
        if (IsScriptClass(hostOwner)) {
            return refuse(ErrorCode::InvalidArgument,
                          "the owner stable ID names a Sparks class; Sparks events have no stable "
                          "ID");
        }

        auto owner = types.Acquire(GuidOf(request.owner));
        if (!owner) {
            return refuse(owner.Error(), "no engine class with the owner stable ID");
        }

        const usize index = owner.Value().FieldIndex(GuidOf(request.id));
        if (index == TypeLease::NoField) {
            return refuse(ErrorCode::NotFound, "no engine event with this stable ID");
        }

        const FieldSchema& field = owner.Value().Schema().fields[index];
        if (field.kind != FieldKind::Event) {
            return refuse(ErrorCode::InvalidArgument,
                          "the stable ID names a field that is not an event");
        }

        if (!HasFlag(field.flags, FieldFlags::ScriptAssignable)) {
            return refuse(ErrorCode::InvalidArgument,
                          "the event is not exposed to scripts (ScriptAssignable)");
        }

        for (const ParameterSchema& parameter : field.eventParameters) {
            if (HoldsAssetObjectReference(*this, parameter)) {
                return refuse(ErrorCode::Unsupported, AssetObjectReference);
            }
        }

        StringBuilder<DescriptorBytes> expected(*allocator_);
        expected.Append("x");
        // 인자 형식 테이블은 함수 매개변수와 같다(13장 d1b2).
        for (const ParameterSchema& parameter : field.eventParameters) {
            const char* why = nullptr;
            if (!AppendParameterLetter(parameter, false, expected, why)) {
                return refuse(ErrorCode::Unsupported, why);
            }
        }

        expected.Append(">void"); // 이벤트는 결과가 없다(컴파일러 서술자와 같은 모양)
        if (expected.HasFailed()) {
            return Out::Failure(expected.Status().Error());
        }

        if (expected.View() != request.descriptor) {
            reason.AppendFormat("'{}': descriptor '{}' differs from the engine event '{}'",
                                request.name, request.descriptor, expected.View());
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        const TypeId ownerId = GuidOf(request.owner);
        const Guid fieldId = GuidOf(request.id);
        for (usize at = 0; at < eventBindings_.Size(); ++at) {
            const EventBinding& known = *eventBindings_[at];
            if (!known.changed && known.field == fieldId) { // FieldId는 전역 유일 — 하나
                out.id = at + 1;
                out.eventKey = EventKeyOf(known);
                return Out::Success(out);
            }
        }

        const RuntimeEventOps* ops = owner.Value().EventOps(index);
        if (ops == nullptr) {
            return refuse(ErrorCode::NotFound, "the engine event has no runtime operations");
        }

        auto made = UniquePtr<EventBinding>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Out::Failure(made.Error());
        }

        EventBinding& event = *made.Value();
        event.ownerId = ownerId;
        event.field = fieldId;
        event.schema = &field;
        event.ops = ops;
        if (!event.name.TryAssign(request.name)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        for (const ParameterSchema& parameter : field.eventParameters) {
            TypeLease structType;
            usize layout = 0;
            if (IsEngineStruct(parameter.value)) {
                auto found = StructLayoutIndex(parameter.value.type);
                auto lease = types.AcquireValueType(parameter.value.type, TypeKind::Struct);
                if (!found || !lease) {
                    return refuse(ErrorCode::TypeMismatch,
                                  "an event struct parameter has no value type");
                }

                structType = Move(lease.Value());
                layout = found.Value();
            }

            if (!event.structTypes.TryPushBack(Move(structType)) ||
                !event.structLayouts.TryPushBack(layout)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        event.owner = Move(owner.Value());

        if (auto pushed = eventBindings_.TryPushBack(Move(made.Value())); !pushed) {
            return Out::Failure(pushed.Error());
        }

        out.id = eventBindings_.Size();
        out.eventKey = EventKeyOf(*eventBindings_[eventBindings_.Size() - 1]);
        return Out::Success(out);
    }
    case sparks::BytecodeRefKind::VirtualFunction: {
        // 가상 호출(33.8.14): 이름만 기억하고 대상은 실행 때 수신자 클래스 사슬에서 고른다(Sparks
        // 클래스는 링크 뒤 등록된다). 서술자 모양 대조는 VM이 대상 함수와 한다.
        if (virtualSink_ == nullptr) {
            return refuse(ErrorCode::Unsupported,
                          "virtual calls need a Sparks runtime to pick the target (no virtual "
                          "sink is set on the host)");
        }

        const usize dot = VirtualMemberDot(request.name);
        if (dot == StringView::NotFound || dot + 1 == request.name.ByteCount()) {
            return refuse(ErrorCode::InvalidArgument,
                          "a virtual call reference needs an 'Owner.Method' name");
        }

        if (auto pushed = bindings_.TryPushBack(Move(binding)); !pushed) {
            return Out::Failure(pushed.Error());
        }

        out.id = bindings_.Size() - 1;
        return Out::Success(out);
    }
    case sparks::BytecodeRefKind::Literal:
        return BindLiteral(request, reason);
    case sparks::BytecodeRefKind::LanguageFunction:
        return BindLanguageFunction(request, reason);
    case sparks::BytecodeRefKind::Context: {
        // 문맥 이름(19.1절 f1-D1): 종류마다 Ref 1 slot이다. 아직 없는 종류는 그 단계와 함께
        // 거부한다.
        usize kind = 0;
        while (kind < static_cast<usize>(ScriptContextKind::Count) &&
               request.name != ContextNames[kind]) {
            ++kind;
        }

        if (kind == static_cast<usize>(ScriptContextKind::Count)) {
            return refuse(ErrorCode::Unsupported,
                          "the context is not available yet (Session: EI5; Caller: "
                          "networking; Time has no context object)");
        }

        binding.context = static_cast<ScriptContextKind>(kind);
        if (auto pushed = bindings_.TryPushBack(Move(binding)); !pushed) {
            return Out::Failure(pushed.Error());
        }

        out.id = bindings_.Size() - 1;
        out.bank = RefBank;
        out.slots = 1;
        return Out::Success(out);
    }
    default:
        return refuse(ErrorCode::Unsupported, "this reference kind is not bound by the host");
    }

    // 노출 검사(10장 g-D4): 엔진 함수는 ScriptCallable, 저장 필드·struct 멤버는 읽기·쓰기 노출
    // 마커가 있어야 하고, 일반 쓰기는 ScriptWritable이어야 한다 — 생성 쓰기(NEWC·NEWS 인자)는 읽기
    // 노출로 충분하다(UE 생성 핀, SL 생성 인자). 계산 속성은 BindComputed가 접근자 마커로 봤다.
    // ScriptOverridable은 노출을 포함한다(ScriptRuntime 40장 e10-D1 — ScriptCallable을 따로 쓰지
    // 않는다).
    if (request.kind == sparks::BytecodeRefKind::NativeFunction &&
        !HasFunctionFlag(exposure, FunctionFlags::ScriptCallable) &&
        !HasFunctionFlag(exposure, FunctionFlags::ScriptOverridable)) {
        return refuse(ErrorCode::InvalidArgument,
                      "the engine function is not exposed to scripts (ScriptCallable)");
    }

    if (request.kind == sparks::BytecodeRefKind::NativeBaseFunction &&
        !HasFunctionFlag(exposure, FunctionFlags::ScriptOverridable)) {
        return refuse(ErrorCode::InvalidArgument,
                      "a base implementation call needs a script overridable engine function");
    }

    const bool member = (request.kind == sparks::BytecodeRefKind::Field && !binding.computed) ||
                        request.kind == sparks::BytecodeRefKind::StructField;
    if (member && !HasFlag(exposure, FieldFlags::ScriptReadOnly) &&
        !HasFlag(exposure, FieldFlags::ScriptWritable)) {
        return refuse(ErrorCode::InvalidArgument,
                      "the engine field is not exposed to scripts (ScriptReadOnly or "
                      "ScriptWritable)");
    }

    if (member && request.written && !HasFlag(exposure, FieldFlags::ScriptWritable)) {
        return refuse(ErrorCode::InvalidArgument,
                      "the module writes an engine field that is read-only to scripts");
    }

    if (auto pushed = bindings_.TryPushBack(Move(binding)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    out.id = bindings_.Size() - 1;
    if (request.changed && request.kind == sparks::BytecodeRefKind::Field) {
        if (auto watched = BindChanged(request, exposure, out, reason); !watched) {
            return Out::Failure(watched.Error());
        }
    }

    return Out::Success(out);
}

Result<void> ScriptHost::BindChanged(const sparks::VmBindRequest& request, uint32 fieldFlags,
                                     sparks::VmHostBinding& out,
                                     StringBuilderBase& reason) noexcept {
    const Binding& field = bindings_[out.id];
    const bool notify = field.computed ? HasFunctionFlag(field.flags, FunctionFlags::Notify)
                                       : HasFlag(fieldFlags, FieldFlags::Notify);
    if (!notify) {
        reason.AppendFormat("'{}': the engine {} does not send change notifications (Notify), so "
                            "its 'Changed' cannot be watched",
                            request.name, field.computed ? "getter" : "field");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (out.bank == ScalarBank && out.slots > MaxChangedSlots) {
        reason.AppendFormat("'{}': the value is too large to watch for 'Changed' ({} slots)",
                            request.name, out.slots);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 대상마다 소스 하나다(파생 타입 이름으로 쓴 같은 필드도 같은 key — e1-D2).
    for (usize at = 0; at < eventBindings_.Size(); ++at) {
        const EventBinding& known = *eventBindings_[at];
        if (known.changed && known.target == field.member) {
            out.changes = at + 1;
            out.eventKey = EventKeyOf(known);
            return Result<void>::Success();
        }
    }

    auto made = UniquePtr<EventBinding>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    EventBinding& source = *made.Value();
    source.ownerId = field.owner;
    source.changed = true;
    source.target = field.member;
    source.reader = out.id;
    source.bank = out.bank;
    source.slots = out.slots;
    if (!source.name.TryAssign(request.name)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto pushed = eventBindings_.TryPushBack(Move(made.Value())); !pushed) {
        return pushed;
    }

    out.changes = eventBindings_.Size();
    out.eventKey = EventKeyOf(*eventBindings_[eventBindings_.Size() - 1]);
    return Result<void>::Success();
}

Result<sparks::VmHostBinding> ScriptHost::BindHostEvent(const sparks::VmBindRequest& request,
                                                        usize event,
                                                        StringBuilderBase& reason) noexcept {
    using Out = Result<sparks::VmHostBinding>;
    HostEvent& defined = hostEvents_[event];
    StringBuilder<DescriptorBytes> expected(*allocator_);
    expected.Append("x");
    for (const ScriptHostEventParameter& parameter : defined.parameters) {
        expected.Append(parameter.kind == ScriptHostEventArgument::Object ? ",x" : ",st");
    }

    expected.Append(">void"); // 엔진 Event와 같은 모양(발행자 `x`, 결과 없음)
    if (expected.HasFailed()) {
        return Out::Failure(expected.Status().Error());
    }

    if (expected.View() != request.descriptor) {
        reason.AppendFormat("'{}': descriptor '{}' differs from the host event '{}'", request.name,
                            request.descriptor, expected.View());
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    sparks::VmHostBinding out;
    if (defined.binding == 0) {
        auto made = UniquePtr<EventBinding>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Out::Failure(made.Error());
        }

        EventBinding& binding = *made.Value();
        binding.ownerId = defined.owner;
        binding.field = defined.id;
        binding.hosted = static_cast<uint32>(event + 1);
        if (!binding.name.TryAssign(request.name)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        if (auto pushed = eventBindings_.TryPushBack(Move(made.Value())); !pushed) {
            return Out::Failure(pushed.Error());
        }

        defined.binding = eventBindings_.Size();
    }

    out.id = defined.binding;
    out.eventKey = EventKeyOf(*eventBindings_[defined.binding - 1]);
    return Out::Success(out);
}

Result<void> ScriptHost::DefineHostFunction(const ScriptHostFunctionDesc& desc) noexcept {
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        Log::Error(LogScriptHost, "Sparks host function '{Function}' was not defined: {Reason}",
                   desc.name, why);
        return Result<void>::Failure(error);
    };

    if (desc.owner == TypeId{} || desc.id == Guid{} || desc.bind == nullptr ||
        desc.call == nullptr) {
        return refuse(ErrorCode::InvalidArgument,
                      "the owner type or the stable ID is zero, or a function is null");
    }

    for (const HostFunction& known : hostFunctions_) {
        if (known.owner == desc.owner && known.id == desc.id) {
            return refuse(ErrorCode::AlreadyExists,
                          "another host function already has this owner and stable ID");
        }
    }

    if (hostFunctions_.Size() >= MaxHostFunctions) {
        return refuse(ErrorCode::CapacityExceeded, "the host function table is full");
    }

    HostFunction entry(*allocator_);
    if (!entry.name.TryAssign(desc.name)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    entry.owner = desc.owner;
    entry.id = desc.id;
    entry.context = desc.context;
    entry.bind = desc.bind;
    entry.call = desc.call;
    entry.access = desc.access;
    return hostFunctions_.TryPushBack(Move(entry));
}

Result<sparks::VmHostBinding> ScriptHost::BindHostFunction(const sparks::VmBindRequest& request,
                                                           usize function,
                                                           StringBuilderBase& reason) noexcept {
    using Out = Result<sparks::VmHostBinding>;
    const HostFunction& defined = hostFunctions_[function];
    if (!request.typeArgument.IsEmpty()) {
        reason.AppendFormat("'{}': a host function takes no type argument", request.name);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder<HostFunctionReasonBytes> why(*allocator_);
    auto bound = defined.bind(defined.context, request.name, request.descriptor, TypeId{}, why);
    if (!bound) {
        if (bound.Error() != ErrorCode::OutOfMemory) {
            reason.AppendFormat("'{}': {}", request.name,
                                why.IsEmpty() ? StringView("rejected by the host") : why.View());
        }

        return Out::Failure(bound.Error());
    }

    Binding binding;
    binding.kind = request.kind;
    binding.name = request.name;
    binding.language = defined.call;
    binding.provider = defined.context;
    binding.providerValue = bound.Value();
    if (auto pushed = bindings_.TryPushBack(Move(binding)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    sparks::VmHostBinding out;
    out.id = bindings_.Size() - 1;
    return Out::Success(out);
}

Result<uint32> ScriptHost::DefineHostEvent(const ScriptHostEventDesc& desc) noexcept {
    const auto refuse = [&](const char* why) noexcept {
        Log::Error(LogScriptHost, "Sparks host event '{Event}' was not defined: {Reason}",
                   desc.name, why);
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    };

    if (desc.owner == TypeId{} || desc.id == Guid{}) {
        return refuse("the owner type or the stable ID is zero");
    }

    for (const HostEvent& known : hostEvents_) {
        if (known.id == desc.id) {
            return refuse("another host event already has this stable ID");
        }
    }

    if (desc.parameters.Size() > MaxHostEventParameters) {
        return refuse("it has more parameters than a host event allows");
    }

    usize structs = 0;
    for (const ScriptHostEventParameter& parameter : desc.parameters) {
        if (parameter.kind != ScriptHostEventArgument::Struct) {
            continue;
        }

        ++structs;
        if (!StructLayoutIndex(parameter.type)) {
            return refuse("a struct parameter has no script layout");
        }
    }

    if (structs > 1) {
        return refuse("a host event takes at most one struct parameter");
    }

    if (hostEvents_.Size() >= MaxHostEvents) {
        Log::Error(LogScriptHost,
                   "Sparks host event '{Event}' was not defined: the runtime already has {Count} "
                   "host events",
                   desc.name, hostEvents_.Size());
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    HostEvent made(*allocator_);
    made.owner = desc.owner;
    made.id = desc.id;
    if (!made.name.TryAssign(desc.name)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ScriptHostEventParameter& parameter : desc.parameters) {
        if (!made.parameters.TryPushBack(parameter)) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto pushed = hostEvents_.TryPushBack(Move(made)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(hostEvents_.Size() - 1));
}

Span<const ScriptHostEventParameter> ScriptHost::HostEventParameters(uint32 event) const noexcept {
    return event < hostEvents_.Size() ? hostEvents_[event].parameters.View()
                                      : Span<const ScriptHostEventParameter>();
}

const ScriptHost::EventBinding* ScriptHost::HostEventBinding(uint32 event) const noexcept {
    return event < hostEvents_.Size() ? EventBindingOf(hostEvents_[event].binding) : nullptr;
}

const ScriptHost::EventBinding* ScriptHost::EventBindingOf(uint64 id) const noexcept {
    return id == 0 || id > eventBindings_.Size() ? nullptr : eventBindings_[id - 1].Get();
}

Result<void> ScriptHost::OnEventConnected(uint64 publisher, uint64 subscriber, uint64 binding,
                                          const sparks::VmEventKey& key) noexcept {
    const EventBinding* event = EventBindingOf(binding);
    // 언어 이벤트는 공급자가 받는다(20장 24.8절 c3-D3 — 발행자가 객체가 아니다).
    if (event != nullptr && event->language != 0) {
        const LanguageEventEntry& entry = languageEvents_[event->language - 1];
        return entry.connect(entry.context, event->languageValue, publisher, subscriber, key);
    }

    // host 정의 이벤트는 C++ 구독이 없다(연결은 VM 발행자별 테이블에만 — 19.14절 f3e-D2).
    if (event != nullptr && event->hosted != 0) {
        return Result<void>::Success();
    }

    return eventSink_.connected == nullptr
               ? Result<void>::Success()
               : eventSink_.connected(eventSink_.context, publisher, binding);
}

void ScriptHost::OnEventDisconnected(uint64 publisher, uint64 subscriber, uint64 binding) noexcept {
    const EventBinding* event = EventBindingOf(binding);
    if (event != nullptr && event->language != 0) {
        const LanguageEventEntry& entry = languageEvents_[event->language - 1];
        entry.disconnect(entry.context, event->languageValue, publisher, subscriber);
        return;
    }

    if (event != nullptr && event->hosted != 0) {
        return;
    }

    if (eventSink_.disconnected != nullptr) {
        eventSink_.disconnected(eventSink_.context, publisher, binding);
    }
}

sparks::VmFaultKind ScriptHost::OnScriptEventEmitted(sparks::VmHostCall& call, uint64 publisher,
                                                     const sparks::VmEventKey& key) noexcept {
    if (emitSink_ == nullptr) {
        return sparks::VmFaultKind::None;
    }

    // 인자의 객체 참조는 이 조각의 관찰 문맥으로 읽는다(native 호출과 같다 — b2-D7).
    ObserveScope observe(*this, call);
    return emitSink_(emitContext_, call, publisher, key);
}

Result<void> ScriptHost::EventArgumentsFromVm(sparks::VmHostCall& call, StringView event,
                                              Span<const ParameterSchema> parameters,
                                              Span<const RuntimeParameterOps> ops,
                                              void* frame) noexcept {
    auto* bytes = static_cast<unsigned char*>(frame);
    // 담을 수 없는 값의 원인 로그다(할당 실패는 OutOfMemory — 로그 없음).
    const auto unfit = [&](usize index) noexcept {
        if (call.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Log::Error(LogScriptHost,
                   "Sparks event '{Event}' argument {Index} has no engine value for C++ "
                   "subscribers",
                   event, index);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    WindowCursor cursor;
    for (usize index = 0; index < parameters.Size(); ++index) {
        const ParameterSchema& parameter = parameters[index];
        unsigned char* slot = bytes + parameter.offset;
        // 수학 값은 성분을 엔진 정밀도로 옮겨 칸의 C++ 값을 채운다(float 범위 밖은 원인 로그 뒤
        // 거짓 — 함수 인자와 같다, 12절 EI2f4).
        if (const script_math::MathMirror* mirror = MirrorOf(parameter.value)) {
            double values[MaxValueSlots] = {};
            if (cursor.scalar > call.Scalars().Size() ||
                call.Scalars().Size() - cursor.scalar < mirror->slots ||
                !script_math::ValuesFromSlots(*mirror, call.Scalars().Data() + cursor.scalar,
                                              values)) {
                return unfit(index);
            }

            cursor.scalar += mirror->slots;
            mirror->toBox(values, slot);
            continue;
        }

        // 노출 형식 테이블(17.4절)에 Optional·엔진 struct는 없다 — 등록이 막는다(안전장치).
        if (parameter.value.kind == ValueKind::Optional || IsEngineStruct(parameter.value)) {
            return unfit(index);
        }

        FieldValue argument(*allocator_);
        if (!ReadArgument(call, parameter.value, cursor, argument)) {
            return unfit(index);
        }

        if (auto written = ops[index].write(*registry_, access_, slot, argument, *allocator_);
            !written) {
            if (written.Error() == ErrorCode::OutOfMemory) {
                return written;
            }

            Log::Error(LogScriptHost,
                       "Sparks event '{Event}' could not store argument {Index} for C++ "
                       "subscribers ({Error})",
                       event, index, ErrorCodeName(written.Error()));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 창을 다 읽어야 한다(링크가 EMIT 창을 이벤트 서술자와 대조했다 — 남으면 손상, 17.7절).
    if (cursor.scalar != call.Scalars().Size() || cursor.ref != call.Refs().Size() ||
        cursor.buf != call.Buffers().Size()) {
        Log::Error(LogScriptHost,
                   "Sparks event '{Event}': the emit window does not match its parameters", event);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

bool ScriptHost::AppendParameterLetter(const ParameterSchema& parameter, bool first,
                                       StringBuilderBase& expected, const char*& why) noexcept {
    // Optional 매개변수는 단일 값 내부만이다(12절 EI2f5e — aggregate Optional 칸 API 없음).
    if (parameter.value.kind == ValueKind::Optional) {
        if (!IsOptionalInner(parameter.element) || IsEngineStruct(parameter.element) ||
            script_math::FindMathMirror(parameter.element.type) != nullptr) {
            why = "an Optional parameter must hold a number, enum or string";
            return false;
        }

        expected.Append(first ? "?<" : ",?<").Append(LetterOf(parameter.element)).Append(">");
        return true;
    }

    const char* letter = LetterOf(parameter.value);
    if (letter == nullptr) {
        // 배열은 스크립트가 부르는 엔진 함수의 인자만 받는다(27장 31.6절 — EngineDescriptor).
        why = "a parameter type has no script value mapping here (arrays are only passed from "
              "scripts to engine functions)";
        return false;
    }

    if (IsTagValue(parameter.value) && !PrepareTagValues(why)) {
        return false;
    }

    if (IsEngineStruct(parameter.value)) {
        auto layout = StructLayoutIndex(parameter.value.type);
        if (!layout) {
            why = "a struct parameter has no script layout";
            return false;
        }

        // frame 칸 경로는 강한 참조 쓰기를 막는다(12절 EI2f5f — 참조 struct 매개변수는 뒤로).
        if (LayoutHasStrongReference(layout.Value())) {
            why = "a struct parameter holding object references is not supported";
            return false;
        }
    }

    expected.Append(first ? "" : ",").Append(letter);
    return true;
}

Result<void> ScriptHost::FrameArgumentsToVm(Span<const ParameterSchema> parameters,
                                            Span<const RuntimeParameterOps> ops,
                                            Span<const TypeLease> structTypes,
                                            Span<const usize> structLayouts, const void* frame,
                                            sparks::VmExecution& execution, Array<uint64>& scalars,
                                            Array<uint64>& refs,
                                            Array<sparks::VmBuffer*>& buffers) noexcept {
    const auto* bytes = static_cast<const unsigned char*>(frame);
    const auto pushBuffer = [&](sparks::VmBuffer* buffer) noexcept {
        if (!buffers.TryPushBack(buffer)) {
            execution.Release(buffer);
            return false;
        }

        return true;
    };

    for (usize index = 0; index < parameters.Size(); ++index) {
        const ParameterSchema& parameter = parameters[index];
        const unsigned char* slot = bytes + parameter.offset;
        // 수학 값은 frame 칸의 C++ 값에서 성분을 읽는다(함수 결과·필드와 같은 미러 — 13장 d1b2).
        if (const script_math::MathMirror* mirror = MirrorOf(parameter.value)) {
            double values[script_math::MaxMathSlots] = {};
            mirror->fromBox(slot, values);
            uint64 slots[MaxValueSlots] = {};
            if (!script_math::SlotsFromValues(*mirror, values, slots)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument); // 원인 로그는 위에서
            }

            for (usize at = 0; at < mirror->slots; ++at) {
                if (!scalars.TryPushBack(slots[at])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            continue;
        }

        // 태그는 struct 버퍼가 아니라 언어 값이다(18장 22.6절 — 필드 읽기와 같은 변환).
        if (const script_tags::TagValueKind tag = script_tags::TagValueOf(parameter.value);
            tag == script_tags::TagValueKind::Tag) {
            uint64 slots[script_tags::TagSlots] = {};
            TagSlotsOf(static_cast<const tags::Tag*>(static_cast<const void*>(slot))->id,
                       StringView(parameter.name.Data(), parameter.name.Size()), slots);
            for (const uint64 item : slots) {
                if (!scalars.TryPushBack(item)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            continue;
        } else if (tag == script_tags::TagValueKind::TagSet) {
            const auto& set = *static_cast<const tags::TagSet*>(static_cast<const void*>(slot));
            Array<Guid> ids(*allocator_);
            if (auto reserved = ids.TryReserve(set.tags.Size()); !reserved) {
                return reserved;
            }

            for (const tags::Tag& item : set.tags) {
                static_cast<void>(ids.TryPushBack(item.id)); // 예약 안
            }

            auto made = TagSetOf(execution, ids.View(),
                                 StringView(parameter.name.Data(), parameter.name.Size()));
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (!pushBuffer(made.Value())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        // 엔진 struct는 frame 칸을 값 경로 대상으로 struct 버퍼를 만든다(함수 struct 결과와 같은
        // image 길 — 칸은 읽기만 한다).
        if (IsEngineStruct(parameter.value)) {
            if (index >= structTypes.Size() || index >= structLayouts.Size()) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            const TypeLease& lease = structTypes[index];
            auto made =
                StructBufferOf(execution,
                               PathTarget::Value(lease, lease.Struct(),
                                                 const_cast<unsigned char*>(slot), *allocator_),
                               structLayouts[index]);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (!pushBuffer(made.Value())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        FieldValue value(*allocator_);
        if (auto read = ops[index].read(slot, value); !read) {
            return read;
        }

        // Optional(단일 값 내부)은 함수 Optional 결과와 같은 모양이다: 문자열은 Buf(없으면 null),
        // 그 밖은 Scalar [있음, 값].
        if (parameter.value.kind == ValueKind::Optional) {
            if (parameter.element.kind == ValueKind::Utf8String) {
                sparks::VmBuffer* text = nullptr;
                if (value.present) {
                    auto made = execution.NewString(value.string.View());
                    if (!made) {
                        return Result<void>::Failure(made.Error());
                    }

                    text = made.Value();
                }

                if (!pushBuffer(text)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                continue;
            }

            uint64 slots[MaxValueSlots] = {};
            if (value.present && !ScalarsOf(parameter.element, value, slots)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument); // 원인은 ScalarsOf가
            }

            if (!scalars.TryPushBack(value.present ? 1 : 0)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (usize at = 0; at < SlotsOf(parameter.element); ++at) {
                if (!scalars.TryPushBack(slots[at])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            continue;
        }

        switch (BankOf(parameter.value)) {
        case ScalarBank: {
            uint64 slots[MaxValueSlots] = {};
            if (!ScalarsOf(parameter.value, value, slots)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument); // 원인은 ScalarsOf가
            }

            for (usize slot = 0; slot < SlotsOf(parameter.value); ++slot) {
                if (!scalars.TryPushBack(slots[slot])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            break;
        }
        case RefBank: {
            auto encoded = ToVm(value.reference);
            if (!encoded) {
                return Result<void>::Failure(encoded.Error());
            }

            if (!refs.TryPushBack(encoded.Value())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            break;
        }
        case BufBank: {
            auto buffer = BufferOfValue(execution, parameter.value, &value);
            if (!buffer) {
                return Result<void>::Failure(buffer.Error());
            }

            if (!pushBuffer(buffer.Value())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            break;
        }
        default:
            return Result<void>::Failure(ErrorCode::Unsupported); // 묶기가 막는다(형식 테이블)
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptHost::PlanOverride(TypeId engineBase, TypeId owner, const Guid& function,
                                      const sparks::BytecodeFunction& body, StringView descriptor,
                                      ScriptOverridePlan& plan, StringBuilderBase& why) noexcept {
    using Out = Result<void>;
    const auto mismatch = [&](const char* text) noexcept {
        why.Append(text);
        return Out::Failure(ErrorCode::InvalidArgument);
    };
    TypeRegistry& types = registry_->Types();
    auto found = types.FindFunction(engineBase, function);
    if (!found) {
        if (found.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(found.Error());
        }

        return mismatch("the engine function is not in the class's engine base chain");
    }

    auto ancestor = types.IsA(engineBase, owner);
    if (!ancestor || !ancestor.Value()) {
        return mismatch("the engine function's owner is not an engine base of the class");
    }

    // IR-D14 재정의(41장 33.8.7): ID로 찾으면 interface 함수다. 대리가 부르는 frame과 재정의
    // 표시는 구현 클래스 owner의 같은 이름 리플렉션 override 것이다(NativeFunction 묶기의 노출
    // 규칙과 같다).
    const FunctionSchema* schema = &found.Value().Schema();
    const RuntimeFunctionOps* ops = &found.Value().Ops();
    auto lease = found.Value().Owner().Clone();
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    if (lease.Value().Kind() == TypeKind::Interface) {
        const StringView name(schema->name.Data(), schema->name.Size());
        auto own = types.FindFunctionByName(owner, name);
        if (!own || own.Value().Owner().Kind() == TypeKind::Interface ||
            StringView(own.Value().Schema().name.Data(), own.Value().Schema().name.Size()) !=
                name) {
            return mismatch("the class does not reflect its override of the interface function");
        }

        auto ownLease = own.Value().Owner().Clone();
        if (!ownLease) {
            return Out::Failure(ownLease.Error());
        }

        schema = &own.Value().Schema();
        ops = &own.Value().Ops();
        lease = Move(ownLease);
    }

    if (!HasFunctionFlag(schema->flags, FunctionFlags::ScriptOverridable)) {
        return mismatch("the engine function is not script overridable");
    }

    if (HasFunctionFlag(schema->flags, FunctionFlags::Static)) {
        return mismatch("the engine function is static");
    }

    return PlanShape(*schema, *ops, Move(lease.Value()), body, descriptor, plan, why);
}

Result<void> ScriptHost::PlanInterface(TypeId owner, const Guid& function,
                                       const sparks::BytecodeFunction& body, StringView descriptor,
                                       ScriptOverridePlan& plan, StringBuilderBase& why) noexcept {
    using Out = Result<void>;
    const auto mismatch = [&](const char* text) noexcept {
        why.Append(text);
        return Out::Failure(ErrorCode::InvalidArgument);
    };
    // interface 함수는 본디 구현 대상이라 ScriptOverridable을 요구하지 않는다(45장 e-D4). Sparks
    // 클래스의 엔진 기반은 이 interface를 구현하지 않으므로 owner(선언 interface)에서 찾는다.
    TypeRegistry& types = registry_->Types();
    auto found = types.FindFunction(owner, function);
    if (!found) {
        if (found.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(found.Error());
        }

        return mismatch("the interface no longer declares the function");
    }

    auto lease = found.Value().Owner().Clone();
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    if (lease.Value().Kind() != TypeKind::Interface) {
        return mismatch("the function's owner is not an engine interface");
    }

    const FunctionSchema& schema = found.Value().Schema();
    if (HasFunctionFlag(schema.flags, FunctionFlags::Static)) {
        return mismatch("the interface function is static");
    }

    return PlanShape(schema, found.Value().Ops(), Move(lease.Value()), body, descriptor, plan, why);
}

Result<void> ScriptHost::PlanShape(const FunctionSchema& function, const RuntimeFunctionOps& ops,
                                   TypeLease owner, const sparks::BytecodeFunction& body,
                                   StringView descriptor, ScriptOverridePlan& plan,
                                   StringBuilderBase& why) noexcept {
    using Out = Result<void>;
    const auto mismatch = [&](const char* text) noexcept {
        why.Append(text);
        return Out::Failure(ErrorCode::InvalidArgument);
    };
    TypeRegistry& types = registry_->Types();
    const FunctionSchema* schema = &function;
    const auto unconvertible = [&](StringView place, const char* text) noexcept {
        why.AppendFormat("{} has no script override conversion ({})", place, text);
        return Out::Failure(ErrorCode::Unsupported);
    };
    if (!plan.structTypes.TryReserve(schema->parameters.Size()) ||
        !plan.structLayouts.TryReserve(schema->parameters.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    // 매개변수 모양(this가 Ref 0번 — 엔진 Event 인자 변환 FrameArgumentsToVm과 같은 칸 규칙).
    usize expected[sparks::BytecodeBankCount] = {0, 1, 0};
    for (const ParameterSchema& parameter : schema->parameters) {
        StringBuilder<64> place(*allocator_);
        place.AppendFormat("parameter '{}'",
                           StringView(parameter.name.Data(), parameter.name.Size()));
        StringBuilder<32> letter(*allocator_);
        const char* reason = nullptr;
        if (IsTagValue(parameter.value) || IsTagValue(parameter.element)) {
            return unconvertible(place.View(), "a tag value");
        }

        if (!AppendParameterLetter(parameter, true, letter, reason)) {
            return unconvertible(place.View(), reason);
        }

        TypeLease structType;
        usize layout = 0;
        if (const script_math::MathMirror* mirror = MirrorOf(parameter.value)) {
            expected[ScalarBank] += mirror->slots;
        } else if (parameter.value.kind == ValueKind::Optional) {
            if (parameter.element.kind == ValueKind::Utf8String) {
                expected[BufBank] += 1;
            } else {
                expected[ScalarBank] += 1 + SlotsOf(parameter.element);
            }
        } else if (IsEngineStruct(parameter.value)) {
            auto value = types.AcquireValueType(parameter.value.type, TypeKind::Struct);
            auto index = StructLayoutIndex(parameter.value.type);
            if (!value || !index) {
                return unconvertible(place.View(), "no script struct layout");
            }

            structType = Move(value.Value());
            layout = index.Value();
            expected[BufBank] += 1;
        } else {
            const uint8 bank = BankOf(parameter.value);
            expected[bank] += bank == ScalarBank ? SlotsOf(parameter.value) : 1;
        }

        static_cast<void>(plan.structTypes.TryPushBack(Move(structType)));
        static_cast<void>(plan.structLayouts.TryPushBack(layout));
    }

    // 결과 모양(WriteFunctionResult·WriteOutcome의 역 — Result는 코드 slot 0번 + 값, 또는 결과
    // 버퍼 하나).
    const ValueType& result = schema->result.value;
    const bool returnsResult = HasFunctionFlag(schema->flags, FunctionFlags::ReturnsResult);
    const ValueType& valueType =
        result.kind == ValueKind::Optional ? schema->result.element : result;
    // 결과 struct의 값 형식·배치를 쥔다(받지 않으면 원인 글자). 결과 frame 칸의 struct 경로 쓰기는
    // 강한 참조를 막으므로(12절 EI2f5f) 객체 참조를 담은 struct는 받지 않는다(d-D3 (d) — 리뷰 S2).
    const auto takeStruct = [&]() noexcept -> const char* {
        auto value = types.AcquireValueType(valueType.type, TypeKind::Struct);
        auto index = StructLayoutIndex(valueType.type);
        if (!value || !index) {
            return "no script struct layout";
        }

        if (LayoutHasStrongReference(index.Value())) {
            return "an engine struct holding object references";
        }

        plan.resultStruct = Move(value.Value());
        plan.resultLayout = index.Value();
        return nullptr;
    };
    uint8 resultBank = ScalarBank;
    usize resultSlots = 0;
    if (IsTagValue(result) || IsTagValue(schema->result.element) ||
        result.kind == ValueKind::Array || IsContainerKind(result.kind)) {
        return unconvertible("result", "a container or tag value");
    }

    if (returnsResult) {
        if (IsNullableKind(result.kind) || result.kind == ValueKind::Optional) {
            return unconvertible("result", "a Result of a nullable value");
        }

        if (result.kind == ValueKind::Opaque) {
            resultSlots = 1;
        } else if (const script_math::MathMirror* mirror = MirrorOf(result)) {
            resultSlots = 1 + mirror->slots;
        } else if (IsEngineStruct(result)) {
            if (const char* refused = takeStruct()) {
                return unconvertible("result", refused);
            }

            resultBank = BufBank;
            resultSlots = 1;
        } else if (BankOf(result) == ScalarBank) {
            resultSlots = 1 + SlotsOf(result);
        } else if (BankOf(result) == BufBank) {
            resultBank = BufBank;
            resultSlots = 1;
        } else {
            return unconvertible("result", "no script value mapping");
        }
    } else if (result.kind == ValueKind::Opaque) {
        resultSlots = 0;
    } else if (result.kind == ValueKind::Optional) {
        if (!IsOptionalInner(valueType) || MirrorOf(valueType) != nullptr) {
            return unconvertible("result", "an Optional of a math value or an aggregate");
        }

        // Optional 결과 칸은 상자라 struct 경로 쓰기 대상이 없다(d-D3 (d) — d2 정정 405).
        if (IsEngineStruct(valueType)) {
            return unconvertible("result", "an Optional of an engine struct");
        }

        if (valueType.kind == ValueKind::Utf8String) {
            resultBank = BufBank;
            resultSlots = 1;
        } else {
            resultSlots = 1 + SlotsOf(valueType);
        }
    } else if (const script_math::MathMirror* mirror = MirrorOf(result)) {
        resultSlots = mirror->slots;
    } else if (IsEngineStruct(result)) {
        if (const char* refused = takeStruct()) {
            return unconvertible("result", refused);
        }

        resultBank = BufBank;
        resultSlots = 1;
    } else {
        resultBank = BankOf(result);
        if (resultBank == NoBank) {
            return unconvertible("result", "no script value mapping");
        }

        resultSlots = resultBank == ScalarBank ? SlotsOf(result) : 1;
    }

    // 서술자 대조(형식 22 — d-D3 (c)): bank별 slot 수만으로는 같은 bank 안의 형식 변화를 잡지
    // 못한다. 객체 참조 결과의 null 금지 `x`는 묶기처럼 받는다.
    StringBuilder<DescriptorBytes> engine(*allocator_);
    const char* refusal = nullptr;
    auto described = EngineDescriptor(*schema, ops, 0, engine, refusal);
    if (!described) {
        if (refusal == nullptr) {
            return Out::Failure(described.Error());
        }

        if (described.Error() == ErrorCode::Unsupported) {
            return unconvertible("signature", refusal);
        }

        why.Append(refusal);
        return Out::Failure(described.Error());
    }

    const bool objectResult = !returnsResult && (result.kind == ValueKind::ObjectReference ||
                                                 result.kind == ValueKind::WeakObjectReference);
    if (engine.View() != descriptor &&
        !(objectResult && IsNonNullResultOf(engine.View(), described.Value(), descriptor))) {
        why.AppendFormat("the compiled signature '{}' differs from the engine signature '{}'",
                         descriptor, engine.View());
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 서술자가 맞으면 언제나 같다(손상된 bytecode 방어 — d-D3 (c2)).
    for (usize bank = 0; bank < sparks::BytecodeBankCount; ++bank) {
        if (body.parameters[bank] != expected[bank]) {
            return mismatch("the script function's parameters differ from the engine signature");
        }
    }

    if (body.returnSlots != resultSlots || (resultSlots != 0 && body.returnBank != resultBank)) {
        return mismatch("the script function's result differs from the engine signature");
    }

    plan.owner = Move(owner);
    plan.function = schema;
    plan.functionOps = &ops;
    return Out::Success();
}

Result<ErrorCode> ScriptHost::VoidOutcome(const sparks::VmSyncResult& synced) noexcept {
    if (synced.slots == 0) {
        return Result<ErrorCode>::Success(ErrorCode::None);
    }

    return synced.slots == 1 && synced.bank == ScalarBank
               ? ErrorOfResultCode(synced.values[0])
               : Result<ErrorCode>::Failure(ErrorCode::CorruptData);
}

Result<void> ScriptHost::WriteOverrideResult(const ScriptOverridePlan& plan,
                                             const sparks::VmSyncResult& synced,
                                             void* frame) noexcept {
    using Out = Result<void>;
    const FunctionSchema& schema = *plan.function;
    auto* bytes = static_cast<unsigned char*>(frame);
    unsigned char* slot = bytes + schema.result.offset;
    const ValueType& result = schema.result.value;
    if (synced.slots > sparks::VmSyncMaxReturnSlots || synced.bank >= sparks::BytecodeBankCount) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    // 반환 slot을 한 배열로 본다(Buf는 버퍼 포인터 값 — WriteOutcome의 valueSlots와 같다).
    uint64 returned[sparks::VmSyncMaxReturnSlots] = {};
    for (uint32 at = 0; at < synced.slots; ++at) {
        returned[at] = synced.bank == BufBank
                           ? static_cast<uint64>(reinterpret_cast<usize>(synced.buffers[at]))
                           : synced.values[at];
    }

    uint8 bank = static_cast<uint8>(synced.bank);
    Span<const uint64> slots(returned, synced.slots);
    if (HasFunctionFlag(schema.flags, FunctionFlags::ReturnsResult)) {
        // Scalar Result는 slot 0번이 코드, Buf Result는 결과 버퍼(slot 0번 코드, 1번부터 값).
        uint64 code = 0;
        if (bank == ScalarBank) {
            if (slots.IsEmpty()) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            code = slots[0];
            slots = slots.Slice(1, slots.Size() - 1);
        } else {
            const sparks::VmBuffer* outcome =
                bank == BufBank && slots.Size() == 1 ? synced.buffers[0] : nullptr;
            if (outcome == nullptr || outcome->kind != sparks::VmBufferKind::Result ||
                outcome->count == 0) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            const auto* content = reinterpret_cast<const uint64*>(outcome->Bytes());
            code = content[0];
            slots = Span<const uint64>(content + 1, outcome->count - 1);
            bank = outcome->valueBank;
        }

        auto* error = reinterpret_cast<ErrorCode*>(bytes + plan.functionOps->errorOffset);
        auto converted = ErrorOfResultCode(code);
        if (!converted) {
            return Out::Failure(converted.Error());
        }

        *error = converted.Value();
        if (code != 0) {
            return Out::Success();
        }

        if (result.kind == ValueKind::Opaque) {
            return slots.IsEmpty() ? Out::Success() : Out::Failure(ErrorCode::CorruptData);
        }

        return WriteOverrideValue(plan, result, bank, slots, slot);
    }

    if (result.kind == ValueKind::Opaque) {
        return slots.IsEmpty() ? Out::Success() : Out::Failure(ErrorCode::CorruptData);
    }

    if (result.kind == ValueKind::Optional) {
        // 단일 값 내부만이다(PlanOverride가 수학 미러·struct 내부를 막았다).
        const bool text = schema.result.element.kind == ValueKind::Utf8String;
        if (bank != (text ? BufBank : ScalarBank) || (text && slots.Size() != 1)) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        FieldValue value(*allocator_);
        auto read = OptionalFromVm(schema.result.element, text ? Span<const uint64>() : slots,
                                   text ? synced.buffers[0] : nullptr, value);
        if (!read) {
            return read;
        }

        return plan.functionOps->result.write(*registry_, access_, slot, value, *allocator_);
    }

    return WriteOverrideValue(plan, result, bank, slots, slot);
}

Result<void> ScriptHost::WriteOverrideValue(const ScriptOverridePlan& plan, const ValueType& type,
                                            uint8 bank, Span<const uint64> slots,
                                            void* slot) noexcept {
    using Out = Result<void>;
    // 수학 값은 성분을 엔진 정밀도로 옮겨 칸의 C++ 값을 채운다(이벤트 인자와 같은 미러 — float
    // 범위 밖은 원인 로그 뒤 거짓).
    if (const script_math::MathMirror* mirror = MirrorOf(type)) {
        if (bank != ScalarBank || slots.Size() != mirror->slots) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        double values[script_math::MaxMathSlots] = {};
        if (!script_math::ValuesFromSlots(*mirror, slots.Data(), values)) {
            return Out::Failure(ErrorCode::InvalidArgument);
        }

        mirror->toBox(values, slot);
        return Out::Success();
    }

    const sparks::VmBuffer* buffer = nullptr;
    if (bank == BufBank) {
        if (slots.Size() != 1) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        buffer = reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(slots[0]));
        slots = Span<const uint64>();
    }

    // 엔진 struct는 struct 버퍼를 결과 칸의 struct에 경로로 쓴다(SetStructArgument의 칸 대상판 —
    // PlanOverride가 객체 참조를 담은 struct를 막았다).
    if (IsEngineStruct(type)) {
        if (bank != BufBank || !StructShapeMatches(buffer, plan.resultLayout)) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        PathStep steps[MaxPropertyPathSteps];
        return WriteStructMembers(
            PathTarget::Value(plan.resultStruct, plan.resultStruct.Struct(), slot, *allocator_),
            steps, 0, plan.resultLayout, *buffer);
    }

    if (bank != BankOf(type)) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    FieldValue value(*allocator_);
    if (auto read = ValueFromVm(type, slots, buffer, value); !read) {
        return read;
    }

    return plan.functionOps->result.write(*registry_, access_, slot, value, *allocator_);
}

bool ScriptHost::IsAlive(uint64 handle) noexcept {
    if (handle == 0) {
        return false;
    }

    if (IsScriptHostValue(handle)) {
        return IsHostValueAlive(handle);
    }

    // Registry에서 Alive인 객체만 살아 있다: 파괴 요청·Discard·cutoff(Unreachable)·회수·재사용·다른
    // Registry는 죽었다(Registry 접근도 Destroyed — FunctionReflection FD8). World의 파괴 지연은
    // Registry로는 Alive라 살아 있다(VM 장부가 쓴다 — 스크립트 관찰은 IsVisible). lease를 쥐지 않는
    // 조회다.
    auto lifecycle = registry_->InspectLifecycle(access_, FromVm(handle));
    return lifecycle && lifecycle.Value() == ObjectLifecycle::Alive;
}

bool ScriptHost::IsPendingDestroy(uint64 handle) noexcept {
    return handle != 0 && !IsScriptHostValue(handle) && IsPendingDestroy(FromVm(handle));
}

uint64 ScriptHost::RandomSeed(uint64 handle) noexcept {
    if (seedQuery_ == nullptr) {
        return handle;
    }

    return seedQuery_(seedContext_, handle == 0 ? ObjectHandle{} : FromVm(handle));
}

bool ScriptHost::IsVisible(uint64 handle, uint64 viewer) noexcept {
    // 스크립트 관찰(SL 4.3절 — ScriptRuntime 12장 15절 b2-D7): 파괴 대기는 null이고, 파괴 대기인
    // viewer(정리 hook의 self)와 같은 수명 묶음만 보인다. 필드 접근·ISSOME마다 불린다(World 조회는
    // 파괴 대기가 없으면 레코드를 보지 않는다).
    if (!IsAlive(handle)) {
        return false;
    }

    // host 값은 파괴 대기가 없다(c2-D2).
    if (IsScriptHostValue(handle)) {
        return true;
    }

    const ObjectHandle object = FromVm(handle);
    return !IsPendingDestroy(object) || SharesPendingBundle(object, viewer);
}

bool ScriptHost::IsPendingDestroy(ObjectHandle object) const noexcept {
    return pendingQuery_ != nullptr && pendingQuery_(pendingContext_, object);
}

bool ScriptHost::SharesPendingBundle(ObjectHandle object, uint64 other) noexcept {
    if (other == 0) {
        return false;
    }

    const ObjectHandle peer = FromVm(other);
    if (peer == object) {
        return true; // 파괴 대기인 자기 자신
    }

    if (bundleQuery_ == nullptr || !IsPendingDestroy(peer)) {
        return false;
    }

    // 묶음이 null인 객체(World 밖)는 자기 자신만 같은 묶음이다(null끼리 같다고 보지 않는다).
    const ObjectHandle bundle = bundleQuery_(bundleContext_, object);
    return !bundle.IsNull() && bundle == bundleQuery_(bundleContext_, peer);
}

void ScriptHost::ReleaseHeld(uint64 handle) noexcept {
    // 유지 자원은 host 값 종류의 release가 멈춘다(25장 29.5절 a1-D4 — 로드 요청 등). 다른 값은
    // 유지 자원이 아니다(c2-D2).
    const ScriptHostValueKind kind = ScriptHostValueKindOf(handle);
    if (kind == ScriptHostValueKind::None) {
        return;
    }

    const HostValueKindEntry& entry = hostValueKinds_[static_cast<usize>(kind)];
    if (entry.ops.release != nullptr) {
        entry.ops.release(entry.context, ScriptHostValueIndexOf(handle));
    }
}

uint64 MakeScriptHostValue(ScriptHostValueKind kind, uint64 index) noexcept {
    if (kind == ScriptHostValueKind::None || kind >= ScriptHostValueKind::Count ||
        index > ScriptHostValueIndexMask) {
        platform::Fatal("MakeScriptHostValue: the kind or the index is out of range");
    }

    return ScriptHostValueBit | (uint64(kind) << ScriptHostValueKindShift) | index;
}

bool ScriptHost::IsHostValueAlive(uint64 value) const noexcept {
    const ScriptHostValueKind kind = ScriptHostValueKindOf(value);
    if (kind == ScriptHostValueKind::None) {
        return false;
    }

    const HostValueKindEntry& entry = hostValueKinds_[static_cast<usize>(kind)];
    return entry.query != nullptr && entry.query(entry.context, ScriptHostValueIndexOf(value));
}

sparks::VmHost::LoadState ScriptHost::WatchLoad(uint64 request, bool take,
                                                sparks::VmLoadOutcome& out) noexcept {
    // 로드 요청은 host 값 종류의 watchLoad가 답한다(25장 29.5절 a1-D4).
    const ScriptHostValueKind kind = ScriptHostValueKindOf(request);
    if (kind == ScriptHostValueKind::None) {
        return LoadState::NotRequest;
    }

    const HostValueKindEntry& entry = hostValueKinds_[static_cast<usize>(kind)];
    return entry.ops.watchLoad != nullptr
               ? entry.ops.watchLoad(entry.context, ScriptHostValueIndexOf(request), take, out)
               : LoadState::NotRequest;
}

sparks::VmFaultKind ScriptHost::GetContext(sparks::VmHostCall& call) noexcept {
    if (call.Binding() >= bindings_.Size() ||
        bindings_[call.Binding()].kind != sparks::BytecodeRefKind::Context ||
        call.Refs().Size() == 0) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const usize index = static_cast<usize>(bindings_[call.Binding()].context);
    const ObjectHandle context = contexts_[index];
    if (context.IsNull()) {
        // 묶이지 않은 runtime(World 없음)이다 — 종류마다 한 번 알린다(19.1절 f1-D2).
        if (!contextMissingReported_[index]) {
            contextMissingReported_[index] = true;
            Log::Error(LogScriptHost,
                       "The '{Context}' context is not set: the runtime is not bound to a World",
                       ContextNames[index]);
        }

        return sparks::VmFaultKind::ContractViolation;
    }

    auto encoded = ToVm(context);
    if (!encoded) {
        Log::Error(LogScriptHost,
                   "The '{Context}' context object cannot be passed to scripts: {Error}",
                   ContextNames[index], StringView(ErrorCodeName(encoded.Error())));
        return sparks::VmFaultKind::ContractViolation;
    }

    call.Refs()[0] = encoded.Value();
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::GetField(sparks::VmHostCall& call, uint64 object) noexcept {
    if (call.Binding() >= bindings_.Size() ||
        bindings_[call.Binding()].kind != sparks::BytecodeRefKind::Field) {
        return sparks::VmFaultKind::ContractViolation;
    }

    // 필드는 ID 경로 한 단계로 읽는다(실제 타입에서 다시 찾는다 — 파생·revision, 객체 밖 필드).
    const Binding& binding = bindings_[call.Binding()];
    if (binding.computed) {
        return GetComputedField(call, binding, FromVm(object));
    }

    if (IsContainerKind(binding.value.kind)) {
        return GetContainerField(call, binding, FromVm(object));
    }

    if (binding.value.kind == ValueKind::Optional) {
        return GetOptionalField(call, binding, FromVm(object));
    }

    if (binding.tagValue != 0) {
        return GetTagField(call, binding, FromVm(object));
    }

    if (binding.structLayout != NumericLimits<uint32>::Max()) {
        auto made = StructFieldBuffer(call, binding, FromVm(object));
        if (!made) {
            return sparks::VmFaultKind::ContractViolation; // 원인은 StructFieldBuffer가 남겼다
        }

        if (made.Value() == nullptr) {
            return sparks::VmFaultKind::None; // 할당 실패를 알렸다
        }

        return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                               : sparks::VmFaultKind::ContractViolation;
    }

    if (binding.mirror != nullptr) {
        // 수학 미러는 잎마다 읽는다(12절 EI2f4).
        double values[MaxValueSlots] = {};
        if (auto read = ReadMathField(FromVm(object), binding, values); !read) {
            return Fault(call, binding, "read the field", read.Error());
        }

        uint64 slots[MaxValueSlots] = {};
        if (call.Scalars().Size() < binding.mirror->slots ||
            !script_math::SlotsFromValues(*binding.mirror, values, slots)) {
            return Reported(sparks::VmFaultKind::ContractViolation, binding.name,
                            "convert the field value");
        }

        for (usize index = 0; index < binding.mirror->slots; ++index) {
            call.Scalars()[index] = slots[index];
        }

        return sparks::VmFaultKind::None;
    }

    const PathStep step{binding.member};
    FieldValue value(*allocator_);
    auto read = PathRead(*registry_, access_, FromVm(object),
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    if (!read) {
        return Fault(call, binding, "read the field", read.Error());
    }

    return Reported(WriteResult(call, binding.value, value), binding.name,
                    "convert the field value");
}

sparks::VmFaultKind ScriptHost::SetField(sparks::VmHostCall& call, uint64 object) noexcept {
    ObserveScope observe(*this, call);
    if (call.Binding() >= bindings_.Size() ||
        bindings_[call.Binding()].kind != sparks::BytecodeRefKind::Field) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const Binding& binding = bindings_[call.Binding()];
    const ObjectHandle handle = FromVm(object);
    // World 파괴 지연 대상의 쓰기는 효과 없이 건너뛴다(SparksBinding B12).
    if (IsPendingDestroy(handle)) {
        return sparks::VmFaultKind::None;
    }

    if (const sparks::VmFaultKind refused = NoteEditorWrite(handle);
        refused != sparks::VmFaultKind::None) {
        return refused;
    }

    if (binding.computed) {
        return SetComputedField(call, binding, handle);
    }

    return WriteField(call, binding, PathTarget(handle));
}

TypeId ScriptHost::BoundType(uint64 binding) const noexcept {
    if (binding >= bindings_.Size() || bindings_[binding].kind != sparks::BytecodeRefKind::Type) {
        return TypeId{};
    }

    return bindings_[binding].owner;
}

Result<void> ScriptHost::CheckReplayableField(uint64 binding, TypeId component) const noexcept {
    if (binding >= bindings_.Size() || bindings_[binding].kind != sparks::BytecodeRefKind::Field) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Binding& field = bindings_[binding];
    if (field.computed &&
        (field.setterOps == nullptr || field.setterOps->invokeUnpublished == nullptr)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto lease = registry_->Types().Acquire(component);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return lease.Value().IsA(field.owner) ? Result<void>::Success()
                                          : Result<void>::Failure(ErrorCode::TypeMismatch);
}

uint64 ScriptHost::ComponentDraftHandle(uint32 index) noexcept {
    // slot = index + 1, generation 0(null handle의 generation — Registry가 주지 않는다).
    return (uint64(index) + 1) << SlotShift;
}

bool ScriptHost::IsConstructionTarget(const PathTarget& target) noexcept {
    return target.GetKind() == PathTarget::Kind::Staged ||
           target.GetKind() == PathTarget::Kind::Raw;
}

Result<void> ScriptHost::ReplayFieldWrite(sparks::VmHostCall& call, const PathTarget& target,
                                          Object& object, const TypeLease& type) noexcept {
    if (call.Binding() >= bindings_.Size() ||
        bindings_[call.Binding()].kind != sparks::BytecodeRefKind::Field) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Binding& binding = bindings_[call.Binding()];
    // 기록 모드 기본값은 참조를 담지 못한다(PathTarget::Raw — 32.57절 c5b3-D3).
    lastFault_ = ErrorCode::None;
    const auto reference = [](const ValueType& type) noexcept {
        return type.kind == ValueKind::ObjectReference ||
               type.kind == ValueKind::WeakObjectReference;
    };
    if (target.GetKind() == PathTarget::Kind::Raw &&
        (reference(binding.element) || reference(binding.key))) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 단일 참조 인자는 null이면 쓸 것이 없다(임시 인스턴스의 참조는 null — 생성자는 참조를 세울
    // 수 없고 레코드 encode가 non-null을 거부한다). non-null은 담지 못한다.
    if (target.GetKind() == PathTarget::Kind::Raw && reference(binding.value)) {
        FieldValue value(*allocator_);
        WindowCursor cursor;
        if (!ReadArgument(call, binding.value, cursor, value)) {
            static_cast<void>(StopOf(call, binding.name));
            return Result<void>::Failure(
                call.Error() != ErrorCode::None ? call.Error() : ErrorCode::InvalidArgument);
        }

        return value.reference.IsNull() ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (binding.computed) {
        return ReplayComputedWrite(call, binding, object, type);
    }

    const sparks::VmFaultKind fault = WriteField(call, binding, target);
    if (call.Error() != ErrorCode::None) {
        return Result<void>::Failure(call.Error());
    }

    if (fault != sparks::VmFaultKind::None) {
        // 원인은 Fault·변환 실패가 남겼다.
        return Result<void>::Failure(lastFault_ != ErrorCode::None ? lastFault_
                                                                   : ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> ScriptHost::ReplayComputedWrite(sparks::VmHostCall& call, const Binding& binding,
                                             Object& object, const TypeLease& type) noexcept {
    if (binding.setter == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto owner = binding.functionOwner.Clone();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    FunctionCall invocation(
        *allocator_, FunctionHandle(Move(owner.Value()), *binding.setter, *binding.setterOps));
    WindowCursor cursor;
    const sparks::VmFaultKind prepared = PrepareFromWindow(call, binding, invocation, cursor);
    if (call.Error() != ErrorCode::None) {
        return Result<void>::Failure(call.Error());
    }

    if (prepared != sparks::VmFaultKind::None) {
        // 원인은 Fault·변환 실패가 남겼다.
        return Result<void>::Failure(lastFault_ != ErrorCode::None ? lastFault_
                                                                   : ErrorCode::InvalidArgument);
    }

    if (auto invoked = invocation.InvokeUnpublished(object, type); !invoked) {
        return invoked;
    }

    // 값 거부는 실패다(기본값은 계약 — 저장 필드의 생성 인자와 같다).
    const ErrorCode rejected = invocation.FunctionError();
    if (rejected != ErrorCode::None) {
        Log::Error(LogScriptHost, "Script component argument '{Member}' was rejected ({Error})",
                   binding.name, ErrorCodeName(rejected));
        return Result<void>::Failure(rejected);
    }

    return Result<void>::Success();
}

sparks::VmFaultKind ScriptHost::WriteField(sparks::VmHostCall& call, const Binding& binding,
                                           const PathTarget& target) noexcept {
    if (IsContainerKind(binding.value.kind)) {
        return SetContainerField(call, binding, target);
    }

    if (binding.value.kind == ValueKind::Optional) {
        return SetOptionalField(call, binding, target);
    }

    if (binding.mirror != nullptr) {
        return WriteMathField(call, binding, target);
    }

    if (binding.tagValue != 0) {
        return WriteTagField(call, binding, target);
    }

    if (binding.structLayout != NumericLimits<uint32>::Max()) {
        return WriteStructField(call, binding, target);
    }

    FieldValue value(*allocator_);
    WindowCursor cursor;
    if (!ReadArgument(call, binding.value, cursor, value)) {
        return StopOf(call, binding.name);
    }

    // 쓰기는 경로 쓰기 규칙 그대로다(쓰기 검사·Busy·변경 통지·객체 밖 필드).
    const PathStep step{binding.member};
    auto written =
        PathWrite(*registry_, access_, target, PropertyPath{Span<const PathStep>(&step, 1)}, value);
    if (written) {
        return sparks::VmFaultKind::None;
    }

    // 값 거부(setter·값 검증의 InvalidArgument — 정상 실행 중에 생긴다)는 원인 경고 뒤 값을 두고
    // 실행을 이어 간다(SparksBinding B33과 같다 — UE식). 대상·형식·접근 오류는 계약 위반이다.
    // 기본값 재생(staged·Raw — EI2f9)은 값 거부도 실패다.
    if (written.Error() == ErrorCode::InvalidArgument && !IsConstructionTarget(target)) {
        Log::Warning(LogScriptHost,
                     "Script assignment to engine field '{Member}' was rejected ({Error}); the "
                     "field keeps its value",
                     binding.name, ErrorCodeName(written.Error()));
        return sparks::VmFaultKind::None;
    }

    return Fault(call, binding, "write the field", written.Error());
}

sparks::VmFaultKind ScriptHost::CallNative(sparks::VmHostCall& call) noexcept {
    // host 언어 함수(22절 a-D3)·host 정의 엔진 함수(25장 29.18절 b-D6)는 공급자 함수로 간다.
    if (call.Binding() < bindings_.Size() && bindings_[call.Binding()].language != nullptr) {
        const Binding& language = bindings_[call.Binding()];
        const sparks::VmFaultKind fault =
            language.language(language.provider, language.providerValue, call);
        return fault != sparks::VmFaultKind::None ? fault : EditorRefusal();
    }

    ObserveScope observe(*this, call);
    if (call.Binding() >= bindings_.Size() ||
        (bindings_[call.Binding()].kind != sparks::BytecodeRefKind::NativeFunction &&
         bindings_[call.Binding()].kind != sparks::BytecodeRefKind::NativeBaseFunction)) {
        return sparks::VmFaultKind::ContractViolation;
    }

    // 묶을 때 찾은 함수 테이블로 부른다(호출은 주인 lease 사본을 쥔다).
    const Binding& binding = bindings_[call.Binding()];
    auto owner = binding.functionOwner.Clone();
    if (!owner) {
        return Fault(call, binding, "hold the function owner", owner.Error());
    }

    FunctionCall invocation(
        *allocator_, FunctionHandle(Move(owner.Value()), *binding.function, *binding.functionOps));
    const FunctionSchema& schema = invocation.Function().Schema();
    WindowCursor cursor;
    ObjectHandle self{};
    if (!HasFunctionFlag(schema.flags, FunctionFlags::Static)) {
        if (call.Refs().Size() == 0) {
            return sparks::VmFaultKind::ContractViolation;
        }

        self = FromVm(call.Refs()[cursor.ref++]);
        // World 파괴 지연 대상에는 Const 함수만 부르고 그 밖은 효과 없이 건너뛴다(SparksBinding B12
        // — 결과 자리는 0 값).
        if (!HasFunctionFlag(schema.flags, FunctionFlags::Const) && IsPendingDestroy(self)) {
            // Result 함수는 건너뛰었음을 실패로 알린다(성공으로 알리면 스크립트가 성공 경로를
            // 탄다 — 12절 EI2f1).
            if (HasFunctionFlag(schema.flags, FunctionFlags::ReturnsResult)) {
                return WriteOutcome(call, schema.result.value,
                                    sparks::VmErrorResultCode(sparks::VmScriptError::Failed),
                                    nullptr);
            }

            if (schema.result.value.kind == ValueKind::Optional) {
                return WriteOptionalZero(call, schema.result.element); // 없음
            }

            if (schema.result.value.kind == ValueKind::Array) {
                return WriteEmptyArray(call, schema.result.element); // 빈 배열
            }

            return schema.result.value.kind == ValueKind::Opaque
                       ? sparks::VmFaultKind::None
                       : Reported(WriteZero(call, schema.result.value), binding.name,
                                  "write the skipped call's zero result");
        }
    }

    // 편집 호출: 값을 바꿀 수 있는 함수의 대상을 부르기 전에 알린다. 함수가 바꾸는 다른 객체는
    // Registry가 빌려줄 때 알린다(55장 13b-D6).
    if (!HasFunctionFlag(schema.flags, FunctionFlags::Const) && !self.IsNull()) {
        if (const sparks::VmFaultKind refused = NoteEditorWrite(self);
            refused != sparks::VmFaultKind::None) {
            return refused;
        }
    }

    // 엔진이 요청 때 거부한 요청(레벨 스크립트 파괴 — LevelScript LD16)은 World 대신 위치마다 한
    // 번 알린다(42장 34.3절 ls3-D2·D3). 오류 값은 그대로 엔진 함수의 결과다.
    RefusedRequestCapture capture;
    const sparks::VmFaultKind invoked = InvokeFromWindow(call, binding, invocation, self, cursor);
    if (capture.Refused()) {
        NoteRefused(call, binding.name, capture.Target(), capture.Code());
    }

    if (invoked != sparks::VmFaultKind::None || call.Error() != ErrorCode::None) {
        return invoked;
    }

    if (const sparks::VmFaultKind refused = EditorRefusal(); refused != sparks::VmFaultKind::None) {
        return refused;
    }

    return WriteFunctionResult(call, binding, invocation);
}

sparks::VmFaultKind ScriptHost::NoteEditorWrite(ObjectHandle object) noexcept {
    if (registry_ == nullptr || !registry_->ObservesEditorWrites()) {
        return sparks::VmFaultKind::None;
    }

    return EditorScriptScope::NoteWrite(*registry_, object) ? sparks::VmFaultKind::None
                                                            : sparks::VmFaultKind::EditRefused;
}

sparks::VmFaultKind ScriptHost::EditorRefusal() const noexcept {
    return registry_ != nullptr && EditorScriptScope::Failure(*registry_) != ErrorCode::None
               ? sparks::VmFaultKind::EditRefused
               : sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::OnFieldWriting(uint64 handle) noexcept {
    return NoteEditorWrite(FromVm(handle));
}

void ScriptHost::NoteRefused(sparks::VmHostCall& call, StringView function, ObjectHandle target,
                             StringView code) noexcept {
    if (code != LevelScriptDestroyRejectedCode) {
        Log::Error(LogScriptHost,
                   "Engine function {Function} refused a request with an unknown code {Code}; it "
                   "is not reported per script location",
                   function, code);
        return;
    }

    ignoredTarget_ = target;
    ignoredFunction_ = function;
    call.Ignore(static_cast<uint32>(ScriptIgnoredReason::LevelScriptDestroy));
}

bool ScriptHost::RunsRpcHere(uint64 receiver, sparks::BytecodeRpcTarget target) noexcept {
    static_cast<void>(receiver);
    return registry_ == nullptr ||
           registry_->RouteUnsentRpc(EngineRpcTarget(target)) == RpcRoute::Local;
}

bool ScriptHost::RpcWaits(uint64 receiver, uint64& root) noexcept {
    root = receiver;
    if (startWaitQuery_ == nullptr) {
        return false;
    }

    ObjectHandle group;
    const bool waits = startWaitQuery_(startWaitContext_, FromVm(receiver), group);
    if (auto encoded = ToVm(group); encoded && encoded.Value() != 0) {
        root = encoded.Value();
    }

    return waits;
}

void ScriptHost::BeginRpc(uint64 receiver, sparks::BytecodeRpcTarget target) noexcept {
    if (registry_ == nullptr) {
        return;
    }

    detail::RpcCall call;
    call.registry = registry_;
    call.object = FromVm(receiver);
    call.target = EngineRpcTarget(target);
    call.serverTick = registry_->RpcServerTick();
    call.time = RpcTime::At(call.serverTick);
    openRpc_ = InitializeAt<detail::RpcScope>(rpcScope_, call);
}

void ScriptHost::EndRpc() noexcept {
    if (openRpc_ != nullptr) {
        DestroyAt(openRpc_);
        openRpc_ = nullptr;
    }
}

bool ScriptHost::IsRpcFromNetwork() noexcept {
    const detail::RpcCall* const call = detail::RpcScope::Current();
    return call != nullptr && call->fromNetwork;
}

void ScriptHost::OnIgnored(const sparks::VmIgnoredSite& site) noexcept {
    if ((site.reason & sparks::VmRpcDropReason) != 0) {
        const uint32 drop = site.reason & ~sparks::VmRpcDropReason;
        if (drop < static_cast<uint32>(sparks::VmRpcDrop::Count)) {
            ReportRpcDrop(site, drop);
            return;
        }
    }

    if (site.reason != static_cast<uint32>(ScriptIgnoredReason::LevelScriptDestroy)) {
        Log::Error(LogScriptHost, "Sparks recorded an ignored request with unknown reason {Reason}",
                   site.reason);
        return;
    }

    StringView module;
    StringView function;
    SiteNames(site.module, site.function, module, function);
    // 창은 모든 엔진 함수를 감싸므로 거부를 낸 엔진 함수 이름을 그대로 쓴다(RequestDestroy만이
    // 아니다 — 안에서 레벨 스크립트 파괴를 부르는 다른 함수도 있다, LS3a 리뷰 S4).
    Log::Warning(
        LogScriptHost,
        "{Function} in Sparks module {Module} at {Line}:{Column}: {Request} tried to "
        "destroy level script #{Actor} and was ignored; a level script is removed with its "
        "level ({Code}). Later requests here are counted, not logged",
        function, module, site.location.line, site.location.column, ignoredFunction_,
        ignoredTarget_.slot, LevelScriptDestroyRejectedCode);
    ignoredTarget_ = ObjectHandle{};
    ignoredFunction_ = StringView();
}

void ScriptHost::OnFault(const sparks::VmFault& fault, uint64 instance) noexcept {
    StringView module;
    StringView function;
    SiteNames(fault.module, fault.function, module, function);
    const StringView kind(sparks::VmFaultKindName(fault.kind));
    if (fault.kind == sparks::VmFaultKind::ClockStopped) {
        Log::Error(LogSparks,
                   "Sparks code cannot wait or use Launch in an edited world, where game time "
                   "does not advance (the fault below)");
    }

    if (fault.kind == sparks::VmFaultKind::EditRefused && registry_ != nullptr) {
        Log::Error(LogSparks,
                   "Sparks code run by an editor button tried a change that undo cannot restore "
                   "({Error}, the fault below)",
                   ErrorCodeName(EditorScriptScope::Failure(*registry_)));
    }

    if (fault.limitedField != sparks::NoBytecodeIndex && fault.module != nullptr) {
        const sparks::BytecodeModule& bytecode = fault.module->Module();
        Log::Error(LogSparks,
                   "'{Field}' holds at most {Limit} elements (its MaxCount), so the added element "
                   "was refused (the fault below)",
                   bytecode.String(bytecode.refs[fault.limitedField].name), fault.elementLimit);
    }

    if (instance == 0) {
        Log::Error(LogSparks, SparksFaultNoObjectTemplate, kind, module, fault.location.line,
                   fault.location.column, function);
        return;
    }

    Log::Error(LogSparks, SparksFaultTemplate, kind, module, fault.location.line,
               fault.location.column, function, FromVm(instance).slot);
}

void ScriptHost::OnTryFailed(const sparks::VmFailedTrySite& site) noexcept {
    StringView module;
    StringView function;
    SiteNames(site.module, site.function, module, function);
    // 오류 코드는 case 번호 + 1이다(0은 성공이라 여기 오지 않는다).
    const StringView error =
        sparks::VmScriptErrorName(static_cast<sparks::VmScriptError>(site.errorCode - 1));
    if (site.instance == 0) {
        Log::Warning(LogSparks, SparksTryNoObjectTemplate, error, module, site.location.line,
                     site.location.column, function);
        return;
    }

    Log::Warning(LogSparks, SparksTryTemplate, error, module, site.location.line,
                 site.location.column, function, FromVm(site.instance).slot);
}

bool ScriptHost::OnScriptLog(const sparks::VmLogSite& site, sparks::VmLogLevel level,
                             StringView message) noexcept {
    StringView module;
    StringView function;
    SiteNames(site.module, site.function, module, function);
    // 스크립트 문자열은 인자로만 넘긴다(템플릿으로 읽히지 않게 — lg-D3).
    switch (level) {
    case sparks::VmLogLevel::Info:
        Log::Info(LogSparks, SparksLogTemplate, message, module, site.location.line,
                  site.location.column, function);
        break;
    case sparks::VmLogLevel::Warning:
        Log::Warning(LogSparks, SparksLogTemplate, message, module, site.location.line,
                     site.location.column, function);
        break;
    case sparks::VmLogLevel::Error:
        Log::Error(LogSparks, SparksLogTemplate, message, module, site.location.line,
                   site.location.column, function);
        break;
    case sparks::VmLogLevel::Debug:
        Log::Debug(LogSparks, SparksLogTemplate, message, module, site.location.line,
                   site.location.column, function);
        break;
    }

    return true;
}

sparks::VmFaultKind ScriptHost::PrepareFromWindow(sparks::VmHostCall& call, const Binding& binding,
                                                  FunctionCall& invocation,
                                                  WindowCursor& cursor) noexcept {
    const FunctionSchema& schema = invocation.Function().Schema();
    if (auto prepared = invocation.Prepare(); !prepared) {
        return Fault(call, binding, "prepare the call", prepared.Error());
    }

    // generic 함수는 타입 인자를 첫 ClassRef 인자로 넣고 창 인자는 둘째 매개변수부터다(19.7절
    // f2c-D4).
    usize firstParameter = 0;
    if (binding.typeArgument != TypeId{}) {
        FieldValue argument(*allocator_);
        argument.kind = ValueKind::ClassReference;
        argument.guid = binding.typeArgument;
        if (auto set = invocation.SetArgument(*registry_, access_, 0, argument); !set) {
            return Fault(call, binding, "set the type argument", set.Error());
        }

        firstParameter = 1;
    }

    for (usize index = firstParameter; index < schema.parameters.Size(); ++index) {
        // 수학 미러 인자는 C++ 형식별 변환으로 frame 칸에 넣는다(12절 EI2f4).
        if (const script_math::MathMirror* mirror = MirrorOf(schema.parameters[index].value)) {
            double values[MaxValueSlots] = {};
            if (cursor.scalar > call.Scalars().Size() ||
                call.Scalars().Size() - cursor.scalar < mirror->slots ||
                !script_math::ValuesFromSlots(*mirror, call.Scalars().Data() + cursor.scalar,
                                              values)) {
                return StopOf(call, binding.name);
            }

            cursor.scalar += mirror->slots;
            if (auto set = mirror->setArgument(invocation, index, values); !set) {
                return Fault(call, binding, "set an argument", set.Error());
            }

            continue;
        }

        // Optional 인자는 단일 값 내부만이다(present — 12절 EI2f5e).
        if (schema.parameters[index].value.kind == ValueKind::Optional) {
            FieldValue argument(*allocator_);
            if (!ReadOptionalArgument(call, schema.parameters[index].element, cursor, argument)) {
                return StopOf(call, binding.name);
            }

            if (auto set = invocation.SetArgument(*registry_, access_, index, argument); !set) {
                return Fault(call, binding, "set an argument", set.Error());
            }

            continue;
        }

        // 태그 저장 값 인자는 칸에 경로로 쓴다(18장 22.5절 a2-D3).
        if (IsTagValue(schema.parameters[index].value)) {
            const sparks::VmFaultKind fault =
                SetTagArgument(call, binding, invocation, index, cursor);
            if (fault != sparks::VmFaultKind::None || call.Error() != ErrorCode::None) {
                return fault;
            }

            continue;
        }

        // 엔진 struct 인자는 칸(Prepare가 기본값으로 만든 struct)에 멤버를 경로로 쓴다(12절
        // EI2f5d).
        if (IsEngineStruct(schema.parameters[index].value)) {
            if (cursor.buf >= call.Buffers().Size()) {
                return StopOf(call, binding.name);
            }

            const sparks::VmFaultKind fault =
                SetStructArgument(call, binding, invocation, index, call.Buffers()[cursor.buf++]);
            if (fault != sparks::VmFaultKind::None || call.Error() != ErrorCode::None) {
                return fault;
            }

            continue;
        }

        // 값 Array 인자는 칸의 배열에 원소마다 쓴다(27장 31.6절).
        if (schema.parameters[index].value.kind == ValueKind::Array) {
            if (cursor.buf >= call.Buffers().Size()) {
                return StopOf(call, binding.name);
            }

            const sparks::VmFaultKind fault =
                SetArrayArgument(call, binding, invocation, index, call.Buffers()[cursor.buf++]);
            if (fault != sparks::VmFaultKind::None || call.Error() != ErrorCode::None) {
                return fault;
            }

            continue;
        }

        FieldValue argument(*allocator_);
        if (!ReadArgument(call, schema.parameters[index].value, cursor, argument)) {
            return StopOf(call, binding.name);
        }

        if (auto set = invocation.SetArgument(*registry_, access_, index, argument); !set) {
            return Fault(call, binding, "set an argument", set.Error());
        }
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::InvokeFromWindow(sparks::VmHostCall& call, const Binding& binding,
                                                 FunctionCall& invocation, ObjectHandle self,
                                                 WindowCursor& cursor) noexcept {
    const sparks::VmFaultKind prepared = PrepareFromWindow(call, binding, invocation, cursor);
    if (prepared != sparks::VmFaultKind::None || call.Error() != ErrorCode::None) {
        return prepared;
    }

    // 기반 구현 호출(`base.F(...)`)은 대상 실제 타입의 대리 기반 호출 표로 가장 가까운 C++ 구현을
    // 비가상으로 부른다(44장 33.10절 d-D5).
    auto invoked = binding.baseCall ? invocation.InvokeBase(*registry_, access_, self)
                                    : invocation.Invoke(*registry_, access_, self);
    if (!invoked) {
        return Fault(call, binding, binding.baseCall ? "invoke the base implementation" : "invoke",
                     invoked.Error());
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::WriteFunctionResult(sparks::VmHostCall& call,
                                                    const Binding& binding,
                                                    FunctionCall& invocation) noexcept {
    const FunctionSchema& schema = invocation.Function().Schema();
    // Result 반환: 함수 자신의 실패는 `Error` case(코드 case + 1), 성공은 값(12절 EI2f1).
    if (HasFunctionFlag(schema.flags, FunctionFlags::ReturnsResult)) {
        // 함수 실패 셋(12절): 메모리 고갈은 VM 실행 실패, 문맥·스레드·종료는 계약 위반, 나머지는
        // 스크립트가 처리할 `Error` case다.
        const ErrorCode failed = invocation.FunctionError();
        if (StopsExecution(failed)) {
            return Fault(call, binding, "complete", failed);
        }

        if (failed != ErrorCode::None) {
            return WriteOutcome(call, schema.result.value, ErrorCaseCode(binding, failed), nullptr);
        }

        if (schema.result.value.kind == ValueKind::Opaque) {
            return WriteOutcome(call, schema.result.value, 0, nullptr);
        }

        // 엔진 struct 결과는 결과 칸에서 그림을 읽어 struct 버퍼로 만든다(12절 EI2f5d).
        if (IsEngineStruct(schema.result.value)) {
            auto made = StructResultBuffer(call, binding, invocation);
            if (!made) {
                return sparks::VmFaultKind::ContractViolation; // 원인은 StructResultBuffer가 남겼다
            }

            if (made.Value() == nullptr) {
                return sparks::VmFaultKind::None; // 할당 실패를 알렸다
            }

            const uint64 slots[] = {static_cast<uint64>(reinterpret_cast<usize>(made.Value()))};
            return Reported(WriteOutcome(call, schema.result.value, 0, nullptr, slots),
                            binding.name, "convert the result");
        }

        // 수학 값은 frame 결과 칸(T)에서 읽는다 — 실패 코드는 위에서 먼저 봤다(12절 EI2f4).
        if (const script_math::MathMirror* mirror = MirrorOf(schema.result.value)) {
            uint64 slots[MaxValueSlots] = {};
            if (auto read = ReadMathResult(invocation, *mirror, slots); !read) {
                return Fault(call, binding, "read the result", read.Error());
            }

            return Reported(WriteOutcome(call, schema.result.value, 0, nullptr, slots),
                            binding.name, "convert the result");
        }

        FieldValue value(*allocator_);
        if (auto read = invocation.ReadResult(value); !read) {
            return Fault(call, binding, "read the result", read.Error());
        }

        return Reported(WriteOutcome(call, schema.result.value, 0, &value), binding.name,
                        "convert the result");
    }

    if (schema.result.value.kind == ValueKind::Opaque) {
        return sparks::VmFaultKind::None;
    }

    if (IsTagValue(schema.result.value)) {
        return WriteTagResult(call, binding, invocation);
    }

    if (IsEngineStruct(schema.result.value)) {
        auto made = StructResultBuffer(call, binding, invocation);
        if (!made) {
            return sparks::VmFaultKind::ContractViolation;
        }

        if (made.Value() == nullptr) {
            return sparks::VmFaultKind::None;
        }

        return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                               : sparks::VmFaultKind::ContractViolation;
    }

    if (schema.result.value.kind == ValueKind::Array) {
        return WriteArrayResult(call, binding, invocation);
    }

    if (schema.result.value.kind == ValueKind::Optional) {
        if (IsEngineStruct(schema.result.element)) {
            return WriteOptionalStructResult(call, binding, invocation);
        }

        if (MirrorOf(schema.result.element) != nullptr) {
            return WriteOptionalMathResult(call, binding, invocation);
        }

        FieldValue result(*allocator_);
        if (auto read = invocation.ReadResult(result); !read) {
            return Fault(call, binding, "read the result", read.Error());
        }

        return Reported(WriteOptionalResult(call, schema.result.element, result), binding.name,
                        "convert the result");
    }

    if (const script_math::MathMirror* mirror = MirrorOf(schema.result.value)) {
        uint64 slots[MaxValueSlots] = {};
        if (auto read = ReadMathResult(invocation, *mirror, slots); !read) {
            return Fault(call, binding, "read the result", read.Error());
        }

        if (call.Scalars().Size() < mirror->slots) {
            return Reported(sparks::VmFaultKind::ContractViolation, binding.name,
                            "convert the result");
        }

        for (usize index = 0; index < mirror->slots; ++index) {
            call.Scalars()[index] = slots[index];
        }

        return sparks::VmFaultKind::None;
    }

    FieldValue result(*allocator_);
    if (auto read = invocation.ReadResult(result); !read) {
        return Fault(call, binding, "read the result", read.Error());
    }

    // null 금지 결과(ScriptNonNull)가 null이거나 이 호출에 보이지 않으면 계약 위반이다(19.7절
    // f2c-D4 — 스크립트는 `T`로 받았다).
    if (binding.nonNull) {
        auto encoded = ToVm(result.reference);
        if (encoded && (encoded.Value() == 0 || !Observable(encoded.Value()))) {
            lastFault_ = ErrorCode::NotFound;
            Log::Error(LogScriptHost, "'{Member}' returned null, but the script expects a value",
                       binding.name);
            return sparks::VmFaultKind::ContractViolation;
        }
    }

    return Reported(WriteResult(call, schema.result.value, result), binding.name,
                    "convert the result");
}

Result<void> ScriptHost::BindComputed(const sparks::VmBindRequest& request, Binding& binding,
                                      sparks::VmHostBinding& out,
                                      StringBuilderBase& reason) noexcept {
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        reason.AppendFormat("'{}': {}", request.name, why);
        return Result<void>::Failure(error);
    };

    // verifier가 모양(필드 id 0·주인 있음)을 봤어도 묶기 전에 다시 본다.
    if (!request.id.IsZero() || request.owner.IsZero()) {
        return refuse(ErrorCode::InvalidArgument, "the computed property reference is malformed");
    }

    TypeRegistry& types = registry_->Types();
    auto getter = types.FindFunction(GuidOf(request.owner), GuidOf(request.getter));
    if (!getter) {
        return refuse(getter.Error(), "no engine getter function with this stable ID");
    }

    // 모양(SparksBinding B31): Const·Pure, static·Result 아님, 매개변수 없음, 값 반환. 노출 마커
    // (ScriptGetter·ScriptSetter — 10장 g-D4)는 모양 검사 뒤 끝에서 본다.
    const FunctionSchema& get = getter.Value().Schema();
    if (!HasFunctionFlag(get.flags, FunctionFlags::Const) ||
        !HasFunctionFlag(get.flags, FunctionFlags::Pure) ||
        HasFunctionFlag(get.flags, FunctionFlags::Static) ||
        HasFunctionFlag(get.flags, FunctionFlags::ReturnsResult) || get.parameters.Size() != 0 ||
        get.result.value.kind == ValueKind::Opaque) {
        return refuse(ErrorCode::InvalidArgument,
                      "the getter is not a const pure function without parameters that returns a "
                      "value");
    }

    if (HoldsAssetObjectReference(*this, get.result)) {
        return refuse(ErrorCode::Unsupported, AssetObjectReference);
    }

    // 값 대응은 함수 결과와 같고 창(bank·slot 수)은 같은 형식의 필드 창이다(GETF·SETF 창).
    const ValueType& value = get.result.value;
    const ValueType& element = get.result.element;
    if (IsContainerKind(value.kind)) {
        return refuse(ErrorCode::Unsupported,
                      "a computed property of a container type is not supported yet (EI2f6c)");
    }

    StringBuilder<DescriptorBytes> expected(*allocator_);
    expected.Append(">");
    if (value.kind == ValueKind::Optional) {
        // 함수 칸의 Optional은 단일 값 내부만이다(12절 EI2f5e).
        if (!IsOptionalInner(element) || IsEngineStruct(element) ||
            script_math::FindMathMirror(element.type) != nullptr) {
            return refuse(ErrorCode::Unsupported,
                          "an Optional computed property must hold a number, enum or string");
        }

        expected.Append("?<").Append(LetterOf(element)).Append(">");
        out.bank = IsBufInner(element) ? BufBank : ScalarBank;
        out.slots = static_cast<uint8>(IsBufInner(element) ? 1 : 1 + SlotsOf(element));
    } else {
        const char* letter = LetterOf(value);
        if (letter == nullptr) {
            return refuse(ErrorCode::Unsupported,
                          "the computed property type has no script value mapping");
        }

        if (IsTagValue(value)) {
            const char* why = nullptr;
            if (auto prepared = PrepareTagValues(why); !prepared) {
                return refuse(prepared.Error(), why);
            }
        }

        if (IsEngineStruct(value) && !StructLayoutIndex(value.type)) {
            return refuse(ErrorCode::Unsupported,
                          "the computed property struct has no script layout");
        }

        expected.Append(letter);
        out.bank = BankOf(value);
        out.slots = static_cast<uint8>(SlotsOf(value));
    }

    if (expected.HasFailed()) {
        return Result<void>::Failure(expected.Status().Error());
    }

    // 객체 참조 getter는 `?<x>`와 null 금지 `x`(ScriptNonNull getter — SparksBinding B32 개정 14)를
    // 모두 받는다. null 금지면 결과 null은 계약 위반이다(WriteFunctionResult — 26장 30.3절 f-D11).
    if (expected.View() != request.descriptor) {
        binding.nonNull = (value.kind == ValueKind::ObjectReference ||
                           value.kind == ValueKind::WeakObjectReference) &&
                          request.descriptor == StringView(">x");
        if (!binding.nonNull) {
            reason.AppendFormat("'{}': descriptor '{}' differs from the engine getter '{}'",
                                request.name, request.descriptor, expected.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const FunctionSchema* set = nullptr;
    const RuntimeFunctionOps* setOps = nullptr;
    if (!request.setter.IsZero()) {
        auto setter = types.FindFunction(GuidOf(request.owner), GuidOf(request.setter));
        if (!setter) {
            return refuse(setter.Error(), "no engine setter function with this stable ID");
        }

        // setter 모양(B31): static·Const·Pure 아님, 매개변수 하나, 반환은 void 또는 Result<void>.
        const FunctionSchema& schema = setter.Value().Schema();
        if (HasFunctionFlag(schema.flags, FunctionFlags::Static) ||
            HasFunctionFlag(schema.flags, FunctionFlags::Const) ||
            HasFunctionFlag(schema.flags, FunctionFlags::Pure) || schema.parameters.Size() != 1 ||
            schema.result.value.kind != ValueKind::Opaque) {
            return refuse(ErrorCode::InvalidArgument,
                          "the setter is not a non-const function with one parameter that returns "
                          "nothing or Result<void>");
        }

        // 매개변수 형식(종류·TypeId — Optional은 내부까지)이 getter 반환과 같아야 한다.
        const auto same = [](const ValueType& left, const ValueType& right) noexcept {
            return left.kind == right.kind && left.type == right.type;
        };
        const ParameterSchema& parameter = schema.parameters[0];
        if (!same(parameter.value, value) ||
            (value.kind == ValueKind::Optional && !same(parameter.element, element))) {
            return refuse(ErrorCode::TypeMismatch,
                          "the setter parameter type differs from the getter result type");
        }

        // 함수 schema는 선언 클래스의 lease가 지킨다 — 묶음은 getter 선언 클래스의 lease 하나만
        // 쥐므로 setter도 같은 클래스에 선언됐어야 한다(FindFunction은 기반 사슬까지 찾는다).
        if (setter.Value().Owner().Id() != getter.Value().Owner().Id()) {
            return refuse(ErrorCode::InvalidArgument,
                          "the setter and the getter are declared in different classes");
        }

        // frame 칸 경로는 강한 참조 쓰기를 막는다(12절 EI2f5f — CallNative 매개변수와 같다).
        if (IsEngineStruct(value)) {
            auto layout = StructLayoutIndex(value.type);
            if (layout && LayoutHasStrongReference(layout.Value())) {
                return refuse(ErrorCode::Unsupported,
                              "a struct setter holding object references is not supported");
            }
        }

        set = &schema;
        setOps = &setter.Value().Ops();
    }

    // 노출 검사(10장 g-D4): getter는 ScriptGetter, setter는 ScriptSetter이고, 모듈이 쓰는
    // 속성(일반· 생성 쓰기)은 setter가 있어야 한다.
    if (!HasFunctionFlag(get.flags, FunctionFlags::ScriptGetter)) {
        return refuse(ErrorCode::InvalidArgument,
                      "the getter is not exposed to scripts (ScriptGetter)");
    }

    if (set != nullptr && !HasFunctionFlag(set->flags, FunctionFlags::ScriptSetter)) {
        return refuse(ErrorCode::InvalidArgument,
                      "the setter is not exposed to scripts (ScriptSetter)");
    }

    if (set == nullptr && (request.written || request.initialized)) {
        return refuse(ErrorCode::InvalidArgument,
                      "the module writes a computed property that has no setter");
    }

    auto lease = getter.Value().Owner().Clone();
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    binding.owner = GuidOf(request.owner);
    binding.member = GuidOf(request.getter);
    binding.value = value;
    binding.element = element;
    binding.flags = get.flags;
    binding.computed = true;
    binding.functionOwner = Move(lease.Value());
    binding.function = &get;
    binding.functionOps = &getter.Value().Ops();
    binding.setter = set;
    binding.setterOps = setOps;
    return Result<void>::Success();
}

sparks::VmFaultKind ScriptHost::GetComputedField(sparks::VmHostCall& call, const Binding& binding,
                                                 ObjectHandle object) noexcept {
    auto owner = binding.functionOwner.Clone();
    if (!owner) {
        return Fault(call, binding, "hold the getter owner", owner.Error());
    }

    // getter는 Const라 World 파괴 지연 대상에도 부른다(B12). 창은 결과 자리뿐이다(인자 없음).
    FunctionCall invocation(
        *allocator_, FunctionHandle(Move(owner.Value()), *binding.function, *binding.functionOps));
    WindowCursor cursor;
    const sparks::VmFaultKind invoked = InvokeFromWindow(call, binding, invocation, object, cursor);
    if (invoked != sparks::VmFaultKind::None || call.Error() != ErrorCode::None) {
        return invoked;
    }

    return WriteFunctionResult(call, binding, invocation);
}

sparks::VmFaultKind ScriptHost::SetComputedField(sparks::VmHostCall& call, const Binding& binding,
                                                 ObjectHandle object) noexcept {
    // 읽기 전용 계산 속성의 대입은 컴파일러가 막는다(B32) — 오면 계약 위반이다.
    if (binding.setter == nullptr) {
        return Fault(call, binding, "write the read-only computed property",
                     ErrorCode::InvalidArgument);
    }

    auto owner = binding.functionOwner.Clone();
    if (!owner) {
        return Fault(call, binding, "hold the setter owner", owner.Error());
    }

    // 같은 값이어도 setter를 늘 부른다(같은 값 판정은 setter의 일). 창의 값이 인자 하나다.
    FunctionCall invocation(
        *allocator_, FunctionHandle(Move(owner.Value()), *binding.setter, *binding.setterOps));
    WindowCursor cursor;
    const sparks::VmFaultKind invoked = InvokeFromWindow(call, binding, invocation, object, cursor);
    if (invoked != sparks::VmFaultKind::None || call.Error() != ErrorCode::None) {
        return invoked;
    }

    if (const sparks::VmFaultKind refused = EditorRefusal();
        refused != sparks::VmFaultKind::None ||
        !HasFunctionFlag(binding.setter->flags, FunctionFlags::ReturnsResult)) {
        return refused;
    }

    // setter의 실패는 EI2f1과 같이 나눈다: 메모리 고갈은 실행 실패, 문맥·스레드·종료는 계약 위반,
    // 그 밖(값 거부)은 원인 경고 뒤 값 유지(SparksBinding B33 — UE식).
    const ErrorCode failed = invocation.FunctionError();
    if (StopsExecution(failed)) {
        return Fault(call, binding, "complete the setter", failed);
    }

    if (failed != ErrorCode::None) {
        Log::Warning(LogScriptHost,
                     "Script assignment to engine property '{Member}' was rejected ({Error}); the "
                     "property keeps its value",
                     binding.name, ErrorCodeName(failed));
    }

    return sparks::VmFaultKind::None;
}

bool ScriptHost::KnowsErrorCode(ErrorCode error) noexcept {
    if (StopsExecution(error)) {
        return true;
    }

    for (const ErrorCase& entry : ErrorCases) {
        if (entry.code == error) {
            return true;
        }
    }

    return false;
}

uint64 ScriptHost::ErrorCaseCode(const Binding& binding, ErrorCode error) noexcept {
    // 테이블에 없는 코드는 Failed와 원인 경고(새로 생긴 ErrorCode — 테이블에 더한다).
    for (const ErrorCase& entry : ErrorCases) {
        if (entry.code == error) {
            return sparks::VmErrorResultCode(entry.script);
        }
    }

    Log::Warning(LogScriptHost,
                 "Engine function '{Member}' failed with {Error}, which has no Sparks Error case; "
                 "it is reported as Error.Failed",
                 binding.name, ErrorCodeName(error));
    return sparks::VmErrorResultCode(sparks::VmScriptError::Failed);
}

sparks::VmFaultKind ScriptHost::WriteOutcome(sparks::VmHostCall& call, const ValueType& type,
                                             uint64 code, const FieldValue* value,
                                             const uint64* valueSlots) noexcept {
    // Scalar Result(T가 Scalar·void): 결과 창 Scalar 0번이 코드, 1번부터 값(실패면 0). Buf
    // Result(T가 문자열): 결과 버퍼(VM OK·ERR와 같은 배치)를 Buf 창 0번에 둔다.
    const bool hasValue = type.kind != ValueKind::Opaque;
    if (!hasValue || BankOf(type) == ScalarBank) {
        const usize count = hasValue ? SlotsOf(type) : 0;
        if (call.Scalars().Size() < 1 + count) {
            return sparks::VmFaultKind::ContractViolation;
        }

        uint64 slots[MaxValueSlots] = {};
        if (valueSlots != nullptr) {
            for (usize index = 0; index < count; ++index) {
                slots[index] = valueSlots[index];
            }
        } else if (value != nullptr && !ScalarsOf(type, *value, slots)) {
            return sparks::VmFaultKind::ContractViolation;
        }

        call.Scalars()[0] = code;
        for (usize index = 0; index < count; ++index) {
            call.Scalars()[1 + index] = slots[index]; // 실패·값 없음이면 0
        }

        return sparks::VmFaultKind::None;
    }

    if (BankOf(type) != BufBank) {
        return sparks::VmFaultKind::ContractViolation;
    }

    sparks::VmExecution& execution = call.Execution();
    sparks::VmBuffer* text = nullptr;
    if (code == 0 && valueSlots != nullptr) {
        // 이미 만든 Buf 값(struct 버퍼 — 12절 EI2f5d)을 넘겨받는다.
        text = reinterpret_cast<sparks::VmBuffer*>(static_cast<usize>(valueSlots[0]));
    } else if (code == 0) {
        auto made = BufferOfValue(execution, type, value);
        if (!made) {
            return BufferFault(call, made.Error());
        }

        text = made.Value();
    }

    const uint64 slots[] = {static_cast<uint64>(reinterpret_cast<usize>(text))};
    auto result = execution.NewResult(
        code, BufBank, code == 0 ? Span<const uint64>(slots, 1) : Span<const uint64>());
    if (!result) {
        // NewResult는 실패해도 넘긴 값 참조(text)를 놓는다 — 여기서 다시 놓지 않는다.
        call.Fail(result.Error());
        return sparks::VmFaultKind::None;
    }

    return call.PutBuffer(0, result.Value()) ? sparks::VmFaultKind::None
                                             : sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptHost::MakeLiteral(sparks::VmHostCall& call) noexcept {
    // 묶을 때 고른 공급자의 make다(22절 a-D4).
    if (call.Binding() >= bindings_.Size() ||
        bindings_[call.Binding()].kind != sparks::BytecodeRefKind::Literal) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const Binding& literal = bindings_[call.Binding()];
    return literal.make(literal.provider, literal.providerValue, call);
}

sparks::VmFaultKind ScriptHost::ResolveVirtual(sparks::VmHostCall& call, uint64 receiver,
                                               sparks::VmVirtualTarget& target) noexcept {
    if (call.Binding() >= bindings_.Size() ||
        bindings_[call.Binding()].kind != sparks::BytecodeRefKind::VirtualFunction ||
        virtualSink_ == nullptr) {
        return sparks::VmFaultKind::ContractViolation;
    }

    const StringView name = bindings_[call.Binding()].name;
    const usize dot = VirtualMemberDot(name); // 묶을 때 있음을 봤다
    const StringView member(name.Data() + dot + 1, name.ByteCount() - dot - 1);
    return virtualSink_(virtualContext_, call, receiver, name, member, target);
}

bool ScriptHost::IsA(uint64 handle, uint64 type) noexcept {
    // host 값은 객체 타입이 아니다(c2-D2).
    if (IsScriptHostValue(handle) || type >= bindings_.Size() ||
        bindings_[type].kind != sparks::BytecodeRefKind::Type ||
        bindings_[type].owner == TypeId{}) {
        return false;
    }

    // 엔진·Sparks 클래스는 기반 사슬, 엔진 interface는 구현 테이블이다(SR-D4).
    auto lease = registry_->AcquireType(access_, FromVm(handle));
    if (!lease) {
        return false;
    }

    const TypeId expected = bindings_[type].owner;
    return lease.Value().IsA(expected) || lease.Value().Implements(expected);
}

bool ScriptHost::IsOtherTypeObject(ObjectHandle object, TypeId expected) const noexcept {
    if (object.IsNull() || expected == TypeId{}) {
        return false;
    }

    auto lease = registry_->AcquireType(access_, object);
    return lease && !lease.Value().IsA(expected) && !lease.Value().Implements(expected);
}

bool ScriptHost::AppendEnumName(uint64 type, uint64 value, StringBuilderBase& out) noexcept {
    if (type >= bindings_.Size() || bindings_[type].kind != sparks::BytecodeRefKind::Type) {
        return false;
    }

    auto lease = registry_->Types().AcquireValueType(bindings_[type].owner, TypeKind::Enum);
    if (!lease) {
        return false;
    }

    // case 이름은 binding schema `cases`와 같은 실효 도구 이름이다(도구 이름이 없으면 C++ 이름).
    const EnumeratorSchema* entry = EnumeratorOfCase(lease.Value().Enum(), value);
    if (entry == nullptr) {
        return false;
    }

    const Span<const char> name = entry->toolName.IsEmpty() ? entry->name : entry->toolName;
    out.Append(StringView(name.Data(), name.Size()));
    return true;
}

bool ScriptHost::IsInputActionClassField(const sparks::BytecodeModule& bytecode,
                                         const sparks::BytecodeTypeField& field) noexcept {
    if (field.bank != static_cast<uint8>(sparks::BytecodeBank::Ref) || field.slots != 1 ||
        field.type == sparks::NoBytecodeIndex) {
        return false;
    }

    const StringView type = bytecode.String(field.type);
    return type == "InputAction" || type == "InputAction?";
}

bool ScriptHost::IsCVarRefClassField(const sparks::BytecodeModule& bytecode,
                                     const sparks::BytecodeTypeField& field) noexcept {
    if (field.bank != static_cast<uint8>(sparks::BytecodeBank::Ref) || field.slots != 1 ||
        field.type == sparks::NoBytecodeIndex) {
        return false;
    }

    return bytecode.String(field.type).StartsWith("CVarRef<");
}

bool ScriptHost::IsVmOnlyClassField(const sparks::BytecodeModule& bytecode,
                                    const sparks::BytecodeTypeField& field) noexcept {
    // InputAction 필드는 엔진 필드다(23장 27.13절 g5-D3 — 20장 c2-D4의 VM 전용 예외를 걷었다).
    return (field.flags & sparks::BytecodeFieldHeld) != 0 || IsCVarRefClassField(bytecode, field);
}

void ScriptHost::OnFieldWritten(uint64 handle, const sparks::VmLinkedModule& module, uint32,
                                uint32 field) noexcept {
    // VM 전용 필드(유지 자원 — 10절, CVarRef — 21장 d-D9)는 엔진 필드가 아니다. FieldId로
    // runtime에 넘긴다(옛 revision 번호·다른 모듈 기반 필드도 같은 FieldId다).
    const sparks::BytecodeModule& bytecode = module.Module();
    if (writeSink_ == nullptr || field >= bytecode.classFields.Size() ||
        IsVmOnlyClassField(bytecode, bytecode.classFields[field])) {
        return;
    }

    const sparks::BytecodeStableId& id = bytecode.classFields[field].id;
    writeSink_(writeContext_, handle, Guid{id.high, id.low});
}

bool ScriptHost::ReadArgument(sparks::VmHostCall& call, const ValueType& type, WindowCursor& cursor,
                              FieldValue& out) noexcept {
    Span<const uint64> slots;
    const sparks::VmBuffer* buffer = nullptr;
    switch (BankOf(type)) {
    case ScalarBank: {
        const usize count = SlotsOf(type);
        if (cursor.scalar > call.Scalars().Size() ||
            call.Scalars().Size() - cursor.scalar < count) {
            return false;
        }

        slots = Span<const uint64>(call.Scalars().Data() + cursor.scalar, count);
        cursor.scalar += count;
        break;
    }
    case RefBank:
        if (cursor.ref >= call.Refs().Size()) {
            return false;
        }

        slots = Span<const uint64>(call.Refs().Data() + cursor.ref, 1);
        ++cursor.ref;
        break;
    case BufBank:
        if (cursor.buf >= call.Buffers().Size()) {
            return false;
        }

        buffer = call.Buffers()[cursor.buf++];
        break;
    default:
        return false;
    }

    auto read = ValueFromVm(type, slots, buffer, out);
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        call.Fail(read.Error());
    }

    return static_cast<bool>(read);
}

Result<void> ScriptHost::ValueFromVm(const ValueType& type, Span<const uint64> slots,
                                     const sparks::VmBuffer* buffer, FieldValue& out) noexcept {
    using Out = Result<void>;
    out.kind = type.kind;
    switch (BankOf(type)) {
    case ScalarBank:
        if (slots.Size() != SlotsOf(type)) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        return FromScalars(type, slots.Data(), out) ? Out::Success()
                                                    : Out::Failure(ErrorCode::InvalidArgument);
    case RefBank: {
        if (slots.Size() != 1) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        // 죽은·숨은 handle은 null로 읽힌다(VM 계약 — 생존은 쓸 때 관찰 문맥으로 판정, SparksVm
        // 6.2절·b2-D7). non-null을 요구하는 대상(Required)만 엔진이 거부한다.
        const uint64 value = slots[0];
        out.reference = value != 0 && Observable(value) ? FromVm(value) : ObjectHandle{};
        return Out::Success();
    }
    case BufBank: {
        if (!slots.IsEmpty()) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        if (type.kind == ValueKind::Text) {
            // null은 빈 Text다(b-D5). 문자열 버퍼가 오면 손상이다(링크가 서술자를 대조했다).
            const Text* text = nullptr;
            if (!TextOfBuffer(buffer, text)) {
                return Out::Failure(ErrorCode::CorruptData);
            }

            out.text = text != nullptr ? text->Clone() : Text();
            return Out::Success();
        }

        return out.string.TryAssign(buffer == nullptr ? StringView() : sparks::VmStringOf(buffer));
    }
    default:
        return Out::Failure(ErrorCode::Unsupported);
    }
}

bool ScriptHost::FromScalars(const ValueType& type, const uint64* slots, FieldValue& out) noexcept {
    const uint64 slot = slots[0];
    out.kind = type.kind;
    if (type.kind == ValueKind::Bool) {
        out.boolean = slot != 0;
    } else if (type.kind == ValueKind::Float32) {
        // 가장 가까운 float로 반올림한다. float 범위를 넘으면 무한을 넣지 않고 거부한다(12절
        // EI2f4).
        const double value = platform::BitCast<double>(slot);
        const float narrowed = static_cast<float>(value);
        if (!math::IsFinite(narrowed)) {
            Log::Error(LogScriptHost, "Script value {Value} does not fit an engine float32", value);
            return false;
        }

        out.float32 = narrowed;
    } else if (type.kind == ValueKind::Float64) {
        out.float64 = platform::BitCast<double>(slot);
    } else if (type.kind == ValueKind::Enum) {
        // case 번호 → 엔진 열거자 값(Hidden을 뺀 순).
        auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Enum);
        const EnumeratorSchema* entry =
            lease ? EnumeratorOfCase(lease.Value().Enum(), slot) : nullptr;
        if (entry == nullptr) {
            Log::Error(LogScriptHost, "Script enum case {Case} has no engine enumerator", slot);
            return false;
        }

        out.signedInteger = entry->value;
        out.type = type.type;
    } else if (type.kind == ValueKind::SoftObjectReference) {
        // 최상위 엔진 소프트 참조는 `Soft<T>?` [있음, AssetLo, AssetHi]다(경로 없음 — 12절
        // EI2f3). 검사를 먼저 하고 통과한 값만 out에 쓴다.
        Guid asset{};
        if (!SoftOfSlots(slots, ScriptOptionalSoftSlots, "an engine value", asset)) {
            return false;
        }

        out.guid = asset;
        out.string.Clear();
    } else if (type.kind == ValueKind::ClassReference) {
        // 최상위 `Class<T>?` [있음, 번호] → 클래스 TypeId(없음은 null — 23장 27.9절 g4c1-D3).
        if (!ClassOfSlots(slots, static_cast<uint32>(SlotsOf(type)), "an engine value", out.guid)) {
            return false;
        }
    } else if (IsUnsignedKind(type.kind)) {
        out.unsignedInteger = slot;
    } else {
        out.signedInteger = static_cast<int64>(slot);
    }

    return true;
}

Result<void> ScriptHost::SoftSlotsOf(const Guid& asset, uint32 count, StringView member,
                                     uint64* slots) noexcept {
    if (count != ScriptSoftSlots && count != ScriptOptionalSoftSlots) {
        Log::Error(LogScriptHost, "{Member} has {Count} Soft slots; a Soft value has 2 or 3",
                   member, count);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 slot = 0; slot < count; ++slot) {
        slots[slot] = 0;
    }

    if (asset == Guid{}) {
        if (count == ScriptOptionalSoftSlots) {
            return Result<void>::Success();
        }

        Log::Error(LogScriptHost,
                   "{Member} is a required Soft field; an empty soft reference cannot be written "
                   "to it",
                   member);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // `Soft<T>?`는 있음 마커 뒤에 둔다.
    const uint32 first = count - ScriptSoftSlots;
    if (first != 0) {
        slots[0] = 1;
    }

    AssetSlots(asset, slots[first], slots[first + 1]);
    return Result<void>::Success();
}

bool ScriptHost::SoftOfSlots(const uint64* slots, uint32 count, StringView member,
                             Guid& out) noexcept {
    if (count == ScriptSoftSlots) {
        out = AssetOfSlots(slots[0], slots[1]);
        return true;
    }

    if (count != ScriptOptionalSoftSlots) {
        Log::Error(LogScriptHost, "{Member} has {Count} Soft slots; a Soft value has 2 or 3",
                   member, count);
        return false;
    }

    // VM의 없음은 모든 slot이 0이고(묶음 같음은 비트 비교 — SparksVm 6절) VM의 Soft 값은 늘
    // 에셋이 있으므로, 그 밖(있음이 0·1 밖, 0이 아닌 slot을 단 없음, 에셋 0인 있음)은 VM이 만들
    // 수 없는 값이다.
    const Guid asset = AssetOfSlots(slots[1], slots[2]);
    if (slots[0] > 1 || (slots[0] == 0) != (asset == Guid{})) {
        Log::Error(LogScriptHost,
                   "Script Soft value [{Present}, {Lo}, {Hi}] of {Member} is not a value the VM "
                   "makes",
                   slots[0], slots[1], slots[2], member);
        return false;
    }

    out = asset;
    return true;
}

bool ScriptHost::ScalarsOf(const ValueType& type, const FieldValue& value,
                           uint64 (&slots)[MaxValueSlots]) noexcept {
    for (uint64& entry : slots) {
        entry = 0;
    }

    uint64& slot = slots[0];
    if (type.kind == ValueKind::SoftObjectReference) {
        // 에셋 안 하위 객체 경로는 Sparks `Soft<T>`로 나타낼 수 없다(에셋 단위 — 12절 EI2f3).
        // 경로를 조용히 버리지 않고 거부한다.
        if (value.string.ByteCount() != 0) {
            Log::Error(LogScriptHost,
                       "An engine soft reference with an object path ('{Path}') cannot be read "
                       "as a Sparks Soft value",
                       value.string.View());
            return false;
        }

        if (value.guid != Guid{}) {
            slots[0] = 1;
            AssetSlots(value.guid, slots[1], slots[2]);
        }

        return true;
    }

    if (type.kind == ValueKind::Bool) {
        slot = value.boolean ? 1 : 0;
    } else if (type.kind == ValueKind::Float32 || type.kind == ValueKind::Float64) {
        // host 경계의 VM 실수는 유한이다(SparksVm V8 — 12절 EI2f4): 엔진의 NaN·무한은 거부한다.
        const double real =
            type.kind == ValueKind::Float32 ? static_cast<double>(value.float32) : value.float64;
        if (!math::IsFinite(real)) {
            Log::Error(LogScriptHost,
                       "Engine value {Value} is not finite; scripts only receive "
                       "finite numbers",
                       real);
            return false;
        }

        slot = platform::BitCast<uint64>(real);
    } else if (type.kind == ValueKind::Enum) {
        // 엔진 열거자 값 → case 번호(Hidden·선언 밖 값은 Sparks에 없다 — 계약 위반).
        auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Enum);
        if (!lease || !CaseOfValue(lease.Value().Enum(), value.signedInteger, slot)) {
            Log::Error(LogScriptHost,
                       "Engine enum value {Value} has no Sparks case (hidden or undeclared)",
                       value.signedInteger);
            return false;
        }
    } else if (type.kind == ValueKind::ClassReference) {
        // 클래스 TypeId → 최상위 `Class<T>?` [있음, 번호](23장 27.9절 g4c1-D3 — 처음 보는 클래스면
        // 테이블에 더한다).
        if (!ClassSlotsOf(value.guid, static_cast<uint32>(SlotsOf(type)), slots)) {
            return false;
        }
    } else if (IsUnsignedKind(type.kind)) {
        slot = value.unsignedInteger;
    } else {
        slot = static_cast<uint64>(value.signedInteger);
    }

    return true;
}

sparks::VmFaultKind ScriptHost::WriteResult(sparks::VmHostCall& call, const ValueType& type,
                                            const FieldValue& value) noexcept {
    switch (BankOf(type)) {
    case ScalarBank: {
        const usize count = SlotsOf(type);
        uint64 slots[MaxValueSlots] = {};
        if (call.Scalars().Size() < count || !ScalarsOf(type, value, slots)) {
            return sparks::VmFaultKind::ContractViolation;
        }

        for (usize index = 0; index < count; ++index) {
            call.Scalars()[index] = slots[index];
        }

        return sparks::VmFaultKind::None;
    }
    case RefBank: {
        auto encoded = ToVm(value.reference);
        if (call.Refs().Size() == 0 || !encoded) {
            return sparks::VmFaultKind::ContractViolation;
        }

        call.Refs()[0] = encoded.Value();
        return sparks::VmFaultKind::None;
    }
    case BufBank: {
        auto buffer = BufferOfValue(call.Execution(), type, &value);
        if (!buffer) {
            // 버퍼 할당 실패다(실행이 OutOfMemory로 끝난다).
            return BufferFault(call, buffer.Error());
        }

        return call.PutBuffer(0, buffer.Value()) ? sparks::VmFaultKind::None
                                                 : sparks::VmFaultKind::ContractViolation;
    }
    default:
        return sparks::VmFaultKind::ContractViolation;
    }
}

Result<sparks::VmBuffer*> ScriptHost::BufferOfValue(sparks::VmExecution& execution,
                                                    const ValueType& type,
                                                    const FieldValue* value) noexcept {
    // Text는 엔진 Text 사본을 쥔 Text 버퍼(빈 Text는 null — b-D5), 그 밖은 문자열 버퍼다.
    if (type.kind == ValueKind::Text) {
        return value == nullptr ? Result<sparks::VmBuffer*>::Success(nullptr)
                                : TextBufferOf(execution, value->text);
    }

    return execution.NewString(value == nullptr ? StringView() : value->string.View());
}

sparks::VmFaultKind ScriptHost::BufferFault(sparks::VmHostCall& call, ErrorCode error) noexcept {
    // 할당 실패는 실행을 OutOfMemory로 끝낸다. 그 밖(Text 해제 hook 없음 — 원인 로그는
    // TextBufferOf가)은 계약 위반이다.
    if (error == ErrorCode::OutOfMemory) {
        call.Fail(error);
        return sparks::VmFaultKind::None;
    }

    return sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptHost::WriteZero(sparks::VmHostCall& call,
                                          const ValueType& type) noexcept {
    // 0 값: 수는 0, enum은 첫 case(번호 0), 객체는 null, 문자열은 빈 글자, 수학 값은 모든 성분
    // 0이다.
    if (IsEngineStruct(type)) {
        // 엔진 struct의 0 값은 schema 기본값 struct다(멤버를 읽을 수 있는 값 — null이면 멤버 읽기가
        // 계약 위반이 된다).
        auto layout = StructLayoutIndex(type.type);
        auto image =
            layout ? DefaultImage(layout.Value()) : Result<uint32>::Failure(layout.Error());
        if (!image) {
            return sparks::VmFaultKind::ContractViolation;
        }

        auto made = MaterializeImage(call.Execution(), image.Value());
        if (!made) {
            call.Fail(made.Error());
            return sparks::VmFaultKind::None;
        }

        return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                               : sparks::VmFaultKind::ContractViolation;
    }

    // 빈 TagSet은 null 버퍼다(Tag의 0 값 — 없음 — 은 아래 Scalar 0이다).
    if (script_tags::TagValueOf(type) == script_tags::TagValueKind::TagSet) {
        return call.PutBuffer(0, nullptr) ? sparks::VmFaultKind::None
                                          : sparks::VmFaultKind::ContractViolation;
    }

    if (type.kind == ValueKind::Struct) {
        const usize count = SlotsOf(type);
        if (count == 0 || call.Scalars().Size() < count) {
            return sparks::VmFaultKind::ContractViolation;
        }

        for (usize index = 0; index < count; ++index) {
            call.Scalars()[index] = 0;
        }

        return sparks::VmFaultKind::None;
    }

    FieldValue zero(*allocator_);
    zero.kind = type.kind;
    if (type.kind == ValueKind::Enum) {
        auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Enum);
        const EnumeratorSchema* first = lease ? EnumeratorOfCase(lease.Value().Enum(), 0) : nullptr;
        if (first == nullptr) {
            return sparks::VmFaultKind::ContractViolation;
        }

        zero.signedInteger = first->value;
    }

    return WriteResult(call, type, zero);
}

sparks::VmFaultKind ScriptHost::Fault(sparks::VmHostCall& call, const Binding& binding,
                                      const char* operation, ErrorCode error) noexcept {
    lastFault_ = error;
    if (error == ErrorCode::OutOfMemory) {
        call.Fail(error);
        return sparks::VmFaultKind::None;
    }

    // 계약 위반(schema와 모듈이 어긋났거나 대상이 맞지 않다 — SL 8.4절)의 원인을 남긴다(VM fault는
    // 위치만 안다).
    Log::Error(LogScriptHost,
               "Script use of engine member '{Member}' failed to {Operation}: {Error}",
               binding.name, StringView(operation), ErrorCodeName(error));
    return sparks::VmFaultKind::ContractViolation;
}

} // namespace rocks
