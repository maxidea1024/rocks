#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {

// 배치 문서의 형식 버전이다(DockManager::SaveLayout이 쓰는 formatVersion). 2는 묶음에 사이드바 탭을
// (Docs/Design/RocksStrata 44.4.4절 6), 3은 닫힌 탭과 떠 있는 창을 더했다(UiToolkit 33.19절
// 1·33.25절). 1부터 읽는다.
inline constexpr uint64 DockLayoutJsonFormat = 3;
inline constexpr StringView DockLayoutFormatKey = "formatVersion";
inline constexpr StringView DockLayoutVersionKey = "layoutVersion";
inline constexpr StringView DockLayoutRootKey = "root";
// 집 영역의 문서에만 있는 떠 있는 창 배열이다(없으면 떠 있는 창이 없다).
inline constexpr StringView DockLayoutFloatingKey = "floating";

} // namespace rocks::ui
