#include "MaterialSceneSkyTimeSlice.h"

#include <stdio.h>
#include <string.h>

// 장면 SK(실시간 sky light capture 시간 분할 — Docs/Design/Renderer 43.5e절 BW4) 대조다.
namespace sandbox {

namespace {

bool SceneSkSameBytes(const rocks::Array<rocks::uint8>& a,
                      const rocks::Array<rocks::uint8>& b) noexcept {
    return !a.IsEmpty() && a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

} // namespace

void CheckSkyTimeSliceScene(const SkyTimeSliceSceneReadback& sliced,
                            const SkyTimeSliceSceneReadback& whole,
                            SkyTimeSliceSceneCheck check) noexcept {
    const bool present = sliced.present && whole.present &&
                         sliced.frames.Size() == SkyTimeSliceSceneFrames &&
                         whole.frames.Size() == SkyTimeSliceSceneFrames;
    check(present, "scene SK runs read back every frame");
    if (!present) {
        return;
    }

    const SkyTimeSliceSceneReadback::Frame& first = sliced.frames[0];
    const bool firstSame = SceneSkSameBytes(first.cube, whole.frames[0].cube) &&
                           SceneSkSameBytes(first.irradiance, whole.frames[0].irradiance);
    rocks::uint32 cubeHeld = 0;
    rocks::uint32 irradianceHeld = 0;
    for (rocks::uint32 frame = 1; frame < SkyTimeSliceSceneFrames; ++frame) {
        const SkyTimeSliceSceneReadback::Frame& on = sliced.frames[frame];
        const bool cube =
            frame < SkyTimeSliceSceneSwapFrame && SceneSkSameBytes(on.cube, first.cube);
        const bool irradiance = frame < SkyTimeSliceSceneIrradianceFrame &&
                                SceneSkSameBytes(on.irradiance, first.irradiance);
        cubeHeld += cube ? 1u : 0u;
        irradianceHeld += irradiance ? 1u : 0u;
    }

    const bool sunMoved = !SceneSkSameBytes(whole.frames[1].cube, first.cube);
    const bool irradianceCaught =
        SceneSkSameBytes(sliced.frames[SkyTimeSliceSceneIrradianceFrame].irradiance,
                         whole.frames[SkyTimeSliceSceneIrradianceFrame].irradiance);
    const bool cubeCaught = SceneSkSameBytes(sliced.frames[SkyTimeSliceSceneSwapFrame].cube,
                                             whole.frames[SkyTimeSliceSceneSwapFrame].cube);
    printf("    scene SK: first frame same %s, sun moves the cube %s, cube held %u of %u, "
           "irradiance held %u of %u, irradiance caught up %s, cube caught up %s\n",
           firstSame ? "yes" : "NO", sunMoved ? "yes" : "NO", cubeHeld,
           SkyTimeSliceSceneSwapFrame - 1, irradianceHeld, SkyTimeSliceSceneIrradianceFrame - 1,
           irradianceCaught ? "yes" : "NO", cubeCaught ? "yes" : "NO");
    check(firstSame, "scene SK first frame captures the whole sky like the unsliced renderer");
    check(sunMoved, "scene SK sun change moves the captured sky");
    check(cubeHeld == SkyTimeSliceSceneSwapFrame - 1 &&
              irradianceHeld == SkyTimeSliceSceneIrradianceFrame - 1,
          "scene SK time slicing keeps the ready cube and irradiance during the lap");
    check(irradianceCaught, "scene SK irradiance catches up at the irradiance state");
    check(cubeCaught, "scene SK ready cube catches up when the lap ends");
}

} // namespace sandbox
