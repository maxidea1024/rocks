#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/ExternalFieldOps.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <SparksVm/VmSession.h>
#include "ScriptMath.h"

// 등록한 Sparks 클래스의 기록이다(Docs/Design/ScriptRuntime/README.ko.md 10절 — EI2d2).
// TypeRegistry는 함수표의 `external` 포인터와 externalInstance context를 보관하므로 기록은 등록
// 동안 주소가 바뀌지 않는다(runtime이 UniquePtr로 쥔다).
namespace rocks {

class ScriptRuntime;

namespace detail {

// Tick 계열 hook 종류 수다(Tick·FixedTick·LateTick — 14절 EI3b1d).
inline constexpr usize ScriptTickHookKinds = 3;

struct ScriptClassRecord;

// 스크립트 필드 하나의 객체 밖 함수표와 그 context다(SR-D9).
struct ScriptFieldRecord {
    // 클래스 필드의 주인 기록이다(Sparks struct 상자 멤버 — 12절 EI2f8e3e2 — 는 null).
    ScriptClassRecord* owner = nullptr;
    // 기록을 쥔 runtime과 주인 이름(클래스 또는 struct — 원인 로그)이다.
    ScriptRuntime* runtime = nullptr;
    StringView ownerName;
    Guid id{};
    ValueKind kind = ValueKind::Opaque;
    // 엔진 필드 값 형식이다(enum이면 그 TypeId — 12절 EI2f8b).
    ValueType value{};
    // 필드 이름(모듈 문자열 — 모듈은 등록보다 오래 산다)과 수학 미러 필드의 표 항목(12절 EI2f8a —
    // 아니면 null)이다.
    StringView name;
    const script_math::MathMirror* mirror = nullptr;
    // Optional 필드의 내부 형식이다(12절 EI2f8a2 — 수학 내부면 mirror가 그 표 항목). 배열·Set은
    // 원소, Map은 값 형식이다(12절 EI2f8d).
    ValueType element{};
    // Map 필드의 키 형식이다(12절 EI2f8d2b3 — 아니면 비어 있다).
    ValueType key{};
    // 엔진 struct 필드(12절 EI2f8c)의 struct lease(값 연산이 그 레코드를 가리킨다 — 함수표보다 오래
    // 쥔다), 상자 값 연산·칸, host 배치 번호다.
    TypeLease structType;
    RuntimeValueOps structValueOps;
    RuntimeParameterOps structSlot;
    usize structLayout = 0;
    sparks::VmFieldLocation location;
    RuntimeExternalFieldOps ops;
    // Sparks struct 상자 멤버(컨테이너·`S?` — 12절 EI2f8e3e2)의 VM 버퍼 ↔ 상자 변환이다(host 배치
    // 멤버가 가리킨다 — 클래스 필드는 비어 있다).
    ScriptHost::BoxedMember hostBox;
};

// 모듈이 선언한 Sparks enum의 런타임 등록이다(12절 EI2f8e2). 기록의 주소가 enum의 native 키다
// (C++ 형식이 없다 — RegisterEnum이 고유 키를 요구한다).
struct ScriptEnumRecord {
    explicit ScriptEnumRecord(Allocator& allocator) noexcept : toolName(allocator) {
    }

    TypeId id{};
    TypeRegistrationToken token{};
    String toolName;
};

// 모듈이 선언한 Sparks struct의 런타임 등록이다(12절 EI2f8e3d — 런타임 struct, ExternalFieldStorage
// 21절 XF10). 함수표의 constructContext·native 키가 배치(layout — 멤버와 기본 이미지)를 가리키므로
// 기록은 등록 동안 주소가 바뀌지 않는다(runtime이 UniquePtr로 쥔다). 멤버 struct의 값 연산(inners
// — 멤버 수만큼 미리 잡아 주소가 바뀌지 않는다)은 그 타입 lease(leases)가 살아 있는 동안 유효하다.
// 배치의 기본 이미지 칸이 소멸 때 inners로 struct 값을 놓으므로 leases·inners를 배치보다 먼저
// 선언한다(배치가 먼저 소멸한다).
struct ScriptStructRecord {
    explicit ScriptStructRecord(Allocator& allocator) noexcept
        : toolName(allocator), leases(allocator), inners(allocator), boxes(allocator),
          layout(allocator), fields(allocator) {
    }

    TypeId id{};
    TypeRegistrationToken token{};
    String toolName;
    Array<TypeLease> leases;
    Array<RuntimeValueOps> inners;
    // 상자 멤버(컨테이너·Optional — 12절 EI2f8e3e2)의 기록이다: 멤버 함수표(ops)·상자 형식(원소
    // struct lease·값 연산)·host 변환. 배치의 기본 이미지 칸이 소멸 때 이 함수표로 상자를 놓으므로
    // 배치보다 먼저 선언한다.
    Array<UniquePtr<ScriptFieldRecord>> boxes;
    ErasedStructLayout layout;
    Array<FieldSchema> fields;
};

// 소유 component 필드 하나다(Docs/Design/ScriptRuntime/08-EI2f9.ko.md f9-D1·D4 — 선언 subobject의
// 소유 필드 = Core 런타임 참조 칸).
struct ScriptOwnedComponent {
    Guid id{};       // FieldId = SubobjectGuid
    TypeId type{};   // component 클래스
    StringView name; // 필드 이름(모듈 문자열 — 원인 로그)
    // VM instance Ref 자리(기반 사슬 위치 — hook이 subobject handle을 둔다)와 캡처 초안 번호다.
    uint32 refLocation = 0;
    uint32 draft = sparks::NoBytecodeIndex;
};

struct ScriptClassRecord {
    explicit ScriptClassRecord(Allocator& allocator) noexcept
        : name(allocator), toolName(allocator), fields(allocator), fieldOps(allocator),
          scriptFields(allocator), owned(allocator), subobjects(allocator), subobjectOps(allocator),
          initial(allocator) {
    }

    ScriptRuntime* runtime = nullptr;
    const sparks::VmLinkedModule* module = nullptr;
    uint32 classIndex = sparks::NoBytecodeIndex;
    TypeId id{};
    TypeRegistrationToken token{};
    bool registered = false;
    // 캡처가 있으면 참(NeedsInit이면 거짓 — attach는 0 값, raw load는 Unsupported).
    bool captured = false;
    // 기반 사슬의 Sparks 필드 수(바뀐 필드 자리 — InstanceState::dirty).
    uint32 chainFields = 0;
    // 기반이 이 runtime의 Sparks 클래스면 그 기록(엔진 기반이면 null).
    ScriptClassRecord* base = nullptr;
    // 수명 통로 hook 비트(14절 EI3b1b — 기반 Sparks 사슬 누적): Awake·Enable·Disable·Destroy는 늘,
    // Start·Tick 계열은 사슬이 선언했을 때만.
    uint32 lifecycleHooks = 0;
    // `@tick` 값(14절 EI3b1d)이다: Tick·FixedTick·LateTick 순으로 hook 종류마다 기반 사슬부터
    // 값마다 파생 지정이 이긴 것(kind·function은 쓰지 않는다)과, 그것을 모은 클래스 Tick
    // 기본값이다.
    sparks::BytecodeHook tickHooks[ScriptTickHookKinds] = {};
    ExternalTickDefaults tickDefaults{};
    String name;
    String toolName;
    Array<FieldSchema> fields;
    Array<RuntimeFieldOps> fieldOps;
    Array<UniquePtr<ScriptFieldRecord>> scriptFields;
    // 이 클래스가 선언한 소유 component 필드와 펼친 subobject 표(기반 표 + 자기 항목 — 자기 항목이
    // 있을 때만 쓴다, f9-D1)다.
    Array<ScriptOwnedComponent> owned;
    Array<SubobjectSchema> subobjects;
    Array<RuntimeSubobjectOps> subobjectOps;
    sparks::VmInitialValues initial;
};

// 클래스 등록·instance hook·객체 밖 함수표의 구현이다(ScriptRuntime의 friend — ScriptClasses.cpp).
struct ScriptClassOps;

// VM이 바꾼 스크립트 필드(record 사슬의 FieldId field)의 값을 엔진 필드가 담을 수 없으면(Color의
// float 범위 밖 성분 — 12절 EI2f8a) 필드 이름과 함께 원인 경고를 남긴다. 엔진 load(저장·경로
// 읽기)가 실패하기 전에 원인을 알린다(FlushFieldWrites가 부른다).
void WarnUnstorableScriptField(ScriptRuntime& runtime, uint64 handle,
                               const ScriptClassRecord& record, const Guid& field) noexcept;

} // namespace detail

} // namespace rocks
