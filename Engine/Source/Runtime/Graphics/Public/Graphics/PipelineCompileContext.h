#pragma once

#include <Base/Types.h>

namespace rocks::graphics {

// 파이프라인을 만드는 호출 하나에 딸린 것이다(Docs/Design/PipelinePrewarm 5.1·5.3절). 부르는 쪽이
// PipelineDesc::compile, ComputePipelineDesc::compile에 걸어 두 가지를 얻는다. 셰이더를 만드는
// ShaderCodeDesc::compile에도 걸 수 있고, 그때는 실패 문구만 얻는다.
// - 드라이버가 컴파일하는 동안만 할 일: 장치가 잠금을 놓은 직후 begin을, 다시 쥐기 직전에 end를
//   부른다. 미리 만드는 작업 스레드는 이 사이에만 우선순위를 내린다. 잠금을 쥔 채 낮은 우선순위로
//   밀려나면 렌더 lane이 함께 멈추기 때문이다. 한 번 만드는 동안 여러 번 부를 수도 있고(root
//   signature와 파이프라인), 드라이버까지 가지 않거나 backend가 잠금을 놓지
//   않으면(DeviceInfo::pipelineCompile이 Blocking) 부르지 않는다.
// - 이 호출만의 실패 문구: 실패하면 error에 영어 문구를 적고 Device::LastError는 건드리지 않는다.
//   LastError는 장치에 하나이고 잠금 없이 읽으므로, 다른 스레드의 실패가 거기에 적히면 렌더 lane이
//   엉뚱한 문구나 바뀌는 중인 문구를 읽는다.
//
// 걸지 않으면(null) 실패 문구는 전처럼 LastError에 적힌다. begin과 end는 둘 다 null이거나 둘 다
// 있어야 한다. 장치 잠금 밖에서 불리지만, 그 안에서 장치를 부르지 않는다.
//
// 사용 예:
//   graphics::PipelineCompileContext context;
//   context.begin = [](void*) noexcept { LowerPriority(); };
//   context.end = [](void*) noexcept { RestorePriority(); };
//   desc.compile = &context;
//   auto made = device.CreatePipeline(desc);
//   if (!made) { Log::Error(LogX, "{Reason}", StringView(context.error)); }
struct PipelineCompileContext {
    // 문구 칸의 byte 수(NUL 포함)다. 넘으면 글자 경계에서 자른다.
    static constexpr usize ErrorBytes = 512;

    void (*begin)(void* user) noexcept = nullptr;
    void (*end)(void* user) noexcept = nullptr;
    void* user = nullptr;
    char error[ErrorBytes] = {};
};

} // namespace rocks::graphics
