#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/ExternalFieldOps.h>
#include <Object/FunctionBinding.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <SparksVm/VmSession.h>
#include "ScriptMath.h"
#include "ScriptRegenerationWork.h"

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
    // 주인 클래스 기록의 scriptFields 안 번호다(공유 등록 dispatch — 16장 20.3절 g2-D3).
    uint32 index = 0;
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
    // 필드 정규 key({모듈 경로, `클래스.필드`} — 18절 e2-D2)다. 엔진 경로 쓰기를 VM 쓰기 기록에
    // 넣을 때 쓴다(링크의 Field 참조 key와 같은 글자). 이름은 runtime key 저장소에 있다(Sparks
    // struct 상자 멤버는 비어 있다).
    StringView keyPath;
    StringView keyName;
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
    // 태그 필드 종류다(ScriptTagField — 0은 아님, 18장 22.5절 a2-D5).
    uint8 tagField = 0;
    // host 값 필드의 종류다(InputAction은 Guid 칸 — 23장 27.13절 g5-D1, Asset은 소프트 참조 칸 —
    // 25장 29.7절 a2-D2, 아니면 None).
    ScriptHostValueKind hostValue = ScriptHostValueKind::None;
    // 원소(Map 값 포함)·키 칸의 host 값 종류다(23장 27.15절 g5b-D2 — InputAction 원소·키, Asset
    // 원소·Map 값).
    ScriptHostValueKind elementHostValue = ScriptHostValueKind::None;
    ScriptHostValueKind keyHostValue = ScriptHostValueKind::None;
    // host 값 자리가 `T?`가 아니라 없음을 받지 않는지다(a2-D5 — 필드·원소·키).
    bool hostValueRequired = false;
    bool elementHostValueRequired = false;
    bool keyHostValueRequired = false;
    // 원소마다 ID를 가진 목록(`NetArray`·`NetList`)인지다(56장 7b-D29 — 엔진 값 종류는 Array).
    bool elementIds = false;
};

// Sparks 태그 필드의 종류다(18장 22.5절 a2-D5): `Tag`(Scalar 1 — 이름 번호, 없음이 없다),
// `Tag?`(Scalar 2 — 있음 표지·이름 번호), `TagSet`(Buf 1). 엔진 형식은 tags::Tag·tags::TagSet이다.
enum class ScriptTagField : uint8 {
    None,
    Tag,
    OptionalTag,
    TagSet
};

// 모듈이 선언한 Sparks enum의 런타임 등록이다(12절 EI2f8e2). 기록의 주소가 enum의 native 키다
// (C++ 형식이 없다 — RegisterEnum이 고유 키를 요구한다).
struct ScriptEnumRecord {
    explicit ScriptEnumRecord(Allocator& allocator) noexcept : toolName(allocator) {
    }

    TypeId id{};
    TypeRegistrationToken token{};
    // 이 기록이 TypeRegistry 등록(token)을 쥐는지다(16장 20.3절 g2-D4 — 합류한 runtime의 기록은
    // 거짓: 등록은 등록 runtime 몫이다).
    bool registration = false;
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
          layout(allocator), fields(allocator), fieldNets(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          fieldEditors(allocator), editorOrder(allocator)
#endif
    {
    }

    TypeId id{};
    TypeRegistrationToken token{};
    // 이 기록이 TypeRegistry 등록(token)을 쥐는지다(16장 20.3절 g2-D4 — 합류한 runtime의 기록은
    // 거짓: 등록은 등록 runtime 몫이다).
    bool registration = false;
    String toolName;
    Array<TypeLease> leases;
    Array<RuntimeValueOps> inners;
    // 상자 멤버(컨테이너·Optional — 12절 EI2f8e3e2)의 기록이다: 멤버 함수표(ops)·상자 형식(원소
    // struct lease·값 연산)·host 변환. 배치의 기본 이미지 칸이 소멸 때 이 함수표로 상자를 놓으므로
    // 배치보다 먼저 선언한다.
    Array<UniquePtr<ScriptFieldRecord>> boxes;
    ErasedStructLayout layout;
    Array<FieldSchema> fields;
    // `@net` 멤버의 값 지정자다(56장 7b-D10): fields의 net이 가리킨다 — 멤버 수만큼 미리 잡는다.
    Array<FieldNetMeta> fieldNets;
#if ROCKS_WITH_EDITOR_DATA
    // 편집 블록(35장 32.109절 f3b2-D1): fields의 editor가 가리킨다 — 멤버 수만큼 미리 잡아 주소가
    // 바뀌지 않는다. editorOrder는 typeEditor.fieldOrder의 저장소다.
    Array<FieldEditorMeta> fieldEditors;
    Array<Guid> editorOrder;
    TypeEditorMeta typeEditor{};
#endif
    // host 배치 번호다(AddStructLayout — 옛 revision 기록을 놓을 때 그 배치만 은퇴시킨다, 28장
    // 32.15절 b4b-D5).
    usize hostLayout = ScriptHost::NoStructLayout;
};

// 엔진 이벤트 필드로 노출한 Sparks 클래스 이벤트 하나다(Docs/Design/ScriptRuntime/
// 13-EI3c-EI3d.ko.md 17.4절 — d2-D5). 연산표의 context·frameLayout·parameters가 이 기록을
// 가리키므로 주소가 바뀌지 않는다(클래스 기록이 UniquePtr로 쥔다 — 클래스 등록 해제까지 산다).
struct ScriptEventRecord {
    explicit ScriptEventRecord(Allocator& allocator) noexcept
        : parameters(allocator), parameterOps(allocator) {
    }

    ScriptClassRecord* owner = nullptr;
    // 주인 클래스 기록의 events 안 번호다(공유 등록 dispatch — 16장 20.3절 g2-D3).
    uint32 index = 0;
    // Sparks 기반 사슬의 노출 이벤트 중 위치다(기반 먼저 — instance 이벤트 블록의 번호).
    uint32 chainIndex = 0;
    // 모듈 이벤트 번호(BytecodeModule::events — d2d가 EMIT을 잇는다)다.
    uint32 moduleEvent = sparks::NoBytecodeIndex;
    Guid id{};
    // 이벤트 이름과 매개변수 이름(모듈 문자열 — 모듈은 등록보다 오래 산다)이다.
    StringView name;
    // VM 정규 key(17.6절 d2d): 경로는 선언 모듈 경로(모듈 문자열 — PostNative 항목이 빌린다,
    // runtime의 모듈 표는 runtime 끝까지 지우지 않는다: reload가 모듈을 내리게 되면 이 글자도
    // runtime 저장소로 옮긴다), 이름은 `선언클래스.이벤트`(runtime 수명 저장소 — 클래스 등록 해제
    // 뒤에도 빌린다).
    StringView keyPath;
    StringView keyName;
    Array<ParameterSchema> parameters;
    Array<RuntimeParameterOps> parameterOps;
    FrameLayout layout{};
};

// instance 하나의 이벤트 상태 블록이다(17.4절 — 머리 뒤에 사슬 노출 이벤트 수만큼의 FrameEvent, 첫
// 구독·바인딩에 만든다). 정의는 ScriptClassEvents.cpp다.
struct ScriptEventBlock;

// 소유 component 필드 하나다(Docs/Design/ScriptRuntime/08-EI2f9.ko.md f9-D1·D4 — 선언 subobject의
// 소유 필드 = Core 런타임 참조 칸).
struct ScriptOwnedComponent {
    Guid id{};       // FieldId = SubobjectGuid
    TypeId type{};   // component 클래스
    StringView name; // 필드 이름(모듈 문자열 — 원인 로그)
    // VM instance Ref 자리(기반 사슬 위치 — hook이 subobject handle을 둔다)와 캡처 초안 번호다.
    uint32 refLocation = 0;
    uint32 draft = sparks::NoBytecodeIndex;
    // 등록이 넣은 기본 뿌리다(f9-D2 — DefaultSceneRootId). 스크립트 선언이 아니라 VM 자리와 캡처
    // 초안이 없다(둘 다 NoBytecodeIndex).
    bool defaultRoot = false;
};

// 클래스 기록의 자기 메서드 하나다(가상 호출 대상 표 — 33.8.14): 메서드 이름(모듈 문자열)과 그
// 모듈의 함수 번호.
struct ScriptMethodEntry {
    StringView member;
    uint32 function = sparks::NoBytecodeIndex;
};

// 클래스 기록의 엔진 재정의 하나다(Docs/Design/ScriptRuntime/44-EI10d.ko.md 33.10절 d-D1): 재정의한
// 엔진 함수 ID(IR-D14면 interface 함수 ID), 그 Sparks 구현(모듈과 함수 번호), 변환 계획(그 항목을
// 낸 기록의 overridePlans가 쥔다 — 기반에서 물려받은 항목은 기반 기록의 것), 항목 종류다. Interface
// 항목(45장 33.11 e-D4)은 Sparks 클래스가 구현한 엔진 interface 함수다(function은 interface 함수
// ID, 계획은 interface 함수 frame — 생성 interface thunk가 부른다). 한 클래스 안에서 두 종류의
// function은 겹치지 않는다(S0329·verifier).
struct ScriptOverrideEntry {
    Guid function{};
    const sparks::VmLinkedModule* module = nullptr;
    uint32 body = sparks::NoBytecodeIndex;
    const ScriptOverridePlan* plan = nullptr;
    sparks::BytecodeClassNativeKind kind = sparks::BytecodeClassNativeKind::Override;
};

struct ScriptClassRecord {
    explicit ScriptClassRecord(Allocator& allocator) noexcept
        : name(allocator), toolName(allocator), methods(allocator), overrides(allocator),
          overridePlans(allocator), reportedNesting(allocator), reportedMissing(allocator),
          interfaces(allocator), interfaceSlots(allocator), fields(allocator), fieldOps(allocator),
          scriptFields(allocator), owned(allocator), subobjects(allocator), subobjectOps(allocator),
          events(allocator), chainEvents(allocator), eventOps(allocator), netFields(allocator),
          netGroups(allocator), initial(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          fieldEditors(allocator), editorOrder(allocator), editorButtons(allocator)
#endif
    {
    }

    ScriptRuntime* runtime = nullptr;
    // 등록을 함께 쓰는 공유 객체와 그 안의 공유 클래스 번호다(16장 20.3절 g2-D3 — 함수표가 대상
    // 객체의 Registry를 묶은 runtime의 같은 번호 기록을 찾는다).
    ScriptTypeShare* share = nullptr;
    uint32 shared = NoScriptSharedClass;
    const sparks::VmLinkedModule* module = nullptr;
    uint32 classIndex = sparks::NoBytecodeIndex;
    TypeId id{};
    TypeRegistrationToken token{};
    // 이 기록이 TypeRegistry 등록(token)을 쥐는지다(16장 20.3절 g2-D4 — 합류한 runtime의 기록은
    // 거짓: 등록은 등록 runtime 몫이다).
    bool registration = false;
    bool registered = false;
    // 캡처가 있으면 참(NeedsInit이면 거짓 — attach는 0 값, raw load는 Unsupported).
    bool captured = false;
    // 준비 모드로 등록되어 캡처·초안 대조가 적용 뒤로 미뤄졌으면 참이다(31장 32.60절 c5b4-D1 —
    // 그동안의 선언 component 기본값 레코드 요청은 기억하지 않는 Busy다).
    bool captureDeferred = false;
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
    // 자기 모듈의 `<Class>.<Method>` 함수 표(메서드 이름 순 — 가상 호출 대상, 33.8.14)와 그 표를
    // 만든 모듈이다. 처음 쓸 때 만들고, 본문 reload가 module을 바꾸면 다시 만든다.
    Array<ScriptMethodEntry> methods;
    const sparks::VmLinkedModule* methodsModule = nullptr;
    // 엔진 기반(사슬에서 가장 가까운 엔진 클래스)과 엔진 재정의 표(d-D1 — 기반 Sparks 기록의 항목
    // 뒤 자기 항목, 같은 함수면 자기 것), 자기 항목의 변환 계획이다.
    TypeId engineBase{};
    Array<ScriptOverrideEntry> overrides;
    Array<UniquePtr<ScriptOverridePlan>> overridePlans;
    // 동기 진입 깊이 상한(d-D6 2행 — Error)과 표에 없는 함수(6행 — Warning)를 이미 알린 재정의
    // 함수 ID다(기록·함수마다 한 번).
    Array<Guid> reportedNesting;
    Array<Guid> reportedMissing;
    // 타입 구현 표(45장 33.11 e-D5 — 기반 schema 표 + 자기 classInterfaces의 ScriptImplemented
    // 항목, 자기 항목이 있을 때만 쓴다)와 그 항목들의 slot(interface 사슬의 펼친 함수 ID)이다.
    Array<InterfaceImplSchema> interfaces;
    Array<Guid> interfaceSlots;
    Array<FieldSchema> fields;
    Array<RuntimeFieldOps> fieldOps;
    Array<UniquePtr<ScriptFieldRecord>> scriptFields;
    // 이 클래스가 선언한 소유 component 필드와 펼친 subobject 표(기반 표 + 자기 항목 — 자기 항목이
    // 있을 때만 쓴다, f9-D1)다.
    Array<ScriptOwnedComponent> owned;
    Array<SubobjectSchema> subobjects;
    Array<RuntimeSubobjectOps> subobjectOps;
    // 노출한 이벤트(17.4절): 자기 기록, 기반 Sparks 사슬 + 자기 기록(instance 블록 순서), 기반
    // 연산표 + 자기 연산표(자기 기록이 있을 때만 쓴다).
    Array<UniquePtr<ScriptEventRecord>> events;
    Array<const ScriptEventRecord*> chainEvents;
    Array<RuntimeEventOps> eventOps;
    // 자기 `@net` 필드의 복제 지정자(56장 7b-D6·D7 — ScriptRuntime::NetFields)와 그 그룹 이름의
    // 사본이다. 본문만 바뀐 reload는 기록을 두고 모듈을 바꾸므로 모듈 문자열을 가리키지 않는다.
    // 둘 다 자기 필드 수만큼 미리 잡아 이름의 주소가 바뀌지 않는다.
    Array<ScriptNetField> netFields;
    Array<String> netGroups;
    sparks::VmInitialValues initial;
#if ROCKS_WITH_EDITOR_DATA
    // 편집 블록(35장 32.109절 f3b2-D1·D3): 자기 `@edit` 값 필드의 블록(fields의 editor가 가리킨다 —
    // 자기 필드 수만큼 미리 잡는다), 그 선언 순서 ID(typeEditor.fieldOrder), 타입 블록이다.
    Array<FieldEditorMeta> fieldEditors;
    Array<Guid> editorOrder;
    // 자기 `@editorButton` 함수다(typeEditor.buttons — 이름은 모듈 문자열).
    Array<EditorButtonMeta> editorButtons;
    TypeEditorMeta typeEditor{};
#endif
};

// 클래스 등록·instance hook·객체 밖 함수표의 구현이다(ScriptRuntime의 friend — ScriptClasses.cpp).
struct ScriptClassOps;

// 클래스 이벤트 등록·host 이벤트 연산표·instance 이벤트 블록의 구현이다(ScriptRuntime의 friend —
// ScriptClassEvents.cpp, 17.4절).
struct ScriptEventOps;

// 클래스 entry의 이벤트를 엔진 이벤트 필드로 싣는다(17.4절): 노출 이벤트마다 record.events·
// chainEvents·eventOps를 채우고 schema 필드를 record.fields 끝에 붙인다(base는 Sparks 기반 기록 —
// 엔진 기반이면 null, baseEvents는 기반 연산표). 노출하지 않는 이벤트는 원인을 Info 로그로 남긴다.
// 실패: 발급 대기(id 0) 이벤트는 reason과 InvalidArgument, 할당 실패.
// Sparks 이벤트 `EMIT` 통지(ScriptHost sink — context는 ScriptRuntime)다(17.6절 d2d).
sparks::VmFaultKind EmitScriptEvent(void* context, sparks::VmHostCall& call, uint64 publisher,
                                    const sparks::VmEventKey& key) noexcept;

// 가상 호출 대상 고르기(ScriptHost virtual sink — context는 ScriptRuntime, 33.8.14): 수신자
// instance의 클래스 기록부터 Sparks 기반 쪽으로 member 메서드를 찾는다. instance가 없거나 사슬에
// 없으면 원인 Error 로그 뒤 계약 위반, 표 할당 실패는 call 실패(OutOfMemory)다.
sparks::VmFaultKind ResolveScriptVirtual(void* context, sparks::VmHostCall& call, uint64 receiver,
                                         StringView name, StringView member,
                                         sparks::VmVirtualTarget& target) noexcept;

// start부터 Sparks 기반 쪽으로 기록마다 자기 모듈의 `<Class>.<member>` 함수를 찾는다(가상 호출
// 대상 고르기와 같은 결과 — 33.8.14, 파생이 이긴다). 찾으면 그 기록이고 function이 그 모듈의 함수
// 번호, 사슬에 없으면 null이다. 할당하지 않는다(reload 확정 뒤 relink도 부른다 —
// ScriptVirtualCalls.cpp).
ScriptClassRecord* FindScriptMethod(ScriptClassRecord& start, StringView member,
                                    uint32& function) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 함수 이름 `<Class>.<Method>`의 메서드 이름이다.
StringView ScriptMethodName(StringView className, StringView function) noexcept;

// start부터 Sparks 기반 쪽으로 function을 버튼으로 선언한 클래스를 찾아 그 메서드 이름을 돌려준다
// (없으면 빈 글 — ScriptEditorBlocks.cpp).
StringView FindScriptButton(const ScriptClassRecord& start, const Guid& function) noexcept;

// bytecode의 클래스 classIndex가 선언한 `@editorButton` 함수를 out에 싣는다(범주는 필드와 같은
// 기본 범주). 실패: 발급 대기(id 0) 함수는 reason과 InvalidArgument, 할당 실패.
Result<void> MakeScriptEditorButtons(const sparks::BytecodeModule& bytecode, uint32 classIndex,
                                     StringView className, Array<EditorButtonMeta>& out,
                                     StringBuilderBase& reason) noexcept;
#endif

// classNatives의 Interface 항목마다(45장 33.11 e-D4) 구현 함수를 정하고(body가 NoIndex면 Sparks
// 기반 사슬에서 member — FindScriptMethod) host 계획(ScriptHost::PlanInterface)으로 대조해
// record.overrides에 kind Interface로 싣는다(같은 함수면 물려받은 항목을 덮는다). 실패는 reason과
// 그 오류(어긋남·기반 메서드 없음 InvalidArgument, 변환 없음 Unsupported, 할당 실패)로 클래스 등록
// 거부다 (ScriptClassInterfaces.cpp).
Result<void> BuildInterfaceItems(ScriptRuntime& runtime, TypeRegistry& types,
                                 ScriptClassRecord& record, const sparks::BytecodeModule& bytecode,
                                 const sparks::BytecodeClass& entry, StringView className,
                                 StringBuilderBase& reason) noexcept;

// 클래스 타입의 구현 표(45장 33.11 e-D5)를 record.interfaces에 만든다: baseInterfaces(기반 schema
// 표) 뒤 entry의 classInterfaces마다 {interface, 0, 펼친 함수 ID, ScriptImplemented}. 자기 목록이
// 없으면 표는 비고 schema는 기반 표를 그대로 쓴다. 목록의 interface가 선언한 함수마다
// record.overrides에 Interface 항목이 있어야 한다(BuildInterfaceItems 뒤에 부른다). 실패: 등록되지
// 않은 interface NotFound, 구현 없는 함수 InvalidArgument(reason에 원인), 할당 실패.
Result<void> BuildInterfaceTable(TypeRegistry& types, ScriptClassRecord& record,
                                 const sparks::BytecodeModule& bytecode,
                                 const sparks::BytecodeClass& entry,
                                 Span<const InterfaceImplSchema> baseInterfaces,
                                 StringView className, StringBuilderBase& reason) noexcept;

Result<void> BuildScriptEvents(ScriptClassRecord& record, const sparks::BytecodeModule& bytecode,
                               const sparks::BytecodeClass& entry,
                               Span<const RuntimeEventOps> baseEvents,
                               StringBuilderBase& reason) noexcept;

// R2 reload의 instance 이벤트 블록 이전이다(29장 32.11절 b3-D4 — ScriptClassEvents.cpp).
// MakeScriptEventBlock: record(새 revision) 사슬 이벤트의 빈 블록을 만든다(할당 실패).
// ScriptEventBlockBusy: 블록이 발행 중인지다.
// MoveScriptEventBlock: from(old 사슬)의 이벤트 상태를 to(fresh 사슬)의 같은 FieldId 이벤트로
// 옮긴다. 배치가 달라 옮길 수 없거나 fresh에 없는 이벤트의 바인딩은 Warning 뒤 버린다. 끝나면
// from을 놓는다(from은 발행 중이 아니어야 한다).
// FreeScriptEventBlock: 쓰지 않은 블록을 놓는다.
Result<ScriptEventBlock*> MakeScriptEventBlock(ScriptRuntime& runtime,
                                               const ScriptClassRecord& record) noexcept;
bool ScriptEventBlockBusy(const ScriptEventBlock* block) noexcept;
void MoveScriptEventBlock(ScriptEventBlock* from, const ScriptClassRecord& old,
                          ScriptEventBlock* to, const ScriptClassRecord& fresh) noexcept;
void FreeScriptEventBlock(ScriptEventBlock* block) noexcept;

// VM이 바꾼 스크립트 필드(record 사슬의 FieldId field)의 값을 엔진 필드가 담을 수 없으면(Color의
// float 범위 밖 성분 — 12절 EI2f8a) 필드 이름과 함께 원인 경고를 남긴다. 엔진 load(저장·경로
// 읽기)가 실패하기 전에 원인을 알린다(FlushFieldWrites가 부른다).
void WarnUnstorableScriptField(ScriptRuntime& runtime, uint64 handle,
                               const ScriptClassRecord& record, const Guid& field) noexcept;

// 공유 객체의 모듈 항목이다(16장 20.3절 g2-D4·D5): 같은 경로·같은 hash의 모듈을 넣은 runtime 수와
// 등록 runtime, 그리고 등록 runtime이 먼저 떠난 뒤 공유 객체가 쥐는 등록 기록(함수표 context —
// 마지막 제공 runtime이 그 token으로 푼다)이다.
struct ScriptSharedModule {
    explicit ScriptSharedModule(Allocator& allocator) noexcept
        : path(allocator), signature(allocator), classes(allocator), structs(allocator),
          enums(allocator) {
    }

    // 공유 객체가 쥔 고아 기록(등록 runtime이 먼저 떠나 넘긴 등록)이 있는지다.
    bool HasOrphans() const noexcept {
        return !classes.IsEmpty() || !structs.IsEmpty() || !enums.IsEmpty();
    }

    String path;
    // 등록 서명(RegistrationSignature — 28장 32.4절 a-D3: 같으면 본문만 다른 runtime도
    // 합류한다)이다.
    Array<uint8> signature;
    uint32 providers = 0;
    Array<UniquePtr<ScriptClassRecord>> classes;
    Array<UniquePtr<ScriptStructRecord>> structs;
    Array<UniquePtr<ScriptEnumRecord>> enums;
};

// struct 기록의 자기 상자 멤버 lease를 놓고 다시 얻는다(ScriptClassOps의 것 — 해제 경로가 쓴다).
void ReleaseScriptStructSelfLeases(ScriptStructRecord& record) noexcept;
void AcquireScriptStructSelfLeases(TypeRegistry& types, ScriptStructRecord& record) noexcept;

// module의 등록 서명을 out에 쓴다(28장 32.4절 a-D2·a-D3): interface hash, 클래스마다 TypeId·hook
// 모양·`$init` 본문 hash, 선언 struct·enum마다 TypeId·종류·기본값 함수 본문 hash. 두 모듈의 서명이
// 같으면 TypeSchema·캡처·이벤트 기록이 같다(R1 — 본문만 다르다). 실패는 할당 실패다.
Result<void> RegistrationSignature(const sparks::BytecodeModule& module,
                                   Array<uint8>& out) noexcept;

// TypeRegistry 등록을 쥔 기록이다(29장 32.22절 b5-D4): 이 runtime(own)·다른 runtime의 기록이나
// 공유 객체의 고아 기록(orphanModule — 그 모듈 항목)이다. token·registration은 그 기록의 칸이고
// record는 기록 주소다(UniquePtr로 따로 할당돼 목록을 옮겨도 그대로다).
struct ScriptRegistrationHolder {
    TypeRegistrationToken* token = nullptr;
    bool* registration = nullptr;
    ScriptSharedModule* orphanModule = nullptr;
    const void* record = nullptr;
    bool own = false;
};

// 등록 보유 기록을 찾는 타입 종류다.
enum class ScriptHolderKind : uint8 {
    Class,
    Struct,
    Enum
};

// 공유 등록 R2 요청의 runtime 사슬이다(32.22절 b5-D3 — ScriptTypeShare::ReloadModules가 만든다).
// runtime i는 modules의 starts[i]부터 starts[i + 1] 앞까지를 받고 보고를 reports[i]에 쓴다. 각
// runtime의 VM 적용 진행 문이 다음 runtime의 reload를 부른다(가장 안쪽이 먼저 확정한다). 모듈의
// lead는 그 모듈을 넣은 첫 runtime이다(그 runtime만 TypeRegistry를 바꾼다).
struct ScriptReloadChain {
    explicit ScriptReloadChain(Allocator& allocator) noexcept
        : modules(allocator), starts(allocator), reports(allocator), revised(allocator),
          regenerations(allocator) {
    }

    // lead가 새 revision을 등록한 타입과 그 옛 revision이다(합류 runtime의 옛 기록 회수 번호).
    struct Revised {
        TypeId id{};
        uint32 previous = 0;
    };

    // id의 옛 revision이다(lead가 바꾸지 않았으면 거짓 — 계약 위반).
    bool PreviousOf(TypeId id, uint32& previous) const noexcept {
        for (const Revised& entry : revised) {
            if (entry.id == id) {
                previous = entry.previous;
                return true;
            }
        }

        return false;
    }

    Span<ScriptRuntime* const> runtimes;
    Array<const sparks::BytecodeModule*> modules;
    Array<usize> starts;
    Array<ScriptReloadReport> reports;
    sparks::VmReloadExecutions executions{};
    StringBuilderBase* reason = nullptr;
    Array<Revised> revised;
    // runtime마다의 R3 재생성 작업이다(32.44절 c4c-D2 — 사슬이 끝난 뒤 ScriptTypeShare가 끝내거나
    // 되살린다).
    Array<UniquePtr<ScriptRegeneration>> regenerations;
};

// 사슬 안의 runtime 자리다(VM 적용 진행 문의 context — ScriptRuntime::ProceedReload).
struct ScriptReloadStep {
    ScriptReloadChain* chain = nullptr;
    usize index = 0;
};

// R2 reload가 준비한 클래스 하나다(29장 32.7절 b-D4 — 클래스 등록의 준비 모드가 만든다). schema·
// ops는 record의 배열을 가리킨다(record는 따로 할당돼 옮겨도 주소가 그대로다).
struct ScriptStagedClass {
    UniquePtr<ScriptClassRecord> record;
    // 바꿀 지금 기록(새 클래스면 null)과 그 revision의 lease(되돌리기의 옛 schema·ops)다.
    // 합류(32.22절 b5-D3)는 lease를 쥐지 않는다(지금 revision이 이미 lead의 새 것이다).
    ScriptClassRecord* previous = nullptr;
    TypeLease previousLease;
    TypeSchema schema;
    RuntimeTypeOps ops;
    // 적용이 받은 token과 TypeRegistry에 등록했는지다.
    TypeRegistrationToken token{};
    bool registered = false;
    // lead가 TypeRegistry를 바꾸는 모듈의 클래스인지와 바꿀 등록의 보유 기록이다(b5-D4 — lead의
    // 바뀐 클래스만).
    bool joined = false;
    ScriptRegistrationHolder holder;
};

struct ScriptRevisionStage {
    explicit ScriptRevisionStage(Allocator& allocator) noexcept : classes(allocator) {
    }

    // linked(묶음 새 revision) 모듈이 합류인지다(32.22절 b5-D3 — 사슬 밖이면 거짓).
    bool Joins(const sparks::VmLinkedModule* linked) const noexcept {
        for (usize at = 0; at < linkedFor.Size() && at < joins.Size(); ++at) {
            if (linkedFor[at] == linked) {
                return joins[at] != 0;
            }
        }

        return false;
    }

    // 준비한 클래스 중 id의 것이다(없으면 null — 파생이 기반의 새 schema를 쓴다).
    ScriptStagedClass* Find(TypeId id) noexcept {
        for (ScriptStagedClass& staged : classes) {
            if (staged.record->id == id) {
                return &staged;
            }
        }

        return nullptr;
    }

    Array<ScriptStagedClass> classes;
    Span<sparks::VmLinkedModule* const> linkedFor;
    Span<const uint8> joins;
    // 아직 적용하지 않은 VM reload 쌍이다: 준비하는 클래스의 필드 위치는 다른 모듈 기반을 새
    // revision에서 찾는다(34장 32.92절 EI6e4b 발견 — 옛 기반 배치로 계산하면 기반이 커진 파생의
    // 엔진 필드 위치가 어긋난다).
    Span<const sparks::VmReloadModule> pending;
};

// R2 reload가 준비한 Sparks enum·struct 새 기록 하나다(29장 32.15절 b4b-D3). slot은 바꿀 지금 기록
// 번호(enums_·structs_ — 새 선언은 NoSlot), module은 새 선언을 넣을 모듈 번호다. previousLease는
// 되돌리기(RevertRevision)가 쓰는 지금 revision lease(새 선언은 비었다), superseded는 새 배치 앞에
// 대체한 옛 host 배치 번호(struct — 없으면 NoStructLayout)다.
struct ScriptStagedValue {
    static constexpr usize NoSlot = NumericLimits<usize>::Max();

    usize slot = NoSlot;
    usize module = 0;
    UniquePtr<ScriptEnumRecord> enumRecord;
    UniquePtr<ScriptStructRecord> structRecord;
    TypeLease previousLease;
    usize superseded = ScriptHost::NoStructLayout;
    TypeRegistrationToken token{};
    // 합류(32.22절 b5-D3 — lead가 등록한 지금 revision을 쓴다)인지와 바꿀 등록의 보유 기록이다
    // (b5-D4 — lead의 바뀐 선언만).
    bool joined = false;
    ScriptRegistrationHolder holder;
};

// R2 reload의 값 타입 준비 문맥이다(32.15절 b4b-D3): 바뀐·새 선언의 TypeId(targets — 쓰는 struct
// 고정점 포함), 등록 순 새 기록(values), 없어진 선언(removed — 지금 기록 번호와 enum인지)이다.
// runtime이 준비 동안 가리키고 등록 본문이 revision 모드로 돈다(module은 지금 준비하는 모듈 번호).
struct ScriptValueRevision {
    explicit ScriptValueRevision(Allocator& allocator) noexcept
        : targets(allocator), values(allocator), removed(allocator) {
    }

    bool Has(TypeId id) const noexcept {
        for (const TypeId target : targets) {
            if (target == id) {
                return true;
            }
        }

        return false;
    }

    // 없어진 선언이다. 합류 모듈의 것(joined)은 lead가 해제하고, lead의 것은 해제할 등록의 보유
    // 기록(holder)을 쥔다(32.22절 b5-D4).
    struct Removed {
        usize slot = 0;
        bool isEnum = false;
        bool joined = false;
        ScriptRegistrationHolder holder;
    };

    // 모듈 번호 module이 합류인지다(32.22절 b5-D3 — 사슬 밖이면 joins가 비었다).
    bool Joins(usize module) const noexcept {
        return module < joins.Size() && joins[module] != 0;
    }

    // 모듈 번호 module을 지우는지다(32.26절 b6-D3 — 선언 enum·struct를 모두 지운다).
    bool Drops(usize module) const noexcept {
        return module < dropped.Size() && dropped[module] != 0;
    }

    Array<TypeId> targets;
    Array<ScriptStagedValue> values;
    Array<Removed> removed;
    Span<const uint8> joins;
    Span<const uint8> dropped;
    ScriptReloadChain* chain = nullptr;
    usize module = 0;
};

// 모듈이 선언한 Sparks enum·struct 하나의 선언 서명(TypeId·종류·기본값 본문 hash·멤버 — 이름·
// bank·slot·위치·타입 표기·ID·대상·attribute bit·`@edit` 범위 항목)을 out 끝에 더한다(32.13절
// b4-D3·35장 32.109절 f3b2-D4 — ScriptReload.cpp).
Result<void> AppendDeclaredTypeSignature(Array<uint8>& out, const sparks::BytecodeModule& module,
                                         const sparks::BytecodeType& type) noexcept;

// owner 다음 field 번호 오름차순인 필드 표(`@edit` 범위·복제 필드 — verifier가 순서를 지킨다)에서
// 항목을 이분 탐색으로 찾는다. 없으면 null이다.
template <typename Entry>
const Entry* FindScriptFieldEntry(const Array<Entry>& table, sparks::BytecodeEditOwner owner,
                                  uint32 field) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const Entry& entry = table[middle];
        if (static_cast<uint8>(entry.owner) < static_cast<uint8>(owner) ||
            (entry.owner == owner && entry.field < field)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < table.Size() && table[low].owner == owner && table[low].field == field
               ? &table[low]
               : nullptr;
}

// 복제 필드 항목 하나를 엔진 지정자로 바꾼다(56장 7b-D6). value·element는 등록한 필드 형식이고
// order는 채우지 않는다. group은 module의 글을 가리키므로 module보다 오래 쥘 쪽이 사본으로 바꾼다.
// 값이 형식과 맞지 않으면 false다(verifier가 지키는 계약의 위반 — 부르는 쪽이 원인과
// InvalidArgument).
bool MakeScriptNetMeta(const sparks::BytecodeModule& module, const sparks::BytecodeNetField& net,
                       const ValueType& value, const ValueType& element,
                       FieldNetMeta& out) noexcept;

// 두 모듈의 복제 필드 항목이 같은 지정자인지다(56장 7b-D8 — 둘 다 null이면 같다).
bool SameScriptNetField(const sparks::BytecodeModule& leftModule,
                        const sparks::BytecodeNetField* left,
                        const sparks::BytecodeModule& rightModule,
                        const sparks::BytecodeNetField* right) noexcept;

// module의 `@edit` 범위 표에서 (owner, field 번호) 항목을 찾는다(35장 32.107절 f3b-D1 — 정렬된
// 표의 이분 탐색). 범위 없는 필드면 null이다(ScriptEditorBlocks.cpp).
const sparks::BytecodeEditRange* FindScriptEditRange(const sparks::BytecodeModule& module,
                                                     sparks::BytecodeEditOwner owner,
                                                     uint32 field) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// `@edit` 값 필드 하나의 편집 블록을 out에 채운다(35장 32.109절 f3b2-D2): Edit·Any·"Default"와
// 범위(kind는 필드 값 종류 — 정수는 Int·UInt, 실수는 Float, Float32는 float로 반올림). 범위가 값
// 종류와 맞지 않으면 false다(verifier가 지키는 계약의 위반 — 부르는 쪽이 원인과 InvalidArgument).
bool MakeScriptFieldEditor(const sparks::BytecodeModule& module, sparks::BytecodeEditOwner owner,
                           uint32 field, ValueKind kind, FieldEditorMeta& out) noexcept;
#endif

// 두 필드 편집 블록이 같은지다(35장 32.109절 f3b2-D4 — 같은 포인터, 둘 다 null, 또는 Sparks가
// 채우는 칸 exposure·scope·flags·category·help·min·max가 같다).
bool SameScriptFieldEditor(const FieldEditorMeta* left, const FieldEditorMeta* right) noexcept;

// runtime.valueRevision_이 가리키는 동안 linked 모듈의 바뀐·새 Sparks enum·struct를 revision 모드로
// 등록해 그 준비 목록에 더한다(32.15절 b4b-D3). 실패: 등록 거부·기본값 실패(reason), 지금 기록이
// 있는 struct를 더는 등록하지 못함(Unsupported), 할당 실패. 넣은 준비는 호출자가 되돌린다.
Result<void> StageScriptValueTypes(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                                   StringBuilderBase& reason) noexcept;

// linked 모듈 classIndex 클래스의 새 기록·TypeSchema·RuntimeTypeOps를 stage에 더한다(등록 본문의
// 준비 모드 — TypeRegistry 등록·초기값 캡처·소유 component 초안 대조를 하지 않는다, 기반이 stage에
// 있으면 그 schema를 쓴다). 지금 기록이 있으면 그 공유 번호를, 없으면(새 클래스) 공유 번호를 새로
// 잡는다(놓기는 DiscardStagedClass). 실패: 등록과 같은 거부(reason), 할당 실패.
Result<void> StageScriptClass(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                              uint32 classIndex, ScriptRevisionStage& stage,
                              StringBuilderBase& reason) noexcept;

// 준비한 새 클래스의 공유 번호를 놓는다(지금 기록을 바꾸는 준비는 할 일이 없다).
void DiscardStagedClass(ScriptRuntime& runtime, ScriptStagedClass& staged) noexcept;

// reload 확정 뒤 모든 클래스 기록의 엔진 재정의 표를 지금 모듈로 다시 잇는다(44장 33.10절 d-D10):
// 자기 항목은 기록 모듈의 Override 항목 body로, 물려받은 항목은 기반 기록의 지금 항목으로 바꾼다.
// 표의 함수 집합은 그대로다(집합·서술자가 바뀌면 등록 서명이 달라 새 기록이다). 할당 없음.
void RelinkScriptOverrides(ScriptRuntime& runtime) noexcept;

// reload 적용 뒤 다시 캡처한 record 초기값의 component 초안을 자기 소유 component 필드에 대조한다
// (32.31절 c1-D2 — 등록의 대조와 같다). 실패: 캡처하지 못한 소유 component(Unsupported)·초안
// 불일치는 reason과 그 오류다 — 대조하지 못한 필드는 spawn이 원인 로그 뒤 거부한다.
Result<void> MatchScriptComponentDrafts(ScriptRuntime& runtime, ScriptClassRecord& record,
                                        StringBuilderBase& reason) noexcept;

// 모듈 클래스의 등록 순서(같은 모듈 기반·소유 component 대상이 먼저)다.
Result<void> ScriptClassOrder(const sparks::BytecodeModule& bytecode, Array<uint32>& order,
                              StringBuilderBase& reason) noexcept;

// 정규 key 이름(`owner.member`)을 runtime key 저장소에서 찾거나 더한다(같은 글자는 하나 — 17.6절,
// 18절 e2-D2). 등록 때만 부른다(선형 탐색). 실패는 할당 실패다.
Result<StringView> InternScriptKeyName(ScriptRuntime& runtime, StringView owner,
                                       StringView member) noexcept;

} // namespace detail

} // namespace rocks
