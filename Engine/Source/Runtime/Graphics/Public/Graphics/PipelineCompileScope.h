#pragma once

#include <Base/Types.h>
#include <Platform/Sync.h>

namespace rocks::graphics {

// 장치 잠금을 쥔 채 파이프라인을 만들던 backend가 드라이버 컴파일 동안만 잠금을 놓는 범위
// 객체다(Docs/Design/PipelinePrewarm 5.1절). 드라이버가 셰이더를 기계어로 바꾸는 동안 다른
// 스레드의 그리기 기록과 자원 만들기가 기다리지 않게 한다.
//
// 만들 때 진행 수를 올리고 잠금을 놓으며, 사라질 때 잠금을 다시 쥐고 진행 수를 내린다. 진행 수는
// 늘 잠금 안에서 바뀌므로 원자값이 아니다. 장치 소멸자가 0인지 본다.
//
// 범위 안에서 지킬 것:
// - 장치의 테이블, LastError, 회수 목록을 읽거나 쓰지 않는다. 드라이버의 결과는 지역 변수에 담고
//   범위를 나온 뒤에 실패 문구를 적는다.
// - 쓰는 것은 모두 부르는 쪽이 붙잡고 있어야 한다. 셰이더는 DeviceShaderTable::Share로, 네이티브
//   객체는 참조 계수나 record의 값으로 잡는다.
// 범위를 나온 뒤에는 앞서 테이블에서 찾은 포인터와 "없더라"는 판단을 다시 확인한다.
//
// 사용 예:
//   platform::LockGuard lock(gate_);
//   const SharedPtr<const DeviceShaderCode> code = shaders_.Share(desc.computeShader);
//   HRESULT created = S_OK;
//   {
//       PipelineCompileScope compiling(gate_, pipelineCompiles_);
//       created = device_->CreateComputePipelineState(&state, IID_PPV_ARGS(record.state.Out()));
//   }
//   if (FAILED(created)) { return FailWith<PipelineHandle>("...", created); }
class PipelineCompileScope {
public:
    PipelineCompileScope(platform::Mutex& gate, uint32& running) noexcept
        : running_(running), unlocked_(gate) {
    }

    PipelineCompileScope(const PipelineCompileScope&) = delete;
    PipelineCompileScope& operator=(const PipelineCompileScope&) = delete;

private:
    // 잠금을 다시 쥔 뒤에 내려야 하므로 unlocked_보다 먼저 선언한다(나중에 사라진다).
    class Running {
    public:
        explicit Running(uint32& count) noexcept : count_(count) {
            ++count_;
        }

        ~Running() noexcept {
            --count_;
        }

        Running(const Running&) = delete;
        Running& operator=(const Running&) = delete;

    private:
        uint32& count_;
    };

    Running running_;
    platform::UnlockGuard<platform::Mutex> unlocked_;
};

} // namespace rocks::graphics
