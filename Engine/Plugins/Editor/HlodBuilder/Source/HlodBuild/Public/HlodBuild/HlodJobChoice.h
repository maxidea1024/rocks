#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

// 무엇을 구울지의 선택이다(bake-hlod의 --cell, --layer, --force — Docs/Design/Hlod 3.7절). 멈춘
// 굽기는 같은 선택으로만 이어 굽는다. 목록은 늘 정렬되어 있고 겹치지 않아 적은 차례가 달라도 같은
// 선택이다.
struct ROCKS_HLODBUILD_API HlodJobChoice {
    explicit HlodJobChoice(Allocator& allocator) noexcept : cells(allocator), layers(allocator) {
    }

    // 오류: 할당 실패.
    Result<void> TryAddCell(StringView cell) noexcept;
    Result<void> TryAddLayer(const AssetId& layer) noexcept;
    Result<void> TryCopyFrom(const HlodJobChoice& other) noexcept;

    // 일부만 고른 것인지다.
    bool IsPartial() const noexcept {
        return !cells.IsEmpty() || !layers.IsEmpty();
    }

    // 이 대신을 골랐는지다. cell은 대신하는 셀의 이름이다. cells는 단계 0의 대신만 고른다.
    bool Includes(uint8 stage, StringView cell, const AssetId& layer) const noexcept;

    friend ROCKS_HLODBUILD_API bool operator==(const HlodJobChoice& left,
                                               const HlodJobChoice& right) noexcept;

    // 소스 셀의 이름이다. 비면 모든 셀이다.
    Array<String> cells;
    // 비면 모든 층이다.
    Array<AssetId> layers;
    // 게시된 결과를 재사용하지 않는다.
    bool force = false;
};

} // namespace rocks
