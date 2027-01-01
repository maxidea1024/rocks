#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceRowEdit.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 인스턴스 창의 묶음이 복사하고 붙이는 글이다(Docs/Design/MaterialEditor 15.5절 7 — UE
// FMaterialInstanceParameterDetails::OnCopyParameterValues와 같은 모양). 켠 줄은
// `Name.Override=True,Name.Value="…"`, 끈 줄은 `Name.Override=False`이고 쉼표로 잇는다. 값은 수
// `0.5`, 색 `(R=1,G=0,B=0,A=1)`, 벡터 `(X=…,Y=…,Z=…,W=…)`, 켜고 끔 `True`, 마스크
// `(R=True,…)`, 에셋은 Copy Reference의 글이나 `None`, 글꼴은 `(FontValue=…,FontPage=0)`이다.
// 따옴표 안의 글은 역슬래시로 적는다.
namespace rocks::editor {

struct MaterialInstanceRow;

// 에셋과 글을 바꾼다. 부르는 동안만 유효하면 된다.
struct MaterialInstanceAssetText {
    // 에셋의 참조 글을 out 끝에 붙인다.
    Delegate<Result<void>(AssetId asset, String& out)> write{};
    // 글이 가리키는 에셋이다. cell에 둘 수 없는 형식이면 실패한다.
    Delegate<Result<AssetId>(StringView text, MaterialInstanceCell cell)> read{};
};

// 글에서 읽은 것이다.
struct MaterialInstanceValueEdits {
    explicit MaterialInstanceValueEdits(Allocator& allocator) noexcept : edits(allocator) {
    }

    Array<MaterialInstanceRowEdit> edits;
    // 글에 이름이 있지만 값을 읽지 못한 줄의 수다. 이 줄은 바꾸지 않는다.
    usize unreadable = 0;
};

// chosen 번호의 파라미터 줄을 out 끝에 글로 붙인다. 이름 없는 줄과 값 칸이 없는 줄은 뺀다. 에셋의
// 글을 만들지 못한 줄(지운 에셋)도 빼고 그 수를 준다. 오류: 할당 실패(out은 일부만 찼을 수 있다).
//
// 사용 예:
//   String text(allocator);
//   (void)WriteMaterialInstanceValues(editing.Rows(), chosen, assets, text);
Result<usize> WriteMaterialInstanceValues(Span<const MaterialInstanceRow> rows,
                                          Span<const usize> chosen,
                                          const MaterialInstanceAssetText& assets,
                                          String& out) noexcept;

// text에 이 글의 항목이 하나라도 있는가다.
bool HasMaterialInstanceValues(StringView text) noexcept;

// text를 chosen 번호의 줄에 맞춘다. 이름은 대소문자를 가리지 않고, 같은 이름이 여럿이면 순서대로
// 짝짓는다. 글에 없는 줄은 결과에 없다. 값의 종류가 줄과 다르면 unreadable에 센다. 오류: 할당 실패.
Result<void> ReadMaterialInstanceValues(Span<const MaterialInstanceRow> rows,
                                        Span<const usize> chosen, StringView text,
                                        const MaterialInstanceAssetText& assets,
                                        MaterialInstanceValueEdits& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
