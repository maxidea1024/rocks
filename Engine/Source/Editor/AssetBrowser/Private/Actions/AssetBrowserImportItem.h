#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 임포트 계획 한 줄이다(Docs/Design/RocksStrata 23장 23.4절 세부 2·23.10절).
struct AssetBrowserImportItem {
    explicit AssetBrowserImportItem(Allocator& allocator) noexcept
        : source(allocator), target(allocator), key(allocator), numberedFiles(allocator) {
    }

    AssetBrowserImportItem(AssetBrowserImportItem&&) noexcept = default;
    AssetBrowserImportItem& operator=(AssetBrowserImportItem&&) noexcept = default;

    // 시퀀스로 가져가는지다(이어지는 파일들이 이 항목 하나가 된다).
    bool IsSequence() const noexcept {
        return sequence != nullptr && importer == sequence;
    }

    // 원본 OS 경로다.
    String source;
    // 정리한 이름의 대상 논리 경로(정규화한 텍스트)와 그 비교 키(같은 일괄 예약 키)다. 아직
    // 계획하지 않은 항목(covered였던 것)은 비어 있다.
    String target;
    String key;
    // 고른 임포터와, 하나로·시퀀스로 가져오는 짝이다(짝이 없으면 둘 다 null). 임포터 표가 이
    // 동작보다 오래 산다.
    AssetImporter* importer = nullptr;
    AssetImporter* single = nullptr;
    AssetImporter* sequence = nullptr;
    // 짝이 있을 때 이어지는 번호의 파일들이다.
    Array<AssetImportNumberedFile> numberedFiles;
    // 파일 이름 가운데 확장자와 끝 번호를 뗀 앞부분의 byte 수다(시퀀스 이름).
    usize numberedStemBytes = 0;
    // 앞 항목의 시퀀스에 든 파일인지다(따로 가져오지 않는다).
    bool covered = false;
    // 임포트 창에 답했는지다.
    bool optionsChosen = false;
};

} // namespace rocks::editor
