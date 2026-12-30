#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Ignis/BakeDiagnostic.h>
#include <StaticLightingTypes/LightBakeDenoiseMode.h>
#include <StaticLightingTypes/LightBakeDenoiser.h>

namespace rocks::bake_session {

struct BakeWorkerVersionQuery {
    // 비어 있으면 이 실행 파일 옆에서 IgnisWorker를 찾는다.
    StringView workerPath;
    LightBakeDenoiseMode denoise = LightBakeDenoiseMode::OnCompletion;
    LightBakeDenoiser denoiser = LightBakeDenoiser::Oidn;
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
