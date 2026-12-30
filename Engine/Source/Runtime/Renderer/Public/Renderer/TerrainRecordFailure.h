#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 지형 그리기 기록이 실패한 단계다(TerrainRecordFailure가 bit로 센다 — 8개까지).
enum class TerrainRecordStep : uint8 {
    HeightmapImport,
    LodIndexRange,
    GeometryState,
    GeometryImport,
    Pipeline,
    SampleCount,
    Material
};

// 지형 행 하나의 기록 실패를 되풀이해 알리지 않게 기억한다(Docs/Design/Renderer 45.2.10절
// TNR1b3b2). 같은 단계가 프레임마다 이어서 실패하는 동안은 처음 한 번만 알리고, 한 프레임이라도
// 실패하지 않으면 다음 실패를 다시 알린다. 한 프레임 안의 다른 pass·다른 행 성공은 상관없다.
//
// 사용 예(RendererGpu::ReportTerrainRecordFailure):
//   if (failure.Note(TerrainRecordStep::Pipeline, sceneFrame)) {
//       Log::Error(...);
//   }
//
// 스레드: 렌더 lane에서만 쓴다.
struct TerrainRecordFailure {
    // 마지막으로 실패한 프레임 번호다(0은 실패한 적 없음 — 프레임 번호는 1부터 센다).
    uint64 frame = 0;
    // 이어지는 실패에서 이미 알린 단계 bit다.
    uint8 reported = 0;
    // frame에 실패한 단계 bit다.
    uint8 failed = 0;

    // 실패 하나를 적고 지금 알려야 하면 참을 준다. currentFrame은 1 이상이고 줄어들지 않는다.
    bool Note(TerrainRecordStep step, uint64 currentFrame) noexcept {
        if (frame != currentFrame) {
            // 바로 앞 프레임에 실패한 단계만 이어지는 실패다.
            reported = frame + 1 == currentFrame ? failed : uint8{0};
            failed = 0;
            frame = currentFrame;
        }

        const uint8 bit = static_cast<uint8>(1u << static_cast<uint32>(step));
        const bool first = (reported & bit) == 0;
        reported = static_cast<uint8>(reported | bit);
        failed = static_cast<uint8>(failed | bit);
        return first;
    }
};

} // namespace rocks::render
