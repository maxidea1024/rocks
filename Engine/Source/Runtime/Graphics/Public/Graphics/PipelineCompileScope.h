#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineCompileState.h>
#include <Platform/Sync.h>

namespace rocks::graphics {

// 장치 잠금을 쥔 채 파이프라인을 만들던 backend가 드라이버 컴파일 동안만 잠금을 놓는 범위
// 객체다(Docs/Design/PipelinePrewarm 5.1절). 드라이버가 셰이더를 기계어로 바꾸는 동안 다른
// 스레드의 그리기 기록과 자원 만들기가 기다리지 않게 한다.
//
// 만들 때 진행 수를 올리고 잠금을 놓으며, 사라질 때 잠금을 다시 쥐고 진행 수를 내린다. 진행 수는
// 늘 잠금 안에서 바뀌므로 원자값이 아니다. 장치 소멸자가 0인지 본다. 문맥이 걸린
// 호출(PipelineCompileCall)이면 잠금을 놓은 직후 begin을, 다시 쥐기 직전에 end를 부른다.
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
//   PipelineCompileCall call(compiles_, desc.compile, allocator_);
//   const SharedPtr<const DeviceShaderCode> code = shaders_.Share(desc.computeShader);
//   HRESULT created = S_OK;
//   {
//       PipelineCompileScope compiling(gate_, compiles_);
//       created = device_->CreateComputePipelineState(&state, IID_PPV_ARGS(record.state.Out()));
//   }
//   if (FAILED(created)) { return FailWith<PipelineHandle>("...", created); }
class PipelineCompileScope {
public:
    PipelineCompileScope(platform::Mutex& gate, PipelineCompileState& state) noexcept
        : running_(state), unlocked_(gate), driver_(running_.Context()) {
    }

    PipelineCompileScope(const PipelineCompileScope&) = delete;
    PipelineCompileScope& operator=(const PipelineCompileScope&) = delete;

private:
    // 잠금 안에서 하는 일이다. 잠금을 다시 쥔 뒤에 사라지도록 unlocked_보다 먼저 선언한다.
    class Running {
    public:
        explicit Running(PipelineCompileState& state) noexcept : state_(state), call_(state.call) {
            ++state_.running;
            // 잠금을 놓은 동안 다른 스레드의 문구가 이 호출에 적히지 않게 한다.
            state_.call = nullptr;
        }

        ~Running() noexcept {
            --state_.running;
            state_.call = call_;
        }

        Running(const Running&) = delete;
        Running& operator=(const Running&) = delete;

        PipelineCompileContext* Context() const noexcept {
            return call_ != nullptr ? call_->context_ : nullptr;
        }

    private:
        PipelineCompileState& state_;
        PipelineCompileCall* call_;
    };

    // 잠금 밖에서 부르는 문맥의 함수다.
    class Driver {
    public:
        explicit Driver(PipelineCompileContext* context) noexcept : context_(context) {
            if (context_ != nullptr && context_->begin != nullptr) {
                context_->begin(context_->user);
            }
        }

        ~Driver() noexcept {
            if (context_ != nullptr && context_->end != nullptr) {
                context_->end(context_->user);
            }
        }

        Driver(const Driver&) = delete;
        Driver& operator=(const Driver&) = delete;

    private:
        PipelineCompileContext* context_;
    };

    Running running_;
    platform::UnlockGuard<platform::Mutex> unlocked_;
    Driver driver_;
};

} // namespace rocks::graphics
