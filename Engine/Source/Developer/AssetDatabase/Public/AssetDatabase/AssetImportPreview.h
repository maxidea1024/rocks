#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <ReflectionText/TextAssignments.h>

// 임포트 창이 파일을 가져오기 전에 보는 것이다(Docs/Design/AssetSystem 7.1절 29 A2n). 임포터가 고를
// 칸·후보·처음 값과 원본의 정보를 값으로 답하고, 창 하나(Docs/Design/RocksStrata 23.10절)가 어느
// 임포터의 것이든 그린다. 임포터는 화면을 모르고 창은 원본 형식을 모른다.
namespace rocks {

// 칸에서 고를 수 있는 값 하나다.
struct AssetImportChoice {
    explicit AssetImportChoice(Allocator& allocator) noexcept : value(allocator) {
    }

    AssetImportChoice(AssetImportChoice&&) noexcept = default;
    AssetImportChoice& operator=(AssetImportChoice&&) noexcept = default;

    // 옵션 대입의 값 글이다(비어 있을 수 있다 — 고르지 않음).
    String value;
    // 화면에 보이는 이름이다.
    Text label;
};

// 후보 목록 하나다. 여러 칸이 같이 쓴다.
struct AssetImportChoiceList {
    explicit AssetImportChoiceList(Allocator& allocator) noexcept : choices(allocator) {
    }

    AssetImportChoiceList(AssetImportChoiceList&&) noexcept = default;
    AssetImportChoiceList& operator=(AssetImportChoiceList&&) noexcept = default;

    Array<AssetImportChoice> choices;
};

// 고를 칸 하나다.
struct AssetImportOptionRow {
    explicit AssetImportOptionRow(Allocator& allocator) noexcept : path(allocator) {
    }

    AssetImportOptionRow(AssetImportOptionRow&&) noexcept = default;
    AssetImportOptionRow& operator=(AssetImportOptionRow&&) noexcept = default;

    // 옵션 struct 안의 경로다(`attributesA.x`).
    String path;
    // 칸 이름이다. 묶음의 첫 칸이 비면 묶음 제목과 같은 줄에 놓는다.
    Text label;
    // 칸 아래에 늘 보이는 안내다(비면 없다). AddRow 뒤에 넣는다.
    Text note;
    // AssetImportOptionPreview::choiceLists의 번호다.
    usize choiceList = 0;
    // 처음 고른 후보와 지금 고른 후보의 번호다. 창은 selected만 바꾼다.
    usize defaultChoice = 0;
    usize selected = 0;
    // 원본의 데이터를 고르는 칸인지다(CanImport).
    bool carriesData = false;
};

// 이어지는 칸들의 묶음이다.
struct AssetImportOptionGroup {
    Text title;
    usize firstRow = 0;
    usize rowCount = 0;
};

// 원본에 무엇이 있는지 보이는 표다. cells는 행마다 columns 수만큼이다.
struct AssetImportSourceTable {
    explicit AssetImportSourceTable(Allocator& allocator) noexcept
        : columns(allocator), cells(allocator) {
    }

    AssetImportSourceTable(AssetImportSourceTable&&) noexcept = default;
    AssetImportSourceTable& operator=(AssetImportSourceTable&&) noexcept = default;

    usize RowCount() const noexcept {
        return columns.IsEmpty() ? 0 : cells.Size() / columns.Size();
    }

    Text title;
    Array<Text> columns;
    Array<Text> cells;
};

// 임포터가 답하는 창의 내용이다(AssetImporter::PreviewOptions가 채운다).
struct ROCKS_ASSETDATABASE_API AssetImportOptionPreview {
    explicit AssetImportOptionPreview(Allocator& allocator) noexcept
        : groups(allocator), rows(allocator), choiceLists(allocator), table(allocator) {
    }

    AssetImportOptionPreview(AssetImportOptionPreview&&) noexcept = default;
    AssetImportOptionPreview& operator=(AssetImportOptionPreview&&) noexcept = default;

    // 칸 하나를 더한다(selected = defaultChoice). 오류: 할당 실패.
    Result<void> AddRow(StringView path, Text label, usize choiceList, usize defaultChoice,
                        bool carriesData) noexcept;

    // 지금 고른 것으로 가져올 수 있는지다: 데이터를 고르는 칸이 있으면 그 가운데 하나는 빈 값이
    // 아니어야 한다.
    bool CanImport() const noexcept;

    // 모든 칸을 처음 값으로 되돌린다.
    void Reset() noexcept;

    // 고른 값을 칸마다 옵션 대입 하나로 out에 적는다(앞 내용은 지운다). 빈 값도 적는다: 창에서 본
    // 것이 기록에 그대로 남아 재임포트가 같은 데이터를 고른다. out은 이 객체의 글을 빌린다. 오류:
    // 할당 실패.
    //
    // 사용 예:
    //   Array<reflection_text::TextAssignment> chosen(allocator);
    //   if (auto listed = preview.Assignments(chosen); !listed) { ... }
    //   service.Import(lock, "/Game/Smoke", sources, importer, chosen.View(), diagnostics, result);
    Result<void> Assignments(Array<reflection_text::TextAssignment>& out) const noexcept;

    // 번호가 모두 범위 안이고 표의 칸 수가 맞는지다(서비스가 임포터의 답을 확인한다).
    bool IsValid() const noexcept;

    // 창 제목이다.
    Text title;
    Array<AssetImportOptionGroup> groups;
    Array<AssetImportOptionRow> rows;
    Array<AssetImportChoiceList> choiceLists;
    AssetImportSourceTable table;
    // 같은 임포터의 나머지 파일에도 같은 답을 쓰는 확인란의 이름이다. 비면 확인란을 두지 않는다.
    // 파일마다 고를 것이 다른 임포터(원본의 데이터를 고르는 칸)는 비워 둔다.
    Text applyToAllLabel;
};

// 원본 파일에서 온 글을 창에 보일 문구로 만든다. 비었거나 UTF-8이 아니면 fallback이고, 512 byte를
// 넘으면 글자 경계에서 자른다(파일 안의 이름은 길이에 제한이 없다).
//
// 사용 예(표의 칸):
//   (void)out.table.cells.TryPushBack(ImportSourceText(face.family.View(), Invariant("-")));
ROCKS_ASSETDATABASE_API Text ImportSourceText(StringView value, const Text& fallback) noexcept;

} // namespace rocks
