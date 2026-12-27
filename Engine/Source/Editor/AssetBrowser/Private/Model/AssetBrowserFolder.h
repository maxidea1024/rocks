#pragma once

#include <Base/NumericLimits.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 폴더 번호가 없음을 뜻한다(뿌리의 부모·고른 폴더 없음).
inline constexpr uint32 AssetBrowserNoFolder = NumericLimits<uint32>::Max();

// Asset Browser 폴더 트리의 폴더 하나다(Docs/Design/RocksStrata 22.5절): 마운트 뿌리 또는 에셋이
// 있는 논리 디렉터리다. 번호는 모델 Rebuild 사이에서만 유효하다(다시 만들면 경로로 다시 찾는다).
struct AssetBrowserFolder {
    explicit AssetBrowserFolder(Allocator& allocator) noexcept
        : path(allocator), key(allocator), children(allocator) {
    }

    // 논리 경로("/Game/Props")다.
    String path;
    // 비교 키("game/props" — LogicalPath::Key 꼴)다.
    String key;
    // 표시 이름 byte 범위(path 안 마지막 구성 요소)의 시작이다.
    usize nameOffset = 0;
    // 목록 부품 키다(비교 키 해시 + 충돌 시 순번 — 0이 아니다, 22.5절). 다시 만들어도 같은 폴더는
    // 같은 키라 트리 펼침·선택이 따라간다.
    uint64 viewKey = 0;
    uint32 parent = AssetBrowserNoFolder;
    // 들어 있는 마운트다.
    AssetMount mount = AssetMount::Game;
    // 엔진 소유 마운트(`/Engine`·엔진 플러그인) 안인지다(읽기 전용, Show Engine Content가 숨긴다 —
    // Docs/Design/AssetSystem 4.8절 9).
    bool engineOwned = false;
    // 플러그인 마운트 안인지다(Show Plugin Content가 숨긴다).
    bool plugin = false;
    // 마운트 뿌리의 표시 이름이다(/Game "Content", /Engine "Engine" — UE와 같다, 22.5절 ST8a4 7).
    // 플러그인 뿌리와 뿌리가 아닌 폴더는 비어 있고 Name은 경로 마지막 구성 요소다.
    StringView rootLabel{};
    // 자식 폴더 번호다(이름 순 — CompareNamesByNumberSuffix, 같으면 비교 키 순).
    Array<uint32> children;
    // 이름 짓는 중인 새 폴더 임시 항목인지다(디스크에 아직 없다 — Docs/Design/RocksStrata 36장
    // STD183, 다음 Rebuild가 지운다).
    bool pending = false;

    // 쓸 수 있는 콘텐츠(`/Game`·프로젝트 플러그인) 안인지다(UE bCanBeModified — 임시 폴더인지는
    // 따로 본다).
    bool IsWritable() const noexcept {
        return !engineOwned;
    }

    StringView Name() const noexcept {
        if (!rootLabel.IsEmpty()) {
            return rootLabel;
        }

        return path.View().SliceBytes(nameOffset, path.ByteCount() - nameOffset);
    }
};

} // namespace rocks::editor
