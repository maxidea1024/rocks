#include "VirtualShadowPoolMatch.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_pool_match {

using namespace render::virtual_shadow_layout;

constexpr usize PageWords = usize{VirtualShadowPageTexels} * VirtualShadowPageTexels;
// 깊이의 차이다. 두 방식은 보간하는 차례가 달라, 가는 삼각형에서 깊이 폭의 0.2%까지 벌어진다
// (Docs/Design/VirtualShadows 12장). 시험의 삼각형은 길어야 백 texel 남짓이다.
constexpr double DepthTexels = 0.25;
// 원근 깊이를 float로 담으며 잃는 비율이다.
constexpr double DepthShare = 1.0e-6;
// 직교 맵의 먼 면에 이보다 가까운 값은 반올림에 따라 잘리기도 한다.
constexpr double ClippedDepth = 2.0 * VirtualShadowTestDepthShare;
constexpr uint32 MaxReported = 4;

} // namespace virtual_shadow_pool_match

void VirtualShadowPoolMatch::Begin() noexcept {
    pages_.Clear();
    words_.Clear();
    compares_ = false;
    failed_ = false;
}

void VirtualShadowPoolMatch::BeginOther() noexcept {
    next_ = 0;
    covered_ = 0;
    different_ = 0;
    compares_ = true;
}

void VirtualShadowPoolMatch::Remember(const VirtualShadowTestPage& page) noexcept {
    using namespace virtual_shadow_pool_match;
    const usize first = words_.Size();
    if (!pages_.TryPushBack(Page{page.map.level, page.mip, page.layer, page.page}) ||
        !words_.TryResize(first + PageWords)) {
        failed_ = true;
        return;
    }

    for (uint32 y = 0; y < VirtualShadowPageTexels; ++y) {
        platform::MemoryCopy(&words_[first + usize{y} * VirtualShadowPageTexels],
                             page.texels + usize{y} * page.rowTexels,
                             VirtualShadowPageTexels * sizeof(uint32));
    }
}

void VirtualShadowPoolMatch::Check(const VirtualShadowTestPage& page) noexcept {
    using namespace virtual_shadow_pool_match;
    if (!compares_) {
        Remember(page);
        return;
    }

    const usize at = next_++;
    const bool known = !failed_ && at < pages_.Size() && pages_[at].level == page.map.level &&
                       pages_[at].mip == page.mip && pages_[at].layer == page.layer &&
                       pages_[at].page == page.page;
    if (!known) {
        failed_ = true;
        return;
    }

    const render::VirtualShadowProjection& projection = page.map.projection;
    const double texelScale = static_cast<double>(1u << page.mip);
    for (uint32 y = 0; y < VirtualShadowPageTexels; ++y) {
        for (uint32 x = 0; x < VirtualShadowPageTexels; ++x) {
            const uint32 before = words_[at * PageWords + usize{y} * VirtualShadowPageTexels + x];
            const uint32 now = page.texels[usize{y} * page.rowTexels + x];
            const uint32 larger = math::Max(before, now);
            if (larger == 0 || !page.IsLit(x, y) ||
                (page.map.clipmap &&
                 static_cast<double>(platform::BitCast<float>(larger)) < ClippedDepth)) {
                continue;
            }

            ++covered_;
            const double first = page.DepthOf(before);
            const double second = page.DepthOf(now);
            const bool both = before != 0 && now != 0;
            const double z = both ? math::Abs(first) : 0.0;
            const double error =
                render::VirtualShadowTexelSize(projection, z) * texelScale * DepthTexels +
                (page.map.clipmap ? projection.depthRange * VirtualShadowTestDepthShare
                                  : z * DepthShare);
            if (both && math::Abs(first - second) <= error) {
                continue;
            }

            if (different_++ < MaxReported) {
                printf("    map level %d, mip %u, page (%d, %d), layer %u, texel (%u, %u): depth "
                       "%.3f cm and %.3f cm\n",
                       page.map.level, page.mip, page.page.x, page.page.y, page.layer, x, y,
                       before == 0 ? -1.0 : first, now == 0 ? -1.0 : second);
            }
        }
    }
}

} // namespace sandbox
