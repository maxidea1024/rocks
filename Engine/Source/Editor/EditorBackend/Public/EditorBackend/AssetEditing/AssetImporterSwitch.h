#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

class TransactionHistory;

// 열린 채 재임포트와 한 거래로 묶을 편집이다(EditorAssetSession::ReimportOpen). 임포트할 자리를
// 만들거나, 임포트한 뒤 쓰지 않게 된 것을 지운다. 부르는 동안 history에는 그 거래가 열려 있다. 새
// 거래를 열지 말고 기록하는 편집만 한다. 실패를 돌려주면 임포트까지 모두 되돌리고 그 오류로 끝난다.
//
// 사용 예(글꼴의 종류를 바꾸며 굽기):
//   class PrebakedSwitch final : public AssetReimportEdits {
//       Result<void> BeforeImport(TransactionHistory&) noexcept override { return SetPrebaked(); }
//       Result<void> AfterImport(TransactionHistory&) noexcept override { return RemoveOld(); }
//   };
class AssetReimportEdits {
public:
    // 거래를 연 바로 뒤, 원본을 읽기 전이다.
    virtual Result<void> BeforeImport(TransactionHistory& history) noexcept = 0;
    // 임포터가 에셋을 모두 고친 뒤다.
    virtual Result<void> AfterImport(TransactionHistory& history) noexcept = 0;

protected:
    ~AssetReimportEdits() = default;
};

// 열린 채 재임포트를 어떻게 할지 바꾼다(Docs/Design/Font 17.6절). 비운 칸은 보통 재임포트와 같다.
// 가리키는 것은 부르는 동안 살아 있어야 한다.
//
// 사용 예:
//   PrebakedSwitch edits(font);
//   const AssetImporterSwitch change{.importer = PrebakedFontImporterName,
//                                    .title = "Change Font Type",
//                                    .edits = &edits};
//   auto done = session.ReimportOpen(path, file, options, change, editing, report);
struct AssetImporterSwitch {
    // 이 이름의 임포터로 넣는다. 임포트 기록이 없으면 첫 임포트이고(newSource가 있어야 한다), 다른
    // 임포터의 기록이 있으면 Unsupported다.
    StringView importer{};
    // 실행 취소 기록의 제목이다. 비면 "Reimport <이름>"이다.
    StringView title{};
    AssetReimportEdits* edits = nullptr;
};

} // namespace rocks::editor
