#pragma once

#include <Config/CVarDefinition.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/VmHost.h>

// script session의 내장 CVar 지원이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25절 d-D3·25.6절
// d3-D4·D5): 리터럴 공급자 `CVarRef`(`CVar("x")`), host 언어 함수 `CVarRef.Value`·`CVars.Find`,
// 언어 이벤트 `CVars.Changed`, host 값 종류 CVar를 runtime에 넣는다. 모듈의 `@cvar` 필드(25.9절
// d4-D3·D4)는 링크 전에 설정 문맥에 등록하고 service 필드를 World 범위 값의 거울로 쓴다. 설정
// struct 읽기 `Settings.Get<T>()`(25.12절 d5-D2–D5)도 여기 있다. 설정 문맥·범위는 session의
// SettingsWorld가 정한다. session이 소유하고 session보다 먼저 없어진다. 공개 API가 아니다.
namespace rocks {

class ScriptRuntime;
class ScriptSession;
class World;

namespace detail {

class ScriptCVarSupport {
public:
    ScriptCVarSupport(ScriptSession& session, Allocator& allocator) noexcept;
    ScriptCVarSupport(const ScriptCVarSupport&) = delete;
    ScriptCVarSupport& operator=(const ScriptCVarSupport&) = delete;
    ~ScriptCVarSupport();

    // BindWorld가 새 runtime에 모듈 등록 전에 부른다. 등록 실패는 그 오류다(원인은 runtime 로그).
    Result<void> Install(ScriptRuntime& runtime) noexcept;

    // world 설정 문맥의 Sync를 관찰한다(d3-D4 — 기준 snapshot은 지금 것). 설정 문맥이 없는 World는
    // 관찰할 것이 없다(성공). 실패는 할당 실패뿐이다. 앞 관찰은 먼저 푼다.
    Result<void> Watch(World& world) noexcept;
    // 관찰을 푼다(관찰하지 않으면 아무 일도 없다). 거울 대상 service 목록도 비운다(그 World의
    // service다).
    void Unwatch() noexcept;

    // module의 `@cvar` 필드(형식 19 cvars)를 SettingsWorld의 설정 문맥에 등록한다(d4-D3 — session이
    // 링크 전에 부른다). 같은 이름·같은 종류가 이미 있으면 그 번호를 쓴다. 오류(reason에 원인):
    // 설정 문맥 없음 WrongContext, 필드·클래스 manifest ID 없음 InvalidArgument, 등록 거부는 그
    // 오류(다른 종류 TypeMismatch 등), 할당 실패. 실패해도 앞서 등록한 변수는 남는다(Config에
    // 해제가 없다).
    Result<void> RegisterModule(const sparks::BytecodeModule& module,
                                StringBuilderBase& reason) noexcept;
    // 링크하지 못한 module의 거울 항목을 뺀다.
    void DropModule(const sparks::BytecodeModule& module) noexcept;
    // travel로 다시 묶는 World의 설정 문맥에 지금 runtime의 `@cvar` 변수를 다시 등록하고, 링크한
    // `Settings.Get<T>`의 T가 그 문맥에 있는지 본다(같은 문맥이면 번호 그대로 — d5-D5). 오류는
    // RegisterModule과 같고, 없는 설정 struct는 NotFound다.
    Result<void> Reregister(StringBuilderBase& reason) noexcept;
    // service 객체(type)의 `@cvar` 필드에 지금 World 범위 값을 쓰고 Sync 거울 대상에 넣는다(d4-D4 —
    // service를 만든 뒤 Awake 전). 쓰기 실패는 Error 로그(필드는 앞 값). 오류: 대상 목록 할당 실패.
    Result<void> MirrorService(ObjectHandle service, TypeId type) noexcept;

    ScriptSession& Session() const noexcept {
        return *session_;
    }

    // 이름의 변수 번호와 링크 때 칸 종류다(CVar 리터럴 — settings는 이 session의 LinkSettings).
    // 합류 session은 답을 빌려 준 session의 기록에서 찾고, 아니면 settings에 묻고 기록한다. 오류:
    // 모르는 이름 NotFound, 할당 실패.
    Result<cvar::Index> LinkVariable(const config::ConfigContext& settings, StringView name,
                                     ValueKind& kind) noexcept;

    // 링크 때 푼 변수의 칸 종류다(없으면 Opaque).
    ValueKind LinkedKind(const config::ConfigContext& settings, cvar::Index index) const noexcept;

    // 살아 있는 `CVars.Changed` 묶음 수다(구독 instance마다 하나 — 시험·진단).
    usize ChangedBindingCount() const noexcept {
        return bindings_.Size();
    }

private:
    // 구독 instance 하나의 묶음이다(같은 instance의 handler 수를 센다).
    struct Binding {
        uint64 subscriber = 0;
        uint32 count = 0;
        sparks::VmEventKey key;
    };

    static Result<void> Connect(void* context, uint64 value, uint64 publisher, uint64 subscriber,
                                const sparks::VmEventKey& key) noexcept;
    static void Disconnect(void* context, uint64 value, uint64 publisher,
                           uint64 subscriber) noexcept;
    // `Settings.Get<T>()`의 묶기·호출이다(d5-D3·D4 — 값은 settingsTypes_ 번호).
    static Result<uint64> BindSettingsGet(void* context, StringView name, StringView descriptor,
                                          TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallSettingsGet(void* context, uint64 value,
                                               sparks::VmHostCall& call) noexcept;
    // `@cvar` 필드 하나의 거울이다(모듈 cvars 항목 — 모듈은 session 목록이 쥔다).
    struct FieldMirror {
        const sparks::BytecodeModule* module = nullptr;
        uint32 entry = 0; // module->cvars 번호
        cvar::Index index;
        TypeId owner{}; // 필드를 선언한 클래스
        Guid field{};
    };

    // 거울 대상 service 하나다.
    struct MirroredService {
        ObjectHandle object;
        TypeId type{};
    };

    // `Settings.Get<T>`가 묶은 설정 struct 하나다(name은 표시 타입 이름 — 원인 문구).
    struct SettingsType {
        explicit SettingsType(Allocator& allocator) noexcept : name(allocator) {
        }

        TypeId type{};
        String name;
    };

    // 링크한 CVar 리터럴 하나다(이름은 소스의 글자 그대로).
    struct LinkedVariable {
        explicit LinkedVariable(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        cvar::Index index;
        ValueKind kind = ValueKind::Opaque;
    };

    // 답을 빌려 준 session의 CVar 지원이다(ScriptSession::UseLinkAnswers). 그 session에 runtime이
    // 없거나 설정 문맥이 다르면 null이다.
    const ScriptCVarSupport* LinkAnswers() const noexcept;

    usize FindBinding(uint64 subscriber) const noexcept;
    void OnSynced(const config::SyncChanges& changes) noexcept;
    // settings에 module의 cvars 항목 entry를 등록하고 번호를 out에 둔다(이미 있으면 그 번호).
    Result<void> RegisterEntry(config::ConfigContext& settings,
                               const sparks::BytecodeModule& module, uint32 entry, cvar::Index& out,
                               StringBuilderBase& reason) noexcept;
    // service의 거울 필드에 snapshot의 World 범위 값을 쓴다(바뀐 필드만 — Changed가 값이 바뀐
    // 필드에만 간다). 객체에 닿지 못하면 false다(원인 로그).
    bool WriteMirrors(const MirroredService& service,
                      const config::ConfigSnapshot& snapshot) noexcept;

    ScriptSession* session_;
    Allocator* allocator_;
    Array<Binding> bindings_;
    // 지금 runtime에 링크한 `@cvar` 필드와 거울 대상 service다.
    Array<FieldMirror> mirrors_;
    Array<MirroredService> services_;
    // 지금 runtime이 `Settings.Get<T>`로 묶은 설정 struct다(같은 TypeId는 한 번).
    Array<SettingsType> settingsTypes_;
    // 지금 runtime이 푼 CVar 리터럴이다(합류 session이 LinkAnswers로 읽는다).
    Array<LinkedVariable> variables_;
    // 관찰하는 설정 문맥·World 범위·기준 snapshot이다(관찰하지 않으면 null).
    config::ConfigContext* watched_ = nullptr;
    cvar::CVarScopeId scope_{};
    DelegateHandle synced_;
    SharedPtr<const config::ConfigSnapshot> baseline_;
};

} // namespace detail

} // namespace rocks
