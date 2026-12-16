#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Correlation.h>
#include <SparksVm/VmSession.h>

// runtime 하나의 script 채널 기록기다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.6절 g3-D2~D5).
// runtime이 채널이 처음 켜진 프레임에 만들고 VM 관찰(VmTraceSink)로 둔다. VM 실행 스레드(그
// runtime의 진입 스레드)에서만 쓴다.
namespace rocks::detail {

// 채널 script가 켜져 있는지다(relaxed load 한 번).
bool ScriptTraceEnabled() noexcept;

class ScriptTraceRecorder final {
public:
    explicit ScriptTraceRecorder(Allocator& allocator) noexcept;
    ~ScriptTraceRecorder() noexcept;

    ScriptTraceRecorder(const ScriptTraceRecorder&) = delete;
    ScriptTraceRecorder& operator=(const ScriptTraceRecorder&) = delete;

    // VM에 둘 관찰이다(이 기록기를 가리킨다).
    sparks::VmTraceSink Sink() noexcept;

    // 카운터를 갱신한다(채널이 켜진 프레임 경계마다). instance·정지 실행 수는 process 안 모든
    // runtime의 합이다.
    void UpdateCounters(const sparks::VmSession& session) noexcept;

    // 관찰을 떼었을 때 이 runtime이 더한 수준 값(instance·정지 실행)을 합에서 뺀다.
    void Retire() noexcept;

    uint32 RuntimeId() const noexcept {
        return runtime_;
    }

    // 놓는 링크 모듈의 표 항목 찾기를 지운다(28장 32.4절 a-D5 — 같은 주소에 새 모듈이 오면 새
    // 항목을 만든다, 옛 항목의 기록 번호는 이미 쓴 정의 그대로 남는다).
    void ForgetModule(const sparks::VmLinkedModule& module) noexcept {
        static_cast<void>(moduleIndex_.Erase(static_cast<uint64>(reinterpret_cast<uptr>(&module))));
    }

private:
    // 함수 번호 표 칸이다(Unassigned면 아직 번호 없음, 0이면 상한을 넘어 이름 없음).
    struct FunctionEntry {
        static constexpr uint32 Unassigned = NumericLimits<uint32>::Max();

        uint32 id = Unassigned;
        uint64 serial = 0; // 정의를 쓴 trace 세션 serial(0이면 아직)
    };

    struct ModuleEntry {
        explicit ModuleEntry(Allocator& allocator) noexcept : functions(allocator) {
        }

        const sparks::VmLinkedModule* module = nullptr;
        Array<FunctionEntry> functions;
    };

    static void OnBegin(void* context, uint64 instance, const sparks::VmLinkedModule& module,
                        uint32 function) noexcept;
    static void OnEnd(void* context, const sparks::VmCallResult* result) noexcept;
    static void OnFault(void* context, uint64 instance, const sparks::VmFault& fault) noexcept;
    static void OnSkip(void* context, uint64 instance, sparks::VmTraceSkip reason,
                       const sparks::VmLinkedModule* module, uint32 function) noexcept;

    // (모듈, 함수)의 기록 번호다(처음이면 번호를 주고, 이 trace 세션에 정의를 아직 안 썼으면
    // 쓴다). 이름 없음(상한 초과·할당 실패)은 0이다.
    uint32 FunctionId(const sparks::VmLinkedModule* module, uint32 function) noexcept;
    ModuleEntry* FindModule(const sparks::VmLinkedModule& module) noexcept;
    void WriteDefinition(const sparks::VmLinkedModule& module, uint32 function,
                         FunctionEntry& entry) noexcept;

    Allocator* allocator_;
    uint32 runtime_;
    uint32 nextFunction_ = 1;
    // 모듈 포인터 값 → modules_ 번호다. reload가 놓는 옛 revision은 ForgetModule이 지운다(28장
    // 32.4절 a-D5 — 20.6절 g3-D7).
    HashMap<uint64, uint32> moduleIndex_;
    Array<ModuleEntry> modules_;
    CorrelationPushState pushed_ = CorrelationPushState::None;
    int64 reportedInstances_ = 0;
    int64 reportedSuspended_ = 0;
    bool allocationWarned_ = false;
};

} // namespace rocks::detail
