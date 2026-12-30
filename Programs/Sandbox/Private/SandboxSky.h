#pragma once

#include <Base/Types.h>

namespace sandbox {

// Sandbox 맵의 하늘 구성이다(`--sky <name>` — Docs/Design/Renderer 28.10.2절 RS5h2).
enum class SandboxSky : rocks::uint8 {
    // height fog·sky atmosphere·real-time capture sky light다(기본 — 기존 시험·기준 영상).
    Atmosphere,
    // HDRI 돔(M_SkyHdri)·지정 cube sky light(T_SkyHdriLight)·HDRI 해 방향 directional이다
    // (TestContent 쿠킹이 필요하다).
    Hdri,
};

} // namespace sandbox
