#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

#include "MaterialScenePolyte.h"

// 장면 PO(Polyte 대체 머티리얼 — Docs/Design/Polyte 12.7절)다. 장면 PY의 구 둘과 벽을 Deferred
// view와 Forward+ view로 그린다. 왼쪽 구는 원래 반투명이고 대체가 불투명이다. 오른쪽 구의 위 반구는
// 원래 Masked이고 대체가 불투명이며, 아래 반구에는 대체가 없다.
//
// 색을 따로 적어 두지 않는다. 같은 장면을 원래 머티리얼만으로, 대체 머티리얼만으로, 둘 다 주어
// 그린 뒤 그림끼리 견준다. 둘 다 준 그림은 Deferred에서 대체만 준 것과, Forward+에서 원래 것만 준
// 것과 같아야 한다. 대체를 쓰지 않게 하면 두 경로 모두 원래 것과 같아야 한다. 원래와 대체의 그림이
// 서로 다른 것도 확인한다. 같으면 이 시험이 아무것도 보지 못하는 것이다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId PolyteOverrideSceneId{88, 1, 0};
inline constexpr rocks::uint32 PolyteOverrideSceneInstances = PolyteSceneMaxInstances;

// 물체에 주는 머티리얼 목록이다.
enum class PolyteOverrideLists : rocks::uint8 {
    // 원래 머티리얼만 준다.
    Original,
    // 대체 머티리얼을 원래 머티리얼 자리에 준다.
    Replacement,
    // 게임처럼 둘 다 준다.
    Both,
    Count
};

struct PolyteOverrideRun {
    bool deferred = true;
    bool forward = true;
    // 방향광이 그림자를 드리운다. 두 경로를 함께 그리는 프레임에는 그림자가 하나라(12.2절) 경로마다
    // 따로 그리는 그림에서만 켠다.
    bool shadows = false;
    const char* name = "";
};

inline constexpr PolyteOverrideRun PolyteOverrideRuns[] = {
    {true, true, false, "both render paths"},
    {true, false, true, "Deferred with shadows"},
    {false, true, true, "Forward+ with shadows"}};

// 경로마다의 장면 색(RGBA16F)이다. 그리지 않은 경로는 비어 있다.
struct PolyteOverrideImages {
    explicit PolyteOverrideImages(rocks::Allocator& allocator) noexcept
        : deferred(allocator), forward(allocator) {
    }

    rocks::Array<rocks::uint8> deferred;
    rocks::Array<rocks::uint8> forward;
};

// run의 index번째 view다. Deferred가 먼저다. 크기는 PolyteSceneSize다.
rocks::render::ViewDesc MakePolyteOverrideView(const PolyteOverrideRun& run,
                                               rocks::uint32 index) noexcept;
constexpr rocks::uint32 PolyteOverrideViewCount(const PolyteOverrideRun& run) noexcept {
    return (run.deferred ? 1u : 0u) + (run.forward ? 1u : 0u);
}

// usesOverrides가 거짓이면 대체 머티리얼을 쓰지 않는다.
rocks::render::RendererSystemSettings PolyteOverrideSettings(bool usesOverrides) noexcept;
// view 하나가 Polyte로 그리는 물체의 수다. 반투명으로 그리는 왼쪽 구만 빠진다.
rocks::uint32 PolyteOverrideCandidates(bool deferred, PolyteOverrideLists lists,
                                       bool usesOverrides) noexcept;
// 네 그림을 견준다. disabled는 둘 다 주고 대체를 쓰지 않게 한 그림이다.
void CheckPolyteOverrideScene(const PolyteOverrideImages& original,
                              const PolyteOverrideImages& replacement,
                              const PolyteOverrideImages& both,
                              const PolyteOverrideImages& disabled, const PolyteOverrideRun& run,
                              PolyteSceneCheck check) noexcept;

} // namespace sandbox
