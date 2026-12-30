#pragma once

#include "AssetBrowserFolder.h"

namespace rocks::editor {

// 보기 전용 가상 뿌리 All의 목록 부품 키다(22.5절 ST8a4 8 — 모델 폴더 표에 없다). 폴더·에셋 키가
// 이 값이면 순번으로 비킨다(0도 쓰지 않는다).
inline constexpr uint64 AssetBrowserAllViewKey = 1;

// 목록 부품 키가 가리키는 항목이다(모델 FindEntryByViewKey — 22.5절 ST8a4 3). folder면 index는
// 폴더 번호, 아니면 에셋 번호다. 모르는 키는 index가 AssetBrowserNoFolder다.
struct AssetBrowserViewEntry {
    bool folder = false;
    uint32 index = AssetBrowserNoFolder;

    bool IsValid() const noexcept {
        return index != AssetBrowserNoFolder;
    }
};

} // namespace rocks::editor
