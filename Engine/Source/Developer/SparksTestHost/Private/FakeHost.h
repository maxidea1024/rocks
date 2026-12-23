#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <SparksCompiler/Compilation.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmHost.h>
#include <SparksVm/VmSession.h>

// SparksTestHost의 가짜 엔진 host다(Docs/Design/SparksVm.ko.md 6.3절, LC5d1). Compilation의
// binding schema로 native 함수·필드·문맥·리터럴을 묶고, 객체는 번호(`#1`…)·타입 이름·generation·
// 필드 값 표로 흉내 낸다. native 호출은 일반 동작(객체 결과는 새 객체, 그 밖은 0 값)과 기록을
// 남긴다. 상태는 `.run` 사례 하나에 하나다.

namespace rocks::sparks::conformance::detail {

// 묶음 하나(VmHostBinding::id = 번호)다.
struct FakeBinding {
    explicit FakeBinding(Allocator& allocator) noexcept
        : name(allocator), descriptor(allocator), resultType(allocator), arguments(allocator) {
    }

    BytecodeRefKind kind = BytecodeRefKind::NativeFunction;
    String name;                // 표시 이름(타입 인자 제외)
    String descriptor;          // 피연산자 서술자(native·필드)
    String resultType;          // 객체 결과·필드·문맥·리터럴의 타입 이름(새 객체를 만들 때)
    bool createsObject = false; // 결과·필드가 객체면 새 객체를 만든다(non-null 필드는 처음 읽을 때)
    bool optional = false;      // 결과·필드가 `T?`
    bool destroys = false;      // `RequestDestroy` — 수신자를 죽인다
    uint8 bank = 0;
    uint8 slots = 0;
    uint64 literal = 0; // 리터럴 값(이름 표 번호 + 1)
    String arguments;   // `Loc` 리터럴의 이름 지정 인자 표(`이름=bank 글자 쓰임;…`)
    // Type·VirtualFunction·StructField(LC5d2): schema 타입(엔진) — 없으면 Sparks 타입이다.
    const BindingSchema* schema = nullptr;
    const SchemaType* schemaType = nullptr;
    uint16 structSlots[BytecodeBankCount] = {};
    uint16 offset = 0;
};

// 객체 필드 값 하나다.
struct FakeFieldValue {
    uint64 binding = 0;
    uint64 slots[32] = {};
    VmBuffer* buffer = nullptr;
};

struct FakeObject {
    String type;
    uint32 generation = 1;
    bool alive = true;
    bool held = false; // 멈추지 않은 유지 자원(held 타입 native 결과·로드 요청 — G1 장부)
    Array<FakeFieldValue> fields;
};

// 가짜 Text 값 하나다(ScriptRuntime 23.2절 b-D5 — host 값은 표 번호 + 1). 해제 hook이 live를 끈다.
struct FakeText {
    String text;
    bool live = true;
};

class FakeHost final : public VmHost {
public:
    FakeHost(Allocator& allocator, const Compilation& compilation) noexcept;

    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override;
    VmFaultKind ResolveVirtual(VmHostCall& call, uint64 receiver,
                               VmVirtualTarget& target) noexcept override;
    bool IsA(uint64 handle, uint64 type) noexcept override;
    bool AppendName(uint64 value, StringBuilderBase& out) noexcept override;
    bool AppendEnumName(uint64 type, uint64 value, StringBuilderBase& out) noexcept override;

    // 가상 호출의 Sparks 대상을 찾을 링크된 모듈들이다(`.run` 실행기가 링크 뒤 둔다 — 실행 단위 순,
    // SparksReload 6절 LC7c2a). modules는 바꾸면 다시 부르고 그동안 살아 있어야 한다.
    void SetModules(Span<const VmLinkedModule* const> modules) noexcept {
        modules_ = modules;
    }

    // `World.Spawn()`이 만들 Sparks 클래스다(`.run` `spawns` 지시 — Docs/Design/ScriptRuntime/
    // 25-EI4-Plan.ko.md 29.18절 b-D5). 두면 Spawn이 spawn 범위를 열고 새 객체에 instance를
    // 붙여 `$init`·Awake·Enable을 중첩으로 돌린다(어느 단계든 fault면 떼고 null). session이
    // null이면 일반 native 결과(새 객체)다. session·module은 그동안 살아 있어야 한다.
    void SetSpawnClass(VmSession* session, const VmLinkedModule* module, uint32 classIndex,
                       StringView type) noexcept {
        spawnSession_ = session;
        spawnModule_ = module;
        spawnClass_ = classIndex;
        static_cast<void>(spawnType_.TryAssign(type));
    }
    bool IsAlive(uint64 handle) noexcept override;
    // 유지 자원을 멈춘다: `release #n` 기록, 그 객체는 죽은 것으로 둔다.
    void ReleaseHeld(uint64 handle) noexcept override;
    // 로드: 요청은 host 언어 함수 `Soft.Load<T>`(기록 `load a:b -> #n`)·`Assets.LoadAll<T>`(기록
    // `loadall [a:b, …] -> #n`)가 만든 `LoadRequest` 객체이고, 끝은 `.run` `load` 지시가 Complete로
    // 둔다. `LoadRequest.Progress`는 끝났으면 1, 아니면 0이다. `Saves`의 요청도 같다.
    LoadState WatchLoad(uint64 request, bool take, VmLoadOutcome& out) noexcept override;
    // 멈추지 않은 유지 자원 수다(SparksRuntime 4절 G1 — CloseSession 뒤 0이어야 한다).
    uint32 HeldLive() const noexcept;
    // held가 아니거나 없는·이미 멈춘 handle에 온 ReleaseHeld 수다(과다·이중 해제 — G1/G4 0).
    uint32 ReleaseAnomalies() const noexcept {
        return releaseAnomalies_;
    }
    // 요청을 끝낸다(결과를 기억한다 — 아직 기다리지 않은 요청도). outcome.buffer의 참조 하나를
    // 넘겨받는다(ReleaseAll이 놓는다 — 실패해도 넘겨받은 참조는 호출자가 놓지 않는다). 요청이
    // 아니면 false다(그때는 넘겨받지 않는다).
    bool CompleteLoad(uint64 request, const VmLoadOutcome& outcome) noexcept;
    VmFaultKind GetContext(VmHostCall& call) noexcept override;
    VmFaultKind GetField(VmHostCall& call, uint64 object) noexcept override;
    VmFaultKind SetField(VmHostCall& call, uint64 object) noexcept override;
    VmFaultKind CallNative(VmHostCall& call) noexcept override;
    VmFaultKind MakeLiteral(VmHostCall& call) noexcept override;

    // Text 버퍼의 host 값 해제 hook이다(context는 FakeHost — VmExecution::SetHostValueHooks).
    // 없는 값·이미 놓은 값은 ReleaseAnomalies에 센다.
    static void ReleaseTextValue(void* context, uint64 value) noexcept;
    // Text 버퍼의 host 값 같음 hook이다(글자가 같으면 같은 값 — ScriptRuntime의 IsIdentical 대신).
    static bool SameTextValue(void* context, uint64 left, uint64 right) noexcept;
    // 아직 놓지 않은 가짜 Text 수다(사례 끝에 0이어야 한다).
    uint32 LiveTexts() const noexcept;
    // 살아 있는 가짜 Text value의 글자다. 없으면 false.
    bool TextOf(uint64 value, StringView& out) const noexcept;

    // `.run`의 객체 인자 `#number`(타입 type)의 handle이다(없으면 만든다 — 번호는 처음 쓴 순서와
    // 무관하게 그 번호다). 실패(번호 0·할당)는 0.
    uint64 ObjectArgument(uint32 number, StringView type) noexcept;
    // handle 표기: `#n`, 죽은 handle은 `dead#n`, 0은 `none`.
    void FormatHandle(StringBuilderBase& out, uint64 handle) const noexcept;
    // 마지막 ClearTrace 뒤의 native 호출 기록이다(`<이름>(<인자>) -> <결과>`).
    Span<const String> Trace() const noexcept {
        return trace_.View();
    }

    void ClearTrace() noexcept {
        trace_.Clear();
    }

    // 필드에 보관한 버퍼 수다(실행 문맥 ledger에 살아 있는 것으로 남는다 — V12).
    uint64 HeldBuffers() const noexcept;
    // 보관한 버퍼를 모두 놓는다(사례 끝).
    void ReleaseAll(VmExecution& execution) noexcept;
    // 묶음 번호 id(Bind가 돌려준 것)의 묶음이다(`@test` headless host가 이름·bank를 본다).
    const FakeBinding& BindingAt(uint64 id) const noexcept {
        return bindings_[id];
    }

    // 할당 실패를 겪었는지다(실행기는 OutOfMemory로 돌려준다).
    bool RanOutOfMemory() const noexcept {
        return outOfMemory_;
    }

private:
    FakeObject* Find(uint64 handle) noexcept;
    // 타입 이름 type이 ancestor이거나 그 파생(Sparks 기반·구현 interface, schema base 사슬)인지다.
    bool Derives(StringView type, StringView ancestor) const noexcept;
    // 타입 이름 type의 기반 타입 이름이다(없으면 빈 글자 — 첫 기반만).
    StringView BaseOf(StringView type) const noexcept;
    uint64 NewObject(StringView type) noexcept;
    // 로드 요청 객체를 만들고 기록한다(`Soft.Load` — 할당 실패면 0).
    uint64 StartLoad(uint64 assetLo, uint64 assetHi) noexcept;
    // 여러 에셋 로드 요청을 만들고 기록한다(`Assets.LoadAll` — list는 `Array<Soft<T>>`, 할당
    // 실패면 0).
    uint64 StartLoadAll(const VmBuffer* list) noexcept;
    // `Saves` 함수다(SL 7.6절): `saves <함수>(<인자>) -> <결과>`로 기록한다. 요청은 `.run`의
    // `load`가 끝낸다. `New`는 가짜 객체를 만든다.
    VmFaultKind CallSaves(VmHostCall& call, StringView name) noexcept;
    // 요청 객체를 만들고 장부에 넣는다(할당 실패면 outOfMemory_).
    uint64 NewLoadRequest() noexcept;
    // `Loc` 리터럴(결과 Text)을 만든다: 원문의 `{이름}`을 인자 값으로 바꾼 가짜 Text다(plural 같은
    // 서식은 바꾸지 않는다 — 해석은 엔진 현지화의 몫, 가짜는 값 전달만 보인다).
    VmFaultKind MakeText(VmHostCall& call, const FakeBinding& binding) noexcept;
    // schema에서 type이 held 타입인지다(끝의 `?`는 뗀다).
    bool IsHeldType(StringView type) const noexcept;
    struct FakeLoad {
        uint64 request = 0;
        bool done = false;
        uint64 value = 0;
        VmBuffer* buffer = nullptr; // 버퍼 결과(참조 하나를 쥔다 — ReleaseAll)
        uint64 error = 0;
        VmLoadValue kind = VmLoadValue::Object;
        bool taken = false;    // 결과를 꺼낸 기다림이 있었다
        bool released = false; // ReleaseHeld로 관심을 반환했다
    };
    // `World.Spawn()`의 spawn 범위 생성이다(SetSpawnClass — 결과 handle은 call.Refs()[0], fault면
    // 0).
    VmFaultKind Spawn(VmHostCall& call) noexcept;
    uint64 HandleOf(uint32 index) const noexcept;
    FakeFieldValue* FieldOf(FakeObject& object, uint64 binding, VmExecution& execution) noexcept;
    void Record(StringView text) noexcept;

    Allocator* allocator_;
    Array<FakeLoad> loads_{*allocator_};
    uint32 releaseAnomalies_ = 0;
    const Compilation& compilation_;
    Array<FakeBinding> bindings_;
    Array<FakeObject> objects_; // 번호 n은 n − 1번
    Array<String> names_;       // 리터럴 이름 표
    Array<FakeText> texts_;     // 가짜 Text(host 값 n은 n − 1번)
    Array<String> trace_;
    bool outOfMemory_ = false;
    Span<const VmLinkedModule* const> modules_;
    VmSession* spawnSession_ = nullptr;
    const VmLinkedModule* spawnModule_ = nullptr;
    uint32 spawnClass_ = NoBytecodeIndex;
    String spawnType_{*allocator_};
};

} // namespace rocks::sparks::conformance::detail
