#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderSpecularProfileDesc.h>
#include <Renderer/RenderProfileTable.h>

// specular profile 표다(Docs/Design/LayeredSurface 12.3절). 행 번호가 atlas slice이자 머티리얼
// 상수와 다층 표면 화소에 쓰는 profile 번호(행/255)다. 행 0은 흰색이다. 쓰는 법과 스레드 규칙은
// RenderProfileTable과 같다.
namespace rocks::render {

// 행 수 상한이다(기본 행 포함 — 번호가 8 bit에 담긴다).
inline constexpr uint32 MaxSpecularProfiles = 256;
inline constexpr uint32 DefaultSpecularProfileRow = DefaultProfileRow;

// 행 하나의 값이다.
struct RenderSpecularProfileRow {
    explicit RenderSpecularProfileRow(Allocator& allocator) noexcept : curves(allocator) {
    }

    // RenderSpecularProfileSamples개다.
    Array<RenderSpecularProfileSample> curves;
    RenderProfileTexture texture;
    bool halfVector = false;
};

// 표의 specular profile 쪽이다(RenderProfileTable의 Traits).
struct RenderSpecularProfileTraits {
    using Id = RenderSpecularProfileId;
    using Desc = RenderSpecularProfileDesc;
    using AddChange = RenderSpecularProfileAdd;
    using Row = RenderSpecularProfileRow;

    static constexpr uint32 MaxRows = MaxSpecularProfiles;

    static bool IsValid(const Desc& desc) noexcept {
        return desc.curves.Size() == RenderSpecularProfileSamples;
    }

    ROCKS_RENDERER_API static Result<void> MakeDefault(Row& out) noexcept;
    ROCKS_RENDERER_API static Result<void> Fill(const Desc& desc, Row& out) noexcept;

    static Desc EmptyDesc(const Row& defaults) noexcept {
        Desc desc;
        desc.curves = defaults.curves.View();
        return desc;
    }
};

using RenderSpecularProfileTable = RenderProfileTable<RenderSpecularProfileTraits>;

} // namespace rocks::render
