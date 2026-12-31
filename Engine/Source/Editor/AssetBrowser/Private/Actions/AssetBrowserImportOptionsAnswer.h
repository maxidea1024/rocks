#pragma once

namespace rocks::editor {

// 임포트 창 물음의 답이다(Docs/Design/RocksStrata 23.10절 4). proceed가 거짓이면(Cancel·창 닫기) 이
// 파일과 남은 파일을 가져오지 않는다. sequence는 이어지는 파일들을 에셋 하나로 가져오는지다.
// applyToAll은 같은 임포터의 나머지 파일에 묻지 않고 같은 답을 쓰는지다.
struct AssetBrowserImportOptionsAnswer {
    bool proceed = false;
    bool sequence = false;
    bool applyToAll = false;
};

} // namespace rocks::editor
