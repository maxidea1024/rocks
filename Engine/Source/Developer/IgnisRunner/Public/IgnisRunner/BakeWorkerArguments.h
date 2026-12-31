#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Backend/BakeBackendKind.h>
#include <IgnisRunner/BakeRunHooks.h>
#include <Progress/CommandProgress.h>
#include <StaticLightingTypes/LightBakeDenoiseMode.h>
#include <StaticLightingTypes/LightBakeDenoiser.h>

namespace rocks::ignis {

// IgnisWorker의 명령줄이다(Docs/Design/Ignis 14.10.12절).
//
//   --scene=<파일> --out=<폴더> [--backend=Cpu] [--threads=<수>] [--memory-budget-mib=<수>]
//   [--progress=jsonl] [--parent-control] [--preview]
//   --print-version [--denoiser=None|FireflyRemover|Oidn] [--backend=Cpu]
//
// 문자열은 인자를 그대로 가리킨다.
struct BakeWorkerArguments {
    StringView scenePath;
    StringView outDirectory;
    BakeBackendKind backend = BakeBackendKind::Cpu;
    uint32 threads = 0;
    uint64 memoryBudgetMiB = 0;
    CommandProgressOptions progress;
    // 진행 중 미리보기를 결과 폴더에 쓰고 확장 줄로 알린다(Docs/Design/Ignis 14.20절).
    bool showsPreview = false;
    // 굽지 않고 판만 쓴다(PrintBakeWorkerVersion). --scene과 --out이 없어도 된다.
    bool printsVersion = false;
    // --print-version이 신원을 적을 denoiser다. 굽기는 장면 파일의 설정을 쓴다.
    LightBakeDenoiseMode denoise = LightBakeDenoiseMode::OnCompletion;
    LightBakeDenoiser denoiser = LightBakeDenoiser::Oidn;
    // --test-hooks를 준 때만 --test-*-after 인자를 받는다.
    BakeRunHooks hooks;
};

// 모르는 인자, 빠진 --scene·--out(--print-version이 없을 때), 범위 밖의 수면 false다.
ROCKS_IGNISRUNNER_API bool ParseBakeWorkerArguments(Span<const StringView> arguments,
                                                    BakeWorkerArguments& out) noexcept;

} // namespace rocks::ignis
