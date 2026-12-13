#pragma once

#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationKind.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 에셋 조작 기록의 단계 하나다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5a 1).
// 경로는 정규화한 논리 경로다.
//
// - Move(이름 바꾸기 포함): before = 원래 경로, after = 새 경로, id = 패키지 id(디렉터리는 null).
// - Duplicate: before = 원본, after = 사본, id = 사본 id.
// - Delete: before = 지운 경로, after는 비고, id = 지운 패키지 id.
// - Import: before = 원본 OS 경로(표시용 — 논리 경로가 아니다), after = 만든 패키지 경로(주 출력·
//   추가 출력마다 단계 하나), id = 그 패키지 id(Docs/Design/RocksStrata 23장 STD51).
// - Create: before = after = 만든 패키지 경로, id = 그 패키지 id(24장 STD68 — 새 레벨).
// - RemoveFolder: before = 지운 빈 폴더 경로, after는 비고, id는 null(36장 36.3절 11).
//
// trashFile은 그 단계의 파일이 지금 이 실행 휴지통에 있을 때의 경로다: 적용된 삭제 단계와 되돌린
// 복제·임포트·만들기 단계(만든 패키지를 휴지통에 넣은 것)가 쥔다. 그 밖에는 비어 있다.
//
// force는 삭제 단계가 Force(디스크 참조자 무시)로 지워졌는지다: 다시 하기는 사용자가 이미 한 그
// 결정을 다시 적용한다(받은 mode에 Force를 더한다 — 22.5절 ST8a5b 리뷰 필수 2).
struct AssetOperationStep {
    explicit AssetOperationStep(Allocator& allocator) noexcept
        : before(allocator), after(allocator), trashFile(allocator) {
    }

    AssetOperationStep(AssetOperationStep&&) noexcept = default;
    AssetOperationStep& operator=(AssetOperationStep&&) noexcept = default;

    AssetOperationKind kind = AssetOperationKind::Move;
    String before;
    String after;
    AssetId id{};
    String trashFile;
    bool force = false;
};

} // namespace rocks::editor
