#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Backend/BakeBackendKind.h>
#include <IgnisRunner/BakeRunHooks.h>
#include <Progress/CommandProgress.h>

namespace rocks::ignis {

// IgnisWorker의 명령줄이다(Docs/Design/Ignis 14.10.12절).
//
//   --scene=<파일> --out=<폴더> [--backend=Cpu] [--threads=<수>] [--memory-budget-mib=<수>]
//   [--progress=jsonl] [--parent-control]
//
// 문자열은 인자를 그대로 가리킨다.
struct BakeWorkerArguments {
    StringView scenePath;
    StringView outDirectory;
    BakeBackendKind backend = BakeBackendKind::Cpu;
    uint32 threads = 0;
    uint64 memoryBudgetMiB = 0;
    CommandProgressOptions progress;
    // --test-hooks를 준 때만 --test-*-after 인자를 받는다.
    BakeRunHooks hooks;
};

// 모르는 인자, 빠진 --scene·--out, 범위 밖의 수면 false다.
ROCKS_IGNISRUNNER_API bool ParseBakeWorkerArguments(Span<const StringView> arguments,
                                                    BakeWorkerArguments& out) noexcept;

} // namespace rocks::ignis
