#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/ColorRef.h>

namespace rocks::editor {

struct MaterialPlatformStatsView;

// 표의 앞쪽 이름 열 수다: 묶음, 셰이더, 값의 종류.
inline constexpr usize MaterialPlatformNameColumns = 3;

struct MaterialPlatformCell {
    // 비었으면 빈칸이다. 여러 줄일 수 있다.
    Text text;
    Text toolTip;
    ui::ColorRef color{ui::ColorSource::Foreground};
    bool isBold = false;
    // 글 앞에 오류 아이콘을 둔다.
    bool hasError = false;
};

struct MaterialPlatformRow {
    explicit MaterialPlatformRow(Allocator& allocator) noexcept : cells(allocator) {
    }

    // 머리와 같은 수다. 빈 행이면 비었다.
    Array<MaterialPlatformCell> cells;
};

enum class MaterialPlatformNoticeKind : uint8 {
    Info,
    Warning,
    Error
};

struct MaterialPlatformNotice {
    MaterialPlatformNoticeKind kind = MaterialPlatformNoticeKind::Info;
    Text text;
};

// Platform Stats의 표다(Docs/Design/MaterialEditor 14.6절 MED93 — UE FMaterialStatsGrid).
struct MaterialPlatformTable {
    explicit MaterialPlatformTable(Allocator& allocator) noexcept
        : header(allocator), rows(allocator), notices(allocator) {
    }

    // 이름 열은 비었고, 그 뒤가 형식의 이름이다. 열이 없으면 비었다.
    Array<MaterialPlatformCell> header;
    Array<MaterialPlatformRow> rows;
    // 표 위에 보일 알림이다.
    Array<MaterialPlatformNotice> notices;
};

// view를 표로 만든다(out은 먼저 비운다). 오류: 할당 실패.
//
// 사용 예:
//   MaterialPlatformTable table(allocator);
//   if (auto made = BuildMaterialPlatformTable(stats.View(), table); made) { grid.Show(table); }
Result<void> BuildMaterialPlatformTable(const MaterialPlatformStatsView& view,
                                        MaterialPlatformTable& out) noexcept;

// 클립보드에 넣을 글이다: 열마다 형식과 품질(파생 인스턴스의 열이 있으면 앞에 에셋 이름), 그
// 셰이더마다 이름과 설명과 명령 수. out은 비어 있어야 한다. 셀 셰이더가 없으면 빈 채로 둔다. 오류:
// 할당 실패, 글을 풀지 못함.
Result<void> WriteMaterialPlatformStatsText(const MaterialPlatformStatsView& view,
                                            String& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
