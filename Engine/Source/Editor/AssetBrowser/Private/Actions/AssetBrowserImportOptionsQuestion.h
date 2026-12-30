#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

struct AssetImportOptionPreview;

} // namespace rocks

namespace rocks::editor {

// 임포트 창 물음의 내용이다(Docs/Design/RocksStrata 23.10절 4). options는 답할 때까지 산다(동작이
// 쥔다 — 창은 고른 후보(selected)만 바꾼다). 나머지 값은 묻는 동안만 산다. 시퀀스 칸은 짝 임포터가
// 있을 때(canSequence)만 뜻이 있다.
struct AssetBrowserImportOptionsQuestion {
    AssetImportOptionPreview* options = nullptr;
    // 만들 에셋의 논리 경로다(하나로 가져올 때와 시퀀스로 가져올 때).
    StringView singlePath{};
    StringView sequencePath{};
    // 무엇을 가져오는지 한 줄이다(AssetImporter::OptionsHeading).
    Text singleHeading;
    Text sequenceHeading;
    // 이어지는 번호의 파일 수다.
    usize fileCount = 0;
    bool canSequence = false;
    // 처음에 시퀀스로 가져오는지다.
    bool sequence = false;
    // 같은 임포터의 나머지 파일에도 같은 답을 쓸지 묻는지와(뒤에 그런 파일이 있고 임포터가 이름을
    // 줬다 — AssetImportOptionPreview::applyToAllLabel) 그 확인란의 처음 값이다.
    bool canApplyToAll = false;
    bool applyToAll = false;
};

} // namespace rocks::editor
