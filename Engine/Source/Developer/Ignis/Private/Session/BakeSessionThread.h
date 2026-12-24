#pragma once

#include "BakeSessionThreadDesc.h"
#include "BakeThreadOutcome.h"
#include "BakeThreadPhase.h"

#include <Core/Containers/Array.h>
#include <Ignis/BakeWorkerRunResult.h>
#include <Ignis/BakedLightmapBuilder.h>
#include <Ignis/BakedVolumeParts.h>
#include <IgnisCore/Backend/BakeDepthMapUnitData.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::bake_session {

// worker를 기다리고 그 결과로 atlas를 만드는 스레드다(Docs/Design/Ignis 14.16.4절). 만든 atlas는
// 게임 스레드가 가져갈 때까지 다음 것을 만들지 않으므로, 메모리에는 많아야 두 묶음이 있다.
class BakeSessionThread {
public:
    BakeSessionThread() noexcept;
    // Stop과 같다.
    ~BakeSessionThread();
    BakeSessionThread(const BakeSessionThread&) = delete;
    BakeSessionThread& operator=(const BakeSessionThread&) = delete;

    // 한 번 부른다. 실패: NotReady(운영체제가 스레드를 만들지 못함).
    Result<void> Start(const BakeSessionThreadDesc& desc) noexcept;

    // 스레드가 끝나기를 기다린다. 다 만들지 않았으면 그만두게 한다. worker를 바로 멈추려면 desc의
    // cancel을 먼저 취소한다. 여러 번 불러도 된다.
    void Stop() noexcept;

    BakeThreadPhase Phase() const noexcept;

    // 만들어 둔 atlas를 out으로 옮긴다(out의 원래 내용은 버린다). 없으면 거짓이다.
    bool TakeImages(Array<BakedLightmapImages>& out) noexcept;

    // Phase가 Building이 된 뒤에 읽는다. Entries의 값은 Done이 된 뒤에 모두 찬다.
    Span<const BakedLightmapAtlas> Atlases() const noexcept {
        return builder_.Atlases();
    }

    Span<const BakedLightmapEntry> Entries() const noexcept {
        return builder_.Entries();
    }

    Span<const ignis::BakeDepthMapUnitData> DepthMaps() const noexcept {
        return depthMaps_.View();
    }

    const BakedVolumeParts& Volume() const noexcept {
        return volume_;
    }

    const ignis::BakeResultFile& ResultFile() const noexcept {
        return run_.file;
    }

    // Phase가 Done이 된 뒤에 읽는다.
    const BakeThreadOutcome& Outcome() const noexcept {
        return outcome_;
    }

    // worker·깊이 맵·볼륨·atlas 만들기의 진단이다. Phase가 Done이 된 뒤에 읽는다.
    Span<const ignis::BakeRunDiagnostic> Diagnostics() const noexcept {
        return run_.diagnostics.View();
    }

private:
    static void Entry(void* context) noexcept;
    BakeThreadOutcome Run() noexcept;
    Result<void> Build() noexcept;
    // 앞의 atlas를 가져갈 때까지 기다린다. 그만두라고 했으면 Cancelled다.
    Result<void> WaitUntilTaken() noexcept;
    void SetPhase(BakeThreadPhase phase) noexcept;

    BakeSessionThreadDesc desc_;
    BakeWorkerRunResult run_;
    Array<ignis::BakeDepthMapUnitData> depthMaps_;
    BakedVolumeParts volume_;
    BakedLightmapBuilder builder_;
    BakeThreadOutcome outcome_;

    // 아래 셋을 지킨다. 그 밖의 값은 phase_가 바뀐 것을 본 뒤에 읽는다.
    mutable platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    BakeThreadPhase phase_ = BakeThreadPhase::Baking;
    bool isStopping_ = false;
    Array<BakedLightmapImages> images_;

    platform::Thread thread_;
};

} // namespace rocks::bake_session
