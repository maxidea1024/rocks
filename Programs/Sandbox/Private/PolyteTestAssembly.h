#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>

#include "PolyteTestShape.h"

#if SANDBOX_POLYTE_BUILD
#include <PolyteBuild/PolyteAttachment.h>

namespace sandbox {

// 부품의 배율과, 가운데에서 놓는 거리(cm)의 범위다. 부품이 반지름 100 cm 공을 넘지 않으려면
// 배율 × 100 + 거리가 100을 넘지 않아야 한다.
struct PolyteTestPlacement {
    float minScale = 0.2f;
    float maxScale = 0.35f;
    float minDistance = 30.0f;
    float maxDistance = 60.0f;
};

// 바탕에 부품들을 여러 번 놓은 조립 메시(Docs/Design/Polyte 11장)와, 그것을 펼친 보통 메시를
// 만든다. 바탕과 부품은 이 객체보다 오래 살아야 한다.
//
// 사용 예:
//   const PolyteTestShape* const parts[] = {&sphere, &leaves};
//   PolyteTestAssembly assembly(allocator, base, parts);
//   ok = assembly.Place(24) && mesh.BuildAssembly(assembly, false, voxels) &&
//   assembly.Expand(flat);
class PolyteTestAssembly {
public:
    PolyteTestAssembly(rocks::Allocator& allocator, const PolyteTestShape& base,
                       rocks::Span<const PolyteTestShape* const> parts) noexcept
        : base_(&base), parts_(parts), attachments_(allocator) {
    }

    // 부품을 번갈아 count번 놓는다. 저마다 줄이고, 돌리고, 기울이며 셋 가운데 하나는 거울상이다.
    // 바탕에 본이 있으면 붙임도 본을 둘씩 따라간다. 부품의 본은 보지 않는다. 같은 인자는 늘 같은
    // 자리이고, 다시 부르면 앞의 붙임을 버린다. 거짓이면 할당 실패다.
    bool Place(rocks::uint32 count, const PolyteTestPlacement& placement = {}) noexcept;

    // 바탕과 놓은 부품의 삼각형을 모두 메시 공간으로 옮겨 out에 담는다. out은 비어 있어야 한다.
    // 삼각형은 섹션 순서다. 거짓이면 할당 실패다.
    bool Expand(PolyteTestShape& out) const noexcept;

    const PolyteTestShape& Base() const noexcept {
        return *base_;
    }

    rocks::Span<const PolyteTestShape* const> Parts() const noexcept {
        return parts_;
    }

    rocks::Span<const rocks::PolyteAttachment> Attachments() const noexcept {
        return attachments_.View();
    }

private:
    const PolyteTestShape* base_;
    rocks::Span<const PolyteTestShape* const> parts_;
    rocks::Array<rocks::PolyteAttachment> attachments_;
};

} // namespace sandbox
#endif
