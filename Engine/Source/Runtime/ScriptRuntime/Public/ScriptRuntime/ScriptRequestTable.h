#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <ScriptRuntime/ScriptHost.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ScriptRuntime;

// Sparks가 쥐는 요청 handle(`LoadRequest<T>`)의 칸 표다(언어 7.3절). 시스템 bridge 하나가 하나를
// 가지고, 자기 일(파일 읽기, 셀 준비 …)이 끝나면 칸을 끝낸다. 표는 handle의 생존·한 번만 꺼내기·
// 진행률과 기다리는 실행 깨우기를 맡는다. bridge는 칸 번호를 자기 배열의 번호로 쓰면 된다.
//
// 사용 예:
//   ScriptRequestTable requests(ScriptHostValueKind::SaveRequest, allocator);
//   (void)requests.Install(runtime, &OnReleased, this);        // bridge install에서
//   auto index = requests.Acquire();                           // 언어 함수 안에서
//   call.Refs()[0] = requests.ValueOf(index.Value());
//   ...
//   requests.FinishEmpty(index.Value());                       // 일이 끝나면
//
// 수명: runtime이 닫힐 때(ScriptRuntimeListener::closed) Close를 부르고, runtime보다 오래 산다.
// 스레드: 게임 스레드 전용이다.
class ROCKS_SCRIPTRUNTIME_API ScriptRequestTable final {
public:
    // 칸을 놓기 바로 앞에 부른다(스크립트가 handle을 놓았거나 표를 닫는다). 칸의 일을 거두고 자기
    // 배열의 값을 비운다. 표를 다시 부르지 않는다.
    using Released = void (*)(void* owner, uint32 index) noexcept;

    ScriptRequestTable(ScriptHostValueKind kind, Allocator& allocator) noexcept;
    ScriptRequestTable(const ScriptRequestTable&) = delete;
    ScriptRequestTable& operator=(const ScriptRequestTable&) = delete;

    // host 값 종류를 runtime에 등록한다. 모듈을 더하기 전에 부른다. 오류는
    // ScriptRuntime::RegisterHostValueKind와 같다.
    Result<void> Install(ScriptRuntime& runtime, Released released, void* owner) noexcept;

    // 새 칸이다. 오류는 할당 실패뿐이다. 칸 번호는 놓은 뒤 다시 쓰인다.
    Result<uint32> Acquire() noexcept;
    // 칸의 handle 값(VM Ref)이다.
    uint64 ValueOf(uint32 index) const noexcept;
    // 늦게 끝나는 콜백이 칸 대신 쥐는 값이다. 칸이 놓이면 다른 값이 된다.
    uint64 KeyOf(uint32 index) const noexcept;
    // key의 칸이 아직 그대로면 칸 번호를 쓰고 참이다.
    bool Find(uint64 key, uint32& index) const noexcept;

    // 칸을 끝내고 기다리는 실행을 깨운다. VM 실행 중에도 된다. outcome의 buffer 참조 하나는 표가
    // 가져가 칸을 놓을 때 푼다.
    void Finish(uint32 index, const sparks::VmLoadOutcome& outcome) noexcept;
    // 값이 없는 성공이다(`LoadRequest<void>`).
    void FinishEmpty(uint32 index) noexcept;
    void FinishFailed(uint32 index, sparks::VmScriptError error) noexcept;
    // `Progress`가 줄 0–1이다. 끝난 칸은 늘 1이다.
    void SetProgress(uint32 index, double progress) noexcept;

    bool IsDone(uint32 index) const noexcept {
        return slots_[index].done;
    }

    // 끝난 칸의 결과다. 쓰지 않거나 끝나지 않은 칸이면 null이다.
    const sparks::VmLoadOutcome* OutcomeOf(uint32 index) const noexcept;

    void Release(uint32 index) noexcept;
    // 칸을 모두 놓고 runtime을 잊는다.
    void Close() noexcept;

    // 칸 번호의 상한이다(쓰는 칸과 빈 칸).
    usize SlotCount() const noexcept {
        return slots_.Size();
    }

    // 쓰는 칸 수다(끝났지만 아직 놓이지 않은 요청 포함).
    usize UsedCount() const noexcept {
        return used_;
    }

private:
    struct Slot {
        // 끝난 결과다. buffer는 참조 하나를 쥔다.
        sparks::VmLoadOutcome outcome;
        double progress = 0.0;
        uint32 generation = 1;
        bool used = false;
        bool done = false;
        bool taken = false;
    };

    // ScriptHostValueQuery·ScriptHostValueOps다.
    static bool IsLive(void* context, uint64 key) noexcept;
    static void ReleaseValue(void* context, uint64 key) noexcept;
    static sparks::VmHost::LoadState Watch(void* context, uint64 key, bool take,
                                           sparks::VmLoadOutcome& out) noexcept;
    static bool Progress(void* context, uint64 key, double& out) noexcept;

    ScriptRuntime* runtime_ = nullptr;
    Released released_ = nullptr;
    void* owner_ = nullptr;
    Array<Slot> slots_;
    Array<uint32> free_;
    usize used_ = 0;
    ScriptHostValueKind kind_;
};

} // namespace rocks
