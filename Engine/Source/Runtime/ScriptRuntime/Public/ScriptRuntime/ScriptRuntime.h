#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <ScriptRuntime/ScriptHost.h>
#include <SparksVm/VmSession.h>

namespace rocks {

namespace detail {
struct ScriptClassRecord;
struct ScriptEnumRecord;
struct ScriptStructRecord;
struct ScriptClassOps;
} // namespace detail

// Sparks 실행의 한 묶음이다(Docs/Design/ScriptRuntime/README.ko.md SR-D2·4절 EI2b·10절 EI2d2): host
// (ScriptHost), 링크한 모듈들, VM session, 등록한 Sparks 클래스 타입을 가진다. ObjectRegistry
// 하나에 묶이고 Registry 소유 스레드에서만 쓴다. 편집기 World와 Tryout World는 이 묶음을 공유하지
// 않는다.
//
// 종료 순서(SR-D2 — 계약): (1) 스크립트 클래스 객체를 모두 파괴·회수한다(`registry.Shutdown` 포함 —
// release hook이 session Detach를 부른다), (2) 이 묶음이 등록한 스크립트 타입을 해제한다
// (UnregisterClasses — 함수표 context가 이 묶음을 가리킨다), (3) 이 묶음을 소멸한다, (4) Registry를
// 소멸한다. 소멸할 때 붙은 instance나 등록이 남아 있으면 계약 위반이라 Fatal이다(엔진 객체의 attach
// 표지·타입 함수표가 해제된 문맥을 가리킨다). 새 Registry가 같은 slot·generation을 다시 쓰므로, 옛
// Registry의 Ref가 session에 남은 채 다른 Registry에 쓰지 않는다.
//
// 사용 예:
//   ScriptRuntime runtime(allocator, registry, registry.OwnerAccess());
//   StringBuilder<256> reason(allocator);
//   auto linked = runtime.AddModule(bytecode, reason);   // bytecode는 runtime보다 오래 산다
//   auto registered = runtime.RegisterClasses(*linked.Value(), reason);
//   auto object = registry.NewObject<Object>(access, classTypeId);   // attach가 instance를 붙인다
//   ...
//   runtime.FlushFieldWrites();                          // VM 진입이 끝난 뒤(VM 실행 밖)
//   (void)registry.Shutdown(access);
//   (void)runtime.UnregisterClasses();
class ROCKS_SCRIPTRUNTIME_API ScriptRuntime final {
public:
    ScriptRuntime(Allocator& allocator, ObjectRegistry& registry,
                  const ObjectAccessContext& access) noexcept;
    // 붙은 instance나 등록한 클래스가 남아 있으면 Fatal(종료 순서 위반)이고, 아니면 session을 닫고
    // 모듈을 놓는다.
    ~ScriptRuntime() noexcept;

    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    ScriptHost& Host() noexcept {
        return host_;
    }

    sparks::VmSession& Session() noexcept {
        return session_;
    }

    // module(이 runtime보다 오래 산다)을 이 host로 링크하고, 그 모듈의 다른 모듈 참조를 그 모듈과
    // 지금까지 더한 모듈 안에서 풀고(앞선 모듈의 import는 바꾸지 않는다 — 나중 모듈을 import하는
    // 앞선 모듈은 지원하지 않는다), session 모듈 목록에 더한다. 결과는 링크한 모듈이다(runtime 수명
    // 동안 유효). 실패: 링크·풀기 거부는 그 오류와 reason(영어 한 줄), 같은 경로의 모듈
    // InvalidArgument, 할당 실패 OutOfMemory — 실패하면 아무것도 더하지 않는다.
    Result<const sparks::VmLinkedModule*> AddModule(const sparks::BytecodeModule& module,
                                                    StringBuilderBase& reason) noexcept;

    // linked(AddModule 결과)가 선언한 Sparks enum(12절 EI2f8e2)·struct(EI2f8e3d — 멤버 의존 순,
    // 기본 이미지는 기본값 함수를 VM으로 불러 만든다)를 먼저, 그 뒤 클래스를 기반 먼저 런타임
    // 타입으로 등록한다(10절 — TypeSchema·함수표 합성, 스크립트 필드는 객체 밖 필드, 초기값 캡처,
    // 끝에 탐침 객체로 레코드 대조 — SR-D13). 다른 모듈 Sparks 기반·struct·enum은 이 runtime이 먼저
    // 등록했어야 한다. 발급 대기이거나 아직 엔진 대응이 없는 멤버를 담은 struct는 건너뛴다(그것을
    // 쓰는 필드가 그 사유로 거부된다 — VM 안에서만 쓰는 struct는 막지 않는다). 모두 성공하거나 이
    // 호출이 등록한 것을 되돌린다. VM 실행 중(host 콜백 안)이나 호출자가 실행 문맥의 반환 값을 쥔
    // 동안 부르지 않는다(기본값 함수 호출이 공유 실행 문맥을 쓴다 — 재진입은 InvalidArgument).
    // 실패(reason에 타입과 사유): TypeId·기반 TypeId 발급 대기 InvalidArgument, 기반·객체 필드
    // 대상이 없음·미등록 Sparks enum·struct NotFound(건너뛴 struct는 그 사유와 오류), 기반이
    // 클래스가 아님 TypeMismatch, 지원하지 않는 필드 형식·component 생성 필드·C++ 추상 기반
    // Unsupported(EI2f), struct 멤버 타입 표기 없음·값 순환·기본값 함수 없음·실행 실패
    // InvalidArgument, struct TYPE 배치와 멤버 형식 불일치·기본값 모양 불일치 TypeMismatch(멤버
    // 이름 사유), 등록 거부는 그 오류(AlreadyExists 등), 레코드 대조 불일치 InvalidArgument(필드
    // 원인 로그), 할당 실패 OutOfMemory.
    Result<void> RegisterClasses(const sparks::VmLinkedModule& linked,
                                 StringBuilderBase& reason) noexcept;

    // 등록한 클래스를 파생 먼저 해제하고 캡처를 놓은 뒤, Sparks struct·enum을 그 순서로 등록 역순
    // 해제한다(종료 순서 (2)). 객체가 남은 타입·다른 쪽이 lease·의존으로 쥔 struct·enum은
    // TypeRegistry가 Busy를 돌려주고 그것과 아직 남은 것을 그대로 둔다(원인 로그 — 쥔 쪽을 푼 뒤
    // 다시 부르면 이어서 해제한다).
    Result<void> UnregisterClasses() noexcept;

    // 등록한 클래스 수다.
    usize ClassCount() const noexcept {
        return classes_.Size();
    }

    // handle 객체의 `$init`을 돌린다(SR-D10 — NeedsInit 클래스의 새 spawn에서만, EI3가 OnConstruct
    // 앞에서 부른다). 로드한 객체에는 부르지 않는다(값은 attach 뒤 decode가 채운다). 캡처한
    // 클래스는 할 일이 없다(Returned·0 steps). 결과는 초기화 실행 결과다(fault면 그 결과 —
    // instance는 남는다). 스크립트 instance가 없는 handle은 InvalidArgument다.
    Result<sparks::VmCallResult> Initialize(ObjectHandle handle) noexcept;

    // VM이 바꾼 스크립트 필드를 알린다(SR-D7): 통지 묶음 안에서 바뀐 객체마다 변경 표지
    // (MarkExternalWrite)와 바뀐 필드의 NotifyIfTarget을 낸다. 그 사이 파괴 요청·회수된 객체는
    // 건너뛴다. VM 실행 밖에서만 부른다(구독자가 VM을 다시 부를 수 있다 — VM 진입을 감싸는 host가
    // 진입이 끝날 때마다 부른다).
    void FlushFieldWrites() noexcept;

private:
    friend struct detail::ScriptClassOps;

    // 붙은 instance의 host 상태다(VM Ref 값으로 찾는다): 클래스 기록, 바뀐 필드(attach 때 그 클래스
    // 사슬의 필드 수만큼 잡는다 — hook은 할당하지 않는다), 대기열에 있는지.
    struct InstanceState {
        explicit InstanceState(Allocator& allocator) noexcept : dirty(allocator) {
        }

        detail::ScriptClassRecord* record = nullptr;
        Array<Guid> dirty;
        bool queued = false;
    };

    static void OnScriptFieldWritten(void* context, uint64 handle, Guid fieldId) noexcept;
    // 레코드 대조(SR-D13 — 11절): handle의 스크립트 필드가 레코드와 다른지(필드 원인 로그)와,
    // 등록 끝의 탐침 객체 대조(다르면 reason과 InvalidArgument).
    Result<bool> DiffersFromDefaults(const detail::ScriptClassRecord& record,
                                     ObjectHandle handle) noexcept;
    Result<void> ProbeDefaults(const detail::ScriptClassRecord& record,
                               StringBuilderBase& reason) noexcept;
    // 이 호출이 등록한 first번째부터의 클래스를 되돌린다(RegisterClasses 실패).
    void RollbackClasses(usize first) noexcept;
    // first 뒤에 등록한 Sparks enum을 역순으로 해제한다(12절 EI2f8e2).
    void RollbackEnums(usize first) noexcept;
    // first 뒤에 등록한 Sparks struct를 역순으로 해제하고 host 배치를 은퇴시킨다(12절 EI2f8e3d).
    void RollbackStructs(usize first) noexcept;

    Allocator* allocator_;
    ScriptHost host_;
    Array<UniquePtr<sparks::VmLinkedModule>> modules_;
    Array<UniquePtr<detail::ScriptClassRecord>> classes_;
    // 모듈이 선언한 Sparks enum의 런타임 등록이다(12절 EI2f8e2 — 등록 순, 해제는 클래스 뒤 역순).
    Array<UniquePtr<detail::ScriptEnumRecord>> enums_;
    // 모듈이 선언한 Sparks struct의 런타임 등록이다(12절 EI2f8e3d — 멤버 struct가 먼저, 해제는
    // 클래스 뒤·enum 앞 역순).
    Array<UniquePtr<detail::ScriptStructRecord>> structs_;
    HashMap<uint64, InstanceState> instances_;
    // 바뀐 필드가 있는 instance(VM Ref 값 — attach가 자리를 잡는다).
    Array<uint64> dirty_;
    // 마지막 멤버라 먼저 소멸한다(모듈·host보다 먼저 — instance가 모듈을 가리킨다).
    sparks::VmSession session_;
};

} // namespace rocks
