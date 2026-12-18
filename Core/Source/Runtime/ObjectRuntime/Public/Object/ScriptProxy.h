#pragma once

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Optional.h>
#include <Meta/GeneratedType.h>
#include <Object/RuntimeTypeOps.h>

// Sparks 재정의 대리 클래스(ScriptProxy<X> — Meta/GeneratedType.h에 선언)가 쓰는 dispatch
// 진입점이다 (Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md 33.3절 e10-D9·33.6절 a-D6, UE 생성
// thunk의 ProcessEvent 대응). 생성 코드만 쓴다. 손으로 쓰는 C++은 재정의 가능 함수를 보통 가상
// 호출로 부른다.
//
// 사용 예(생성 대리 — 본문 있는 F):
//   const ScriptOverrideCheck check = detail::ScriptOverrides(*this, FId);
//   if (check == ScriptOverrideCheck::OffThread) {
//       detail::ReportOffThreadOverride("game::Door", "Open", rocksOffThread_Open);
//   }
//   if (check != ScriptOverrideCheck::Overridden) {
//       return Door::Open(p0);
//   }
//   auto called = GeneratedType<Door>::RocksScriptCall_Open(*this, p0);
//   if (!called.called) {
//       return Door::Open(p0);   // 33.4절 표 — 본문 있는 F는 reason을 쓰지 않는다(순수
//   }                            // 가상의 Result만 reason을 돌려준다)
//   return Move(*called.value);
namespace rocks {

class Object;

// 대리의 첫 판정이다(e10-D9). OffThread는 Registry 소유 스레드가 아니어서 타입 정보를 읽지 않았다는
// 뜻이고(재정의 여부를 모른다), NotReady는 객체가 공개 전·회수 중(물리 소멸 포함)·파괴 뒤라
// 스크립트 instance가 없을 수 있다는 뜻이다. Registry 밖 객체(기본값 레코드·직접 construct)는
// NotOverridden 이다. 생성자 안 가상 호출은 동적 타입이 아직 대리가 아니라 대리에 닿지 않는다.
enum class ScriptOverrideCheck : uint8 {
    NotOverridden,
    Overridden,
    OffThread,
    NotReady
};

// 소유 클래스의 생성 호출 helper(GeneratedType<X>::RocksScriptCall_F)의 결과다(a-D3). called면
// 스크립트 구현이 돌았고 value가 결과다(ReturnsResult 함수면 그 Result — 스크립트의 정상 실패
// 포함). 아니면 reason이 원인이다(33.4절 표 — 인자 복사 실패 OutOfMemory 포함).
template <class R>
struct ScriptCallOutcome {
    bool called = false;
    ErrorCode reason = ErrorCode::None;
    Optional<R> value;
};

template <>
struct ScriptCallOutcome<void> {
    bool called = false;
    ErrorCode reason = ErrorCode::None;
};

// object의 실제 타입이 functionId(재정의 가능 함수의 ID)를 Sparks로 재정의했는지 묻는다
// (Docs/Design/ScriptRuntime/46-ScriptObjects.ko.md 33.12절 so-D1 — 생성 대리의 첫 판정과 같다).
// 스크립트 노드처럼 "구현이 있을 때만 부르는" 엔진 코드가 부르기 직전에 쓴다. R2 reload가 재정의를
// 더하거나 지우면 다음 호출부터 결과가 바뀌므로 결과를 캐시하지 않는다.
//
// 결과: Overridden이면 재정의가 있다. NotOverridden은 재정의 없음과 Registry 밖 객체(기본값 레코드·
// 직접 construct)다. OffThread는 Registry 소유 스레드가 아니어서 읽지 않았다는 뜻이고, NotReady는
// 객체가 공개 전·회수 중·파괴 뒤라 스크립트 instance가 없을 수 있다는 뜻이다. 잠금을 잡지 않고
// 할당하지 않는다.
//
// 사용 예:
//   if (QueryScriptOverride(task, ReceiveExecuteId) == ScriptOverrideCheck::Overridden) {
//       task.ReceiveExecute(owner);
//   }
ROCKS_OBJECTRUNTIME_API ScriptOverrideCheck QueryScriptOverride(const Object& object,
                                                                const Guid& functionId) noexcept;

namespace detail {

// object의 실제 타입이 functionId를 스크립트로 구현했는지다. 소유 스레드가 아니면 슬롯을 읽지 않고
// OffThread다(reload의 타입 revision 교체와 경쟁하지 않는다). 슬롯이 Alive·DestroyRequested가
// 아니거나(공개 전 Reserved, Retired, 회수 중 Reclaiming) 그 객체가 아니면 NotReady다. 잠금을 잡지
// 않는다(소유 스레드의 슬롯 상태).
ROCKS_OBJECTRUNTIME_API ScriptOverrideCheck ScriptOverrides(const Object& object,
                                                            const Guid& functionId) noexcept;

// object의 실제 타입 host에 functionId의 스크립트 구현을 frame(그 함수의 FD7 호출 frame)으로 부르게
// 한다(RuntimeExternalInstanceOps::invoke). ScriptOverrides와 같은 판정을 다시 하고, 다른 스레드는
// WrongThread, 준비되지 않은 객체는 NotReady, 재정의 없음·Registry 없음은 WrongContext를 reason으로
// 돌려준다(called 거짓).
ROCKS_OBJECTRUNTIME_API ExternalInvokeOutcome InvokeScript(const Object& object,
                                                           const Guid& functionId,
                                                           void* frame) noexcept;

// object의 실제 타입 구현 표에 interfaceType의 Sparks 구현 항목(InterfaceImplFlags::
// ScriptImplemented)이 있는지다(ScriptRuntime 45장 e-D2 — 생성 interface thunk가 ObjectCast가
// null일 때 host로 넘길지 정한다). 소유 스레드가 아니거나 슬롯이 준비되지
// 않았으면(ScriptOverrides의 OffThread·NotReady) 거짓이다. C++ 구현 항목·구현하지 않은 interface도
// 거짓이다.
ROCKS_OBJECTRUNTIME_API bool ScriptImplementsInterface(const Object& object,
                                                       TypeId interfaceType) noexcept;

// 다른 스레드에서 Sparks 객체의 재정의 가능 함수를 부른 계약 위반을 대리 함수마다 한 번 Error로
// 남긴다(33.4절 첫 행). reported는 대리 함수의 정적 표지(0으로 시작)다 — 처음 부른 스레드만 남긴다.
ROCKS_OBJECTRUNTIME_API void ReportOffThreadOverride(const char* type, const char* function,
                                                     uint32& reported) noexcept;

// object가 속한 Registry의 객체 allocator다(호출 frame의 값 칸 — Object::ValueAllocator와 같다).
// Registry가 없으면(생성자 안) null이다.
ROCKS_OBJECTRUNTIME_API Allocator* ObjectValueAllocator(const Object& object) noexcept;

} // namespace detail

} // namespace rocks
