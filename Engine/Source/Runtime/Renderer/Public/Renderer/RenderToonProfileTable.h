#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderToonProfileDesc.h>
#include <Renderer/RenderProfileTable.h>

// toon profile 표다(Docs/Design/ToonShading 5절). 행 번호가 atlas slice이자 머티리얼 상수·GBuffer
// D에 쓰는 profile 번호(행/255)다. 행 0은 UE 기본 ramp를 담은 기본 profile이다. 쓰는 법과 스레드
// 규칙은 RenderProfileTable과 같다.
namespace rocks::render {

// 행 수 상한이다(기본 행 포함 — 번호가 8 bit에 담긴다).
inline constexpr uint32 MaxToonProfiles = 256;
inline constexpr uint32 DefaultToonProfileRow = DefaultProfileRow;

// 행 하나의 값이다.
struct RenderToonProfileRow {
    explicit RenderToonProfileRow(Allocator& allocator) noexcept : ramp(allocator) {
    }

    // RenderToonRampSamples개다.
    Array<RenderToonRampSample> ramp;
    RenderToonProfileSettings settings;
    RenderProfileTexture diffuseOffset;
    RenderProfileTexture specularOffset;
    RenderProfileTexture hatching;
};

// 표의 toon profile 쪽이다(RenderProfileTable의 Traits). 기본 행은 UE 기본 ramp다.
struct RenderToonProfileTraits {
    using Id = RenderToonProfileId;
    using Desc = RenderToonProfileDesc;
    using AddChange = RenderToonProfileAdd;
    using Row = RenderToonProfileRow;

    static constexpr uint32 MaxRows = MaxToonProfiles;

    static bool IsValid(const Desc& desc) noexcept {
        return desc.ramp.Size() == RenderToonRampSamples;
    }

    ROCKS_RENDERER_API static Result<void> MakeDefault(Row& out) noexcept;
    ROCKS_RENDERER_API static Result<void> Fill(const Desc& desc, Row& out) noexcept;

    static Desc EmptyDesc(const Row& defaults) noexcept {
        Desc desc;
        desc.ramp = defaults.ramp.View();
        return desc;
    }
};

using RenderToonProfileTable = RenderProfileTable<RenderToonProfileTraits>;

} // namespace rocks::render
