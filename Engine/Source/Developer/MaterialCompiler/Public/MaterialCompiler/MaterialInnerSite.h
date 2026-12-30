#pragma once

#include <Base/Guid.h>

namespace rocks::material {

// 머티리얼이 부른 함수(레이어, 혼합, MaterialSample의 머티리얼 포함) 안의 자리다. 진단은 머티리얼
// 그래프의 가장 바깥 노드에 나므로(MaterialTranslation::diagnostics) 안쪽 자리는 따로 적는다.
//
// 사용 예:
//   if (!site.IsEmpty()) { OpenAsset(site.asset); ShowNode(site.node); }
struct MaterialInnerSite {
    // 노드를 가진 에셋이다. 함수 인스턴스로 불렀으면 그래프를 가진 함수다.
    Guid asset;
    // 그 에셋의 그래프에 있는 노드다. 0이면 함수 전체의 잘못이다.
    Guid node;

    // 부른 함수 안이 아닌지다.
    bool IsEmpty() const noexcept {
        return asset == Guid{};
    }

    friend bool operator==(const MaterialInnerSite&, const MaterialInnerSite&) noexcept = default;
};

} // namespace rocks::material
