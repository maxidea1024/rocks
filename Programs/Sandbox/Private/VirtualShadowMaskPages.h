#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowRays.h>

#include "VirtualShadowMaskWorld.h"

namespace sandbox {

// 가상 그림자의 화면 마스크 시험이 GPU에 올릴 페이지 표, 맵 자료, 깊이 풀이다. 세계를 맵에서 본
// 깊이로 페이지를 채운다. 셰이더가 읽는 것과 같은 자료를 CPU의 식도 읽는다. 장치를 쓰지 않는다.
//
// 사용 예:
//   ok = pages.Begin(maps, world);
//   pages.Add(map, mip, page);       // 화소가 읽는 페이지마다
//   pages.Link();                    // 없는 페이지를 성긴 것으로 잇는다
//   ... Words()와 Depths()를 올린다 ...
class VirtualShadowMaskPages {
public:
    // 풀의 한 변의 페이지 수다.
    static constexpr rocks::uint32 PoolRowPages = 16;

    // 이번 프레임에 그 페이지를 얼마나 새로 그렸는가다: 지난 것 그대로, 움직이는 물체만, 모두.
    enum class Draw : rocks::uint8 {
        Kept,
        Moving,
        Redrawn
    };

    explicit VirtualShadowMaskPages(rocks::Allocator& allocator) noexcept;

    // 표를 비우고 맵 자료를 채운다. maps와 world는 다음 Begin까지 살아 있어야 한다. 할당이 실패하면
    // 거짓이다.
    bool Begin(const rocks::render::VirtualShadowMapList& maps,
               const VirtualShadowMaskWorld& world) noexcept;

    // 페이지를 넣고 깊이를 채운다. 이미 있으면 그대로다. 풀이 차면 넣지 않는다(성긴 페이지를 읽게
    // 된다). 방향광의 맵은 mip이 0이다.
    void Add(rocks::uint32 map, rocks::uint32 mip, const rocks::IntVec2& page) noexcept;

    // 없는 페이지를 방향광은 다음 단계의, 지역 광원은 다음 mip의 페이지로 잇는다.
    void Link() noexcept;

    // 같은 페이지를 out에 담고, 페이지마다 그린 정도를 정해 표의 칸과 기록에 적는다. 몇몇 맵은 정적
    // 층을 쓰지 않는 것으로 바꾼다. 그림자의 값은 같다. 할당이 실패하면 거짓이다.
    bool CopyWithDraws(VirtualShadowMaskPages& out) const noexcept;

    // CopyWithDraws가 정한 것이다. 맵의 그 자리에 페이지가 있어야 한다(성긴 것을 가리키면 안 된다).
    Draw DrawOf(rocks::uint32 map, rocks::uint32 mip, const rocks::IntVec2& page) const noexcept;

    // 맵의 페이지를 표에서 찾는다. coarser는 성겨진 단계나 mip의 수다.
    rocks::render::virtual_shadow_rays::Page Find(rocks::uint32 map, rocks::uint32 mip,
                                                  const rocks::IntVec2& page) const noexcept;

    // 맵의 texel에 저장된 깊이다. 그 자리의 페이지가 있어야 한다.
    double LoadDepth(rocks::uint32 map, rocks::uint32 mip,
                     const rocks::IntVec2& texel) const noexcept;

    // 셰이더가 읽는 페이지 표와 그 뒤의 맵 자료다.
    rocks::Span<const rocks::uint32> Words() const noexcept {
        return words_.View();
    }

    // 풀의 깊이(float의 bit)다. 한 변이 PoolRowPages 페이지다.
    rocks::Span<const rocks::uint32> Depths() const noexcept {
        return depths_.View();
    }

    // 풀의 페이지마다의 기록이다. CopyWithDraws가 채운다.
    rocks::Span<const rocks::uint32> Records() const noexcept {
        return records_.View();
    }

    rocks::uint32 PageCount() const noexcept {
        return pageCount_;
    }

    static bool IsInMap(rocks::uint32 mip, const rocks::IntVec2& page) noexcept;

private:
    rocks::usize CellOf(rocks::uint32 map, rocks::uint32 mip,
                        const rocks::IntVec2& page) const noexcept;
    // 칸이 비었으면 성긴 칸 coarse가 가리키는 페이지로 잇는다.
    static void LinkCell(rocks::uint32& cell, rocks::uint32 coarse) noexcept;
    void LinkClipmap(rocks::uint32 map) noexcept;
    void LinkMips(rocks::uint32 map) noexcept;
    void Fill(const rocks::render::VirtualShadowProjection& projection, rocks::uint32 mip,
              const rocks::IntVec2& page, rocks::uint32 slot) noexcept;

    const rocks::render::VirtualShadowMapList* maps_ = nullptr;
    const VirtualShadowMaskWorld* world_ = nullptr;
    rocks::Array<rocks::uint32> words_;
    rocks::Array<rocks::uint32> depths_;
    rocks::Array<rocks::uint32> records_;
    rocks::uint32 pageCount_ = 0;
};

} // namespace sandbox
