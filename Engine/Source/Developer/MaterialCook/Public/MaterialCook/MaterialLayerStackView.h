#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialLayerView.h>

namespace rocks {

// 에셋을 떠난 레이어 스택이다(Docs/Design/MaterialEditor 15.8절). 읽기는 ReadMaterialLayerStack,
// 고치기는 에디터가 한다.
struct MaterialLayerStackView {
    explicit MaterialLayerStackView(Allocator& allocator) noexcept
        : layers(allocator), deletedParentLayerIds(allocator) {
    }

    // 아래(0 — 배경)부터 위 순서다.
    Array<MaterialLayerView> layers;
    // 부모에 있지만 이 스택에서 지운 레이어다.
    Array<Guid> deletedParentLayerIds;
};

// from을 to 뒤에 붙인다. 오류: 할당 실패(to는 그대로다).
ROCKS_MATERIALCOOK_API Result<void> AppendMaterialLayer(const MaterialLayerView& from,
                                                        Array<MaterialLayerView>& to) noexcept;

// from을 to에 복사한다(to를 먼저 비운다). 오류: 할당 실패(to는 일부만 찬 상태다).
ROCKS_MATERIALCOOK_API Result<void> CopyMaterialLayerStack(const MaterialLayerStackView& from,
                                                           MaterialLayerStackView& to) noexcept;

// layerId인 레이어의 번호다. 없으면 IndexNone이다.
ROCKS_MATERIALCOOK_API usize FindMaterialLayer(const MaterialLayerStackView& stack,
                                               Guid layerId) noexcept;

} // namespace rocks
