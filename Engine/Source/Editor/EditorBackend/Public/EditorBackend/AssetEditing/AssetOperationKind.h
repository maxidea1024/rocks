#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 에셋 조작 기록 항목의 종류다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5a —
// 이름 바꾸기는 같은 폴더 안 Move다). 되돌리기는 이동 ↔ 되돌아오는 이동, 복제 ↔ 사본 휴지통 삭제,
// 삭제 ↔ 휴지통에서 되살리기(STD49), 임포트 ↔ 만든 패키지 휴지통 삭제(복제와 같다 — 23장 STD51),
// 만들기 ↔ 만든 패키지 휴지통 삭제(복제와 같다 — 24장 STD68 새 레벨), 폴더 지우기 ↔ 폴더 다시
// 만들기(36장 36.3절 11)다.
enum class AssetOperationKind : uint8 {
    Move,
    Duplicate,
    Delete,
    Import,
    Create,
    RemoveFolder
};

// kind가 패키지를 새로 만든 단계인지다(되돌리기는 휴지통 삭제, 다시 하기는 되살리기 — after가 그
// 패키지 경로, id가 그 id).
constexpr bool CreatesPackage(AssetOperationKind kind) noexcept {
    return kind == AssetOperationKind::Duplicate || kind == AssetOperationKind::Import ||
           kind == AssetOperationKind::Create;
}

} // namespace rocks::editor
