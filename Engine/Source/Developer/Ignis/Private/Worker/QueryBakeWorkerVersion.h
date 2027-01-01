#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Ignis/BakeDiagnostic.h>
#include <Ignis/BakeWorkerRunDesc.h>
#include <StaticLightingTypes/LightBakeDenoiseMode.h>
#include <StaticLightingTypes/LightBakeDenoiser.h>

namespace rocks::bake_session {

struct BakeWorkerVersionQuery {
    // 비어 있으면 이 실행 파일 옆에서 IgnisWorker를 찾는다.
    StringView workerPath;
    LightBakeDenoiseMode denoise = LightBakeDenoiseMode::OnCompletion;
    LightBakeDenoiser denoiser = LightBakeDenoiser::Oidn;
    // 프로그램을 띄우고 답을 받는 시간이다. 백신이 처음 실행을 검사하는 시간까지 넉넉히 둔다. 0이면
    // 끝없이 기다린다.
    uint32 limitMilliseconds = DefaultBakeWorkerStallMilliseconds;
};

// worker에게 구운 값의 판을 묻는다(Docs/Design/Ignis 14.16.4절). version은
// ignis::FormatBakeVersion의 글자다.
//
// 판을 알 수 없으면 version이 비고 diagnostics에 Error를 더한다: denoiser를 쓸 수 없으면 IGN014,
// worker를 돌리지 못했거나 답이 없으면 IGN017.
//
// 실패: OutOfMemory.
Result<void> QueryBakeWorkerVersion(const BakeWorkerVersionQuery& query, String& version,
                                    Array<BakeDiagnostic>& diagnostics) noexcept;

} // namespace rocks::bake_session
