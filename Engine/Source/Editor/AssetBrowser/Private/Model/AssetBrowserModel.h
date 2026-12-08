#pragma once

#include "AssetBrowserFolder.h"
#include "AssetBrowserItem.h"
#include "AssetBrowserQuery.h"
#include "AssetBrowserType.h"
#include "AssetBrowserViewEntry.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;

// 모델을 만든 적 없음을 뜻하는 revision이다(AssetBrowserModel::Revision).
inline constexpr uint64 AssetBrowserNoRevision = ~uint64{0};

// Asset Browser 화면 모델이다(Docs/Design/RocksStrata 22.5절): 세션 색인에서 만든 폴더 표(마운트
// 뿌리와 에셋이 있는 논리 디렉터리)와 에셋 표(모든 색인 항목), 형식 칸 캐시다. 자산 보기 목록은
// Collect가 메모리에서 모은다. 번호(폴더·에셋)는 Rebuild 사이에서만 유효하고, 보기는 키(폴더 비교
// 키·목록 부품 키)로 상태를 쥔다(22.5절 ST8a4 3). UI 스레드 전용이다.
//
// 사용 예:
//   AssetBrowserModel model(allocator);
//   (void)model.Rebuild(session, &types);
//   Array<uint64> shown(allocator);
//   (void)model.Collect({.folder = model.FindFolderByPath("/Game")}, shown);
class AssetBrowserModel {
public:
    explicit AssetBrowserModel(Allocator& allocator) noexcept;
    AssetBrowserModel(const AssetBrowserModel&) = delete;
    AssetBrowserModel& operator=(const AssetBrowserModel&) = delete;

    // 세션 색인에서 폴더 표·에셋 표를 다시 만든다. 폴더는 배치의 마운트 뿌리와 에셋이 있는 논리
    // 디렉터리다(빈 폴더는 보이지 않는다 — 22.8절 한계). types는 형식 이름을 푸는 등록부다(null이면
    // 모든 형식이 Unknown — 시험·형식 없는 셸, 형식 칸 캐시는 Rebuild 사이에도 남는다). 마운트 밖
    // 항목은 Error와 빠진다. 오류: 색인 ListUnder의 오류, 할당 실패(실패하면 모델은 빈 상태다).
    Result<void> Rebuild(EditorAssetSession& session, TypeRegistry* types) noexcept;

    usize RootCount() const noexcept {
        return roots_.Size();
    }

    uint32 RootAt(usize index) const noexcept {
        return roots_[index];
    }

    usize FolderCount() const noexcept {
        return folders_.Size();
    }

    // 번호의 폴더다(모르는 번호는 null).
    const AssetBrowserFolder* Folder(uint32 folder) const noexcept;

    // 논리 경로(대소문자 무시 — 비교 키)로 폴더 번호를 찾는다(없으면 AssetBrowserNoFolder).
    uint32 FindFolderByPath(StringView path) const noexcept;

    // 비교 키("game/props")로 폴더 번호를 찾는다(없으면 AssetBrowserNoFolder).
    uint32 FindFolderByKey(StringView key) const noexcept;

    // 목록 부품 키(AssetBrowserFolder::viewKey)로 폴더 번호를 찾는다(없으면 AssetBrowserNoFolder).
    uint32 FindFolderByViewKey(uint64 viewKey) const noexcept;

    usize ItemCount() const noexcept {
        return items_.Size();
    }

    const AssetBrowserItem& ItemAt(usize index) const noexcept {
        return *items_[index];
    }

    // 목록 부품 키(폴더·에셋)가 가리키는 항목이다(모르는 키·All 키는 무효 항목).
    AssetBrowserViewEntry FindEntryByViewKey(uint64 viewKey) const noexcept;
    // 비교 키("game/props/rock")로 에셋 번호를 찾는다(없으면 AssetBrowserNoItem).
    uint32 FindItemByKey(StringView key) const noexcept;
    // 논리 경로(대소문자 무시)의 목록 부품 키다(폴더·에셋 — 조작 뒤 고르기, 22.5절 ST8a5b 7).
    // 없거나 경로 규칙 위반이면 0이다.
    uint64 FindViewKeyByPath(StringView path) const noexcept;

    // 마지막 Rebuild가 읽은 색인 revision이다(조작 뒤 바로 다시 만든 모델과 같은 revision 알림은
    // 건너뛴다 — 22.5절 ST8a5b 7). 만든 적 없으면 AssetBrowserNoRevision이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 형식 칸 수·칸이다(캐시 — 지금 색인에 없는 형식도 남는다, count로 거른다).
    usize TypeCount() const noexcept {
        return types_.Size();
    }

    const AssetBrowserType& Type(uint32 type) const noexcept {
        return *types_[type];
    }

    // folder가 ancestor이거나 그 아래인지다(ancestor가 AssetBrowserNoFolder — All — 면 늘 참).
    bool IsBelow(uint32 folder, uint32 ancestor) const noexcept;

    // 뿌리부터 folder까지 폴더 번호다(folder 포함, All은 넣지 않는다). 오류: 모르는 번호
    // InvalidArgument, 할당 실패.
    Result<void> PathTo(uint32 folder, Array<uint32>& out) const noexcept;

    // 자산 보기 목록(목록 부품 키)이다(22.5절 ST8a4 4). 검색어·형식 필터가 없으면 지금 폴더의 하위
    // 폴더(All이면 보이는 마운트 뿌리)와 바로 아래 에셋, 있으면 지금 폴더 아래(All이면 보이는 모든
    // 마운트) 에셋 중 맞는 것만이다. 폴더가 먼저고 열·방향으로 정렬하며 같은 값은 경로 비교 키
    // 오름이다. 오류: 모르는 폴더 InvalidArgument, 할당 실패(out은 빈 상태다).
    Result<void> Collect(const AssetBrowserQuery& query, Array<uint64>& out) const noexcept;

private:
    // key 폴더를 찾거나 만든다(parent의 자식으로).
    Result<uint32> FindOrAddFolder(StringView path, StringView key, uint32 parent,
                                   AssetMount mount) noexcept;
    Result<void> AddItem(StringView path, StringView key, uint32 folder, uint32 type) noexcept;
    // 타입 id의 형식 칸 번호다(처음이면 types로 풀어 만든다 — 못 풀면 Unknown과 Warning 한 번).
    Result<uint32> FindOrAddType(const TypeId& id, TypeRegistry* types) noexcept;
    // seed 해시에서 시작해 0·All 키·이미 쓴 키를 비킨 목록 부품 키다.
    uint64 UniqueViewKey(uint64 seed) const noexcept;
    bool IsShown(uint32 folder, bool showEngine) const noexcept;
    // a가 b 앞인지다(폴더 먼저, 열·방향, 같은 값은 경로 비교 키 오름).
    bool Precedes(uint64 left, uint64 right, const AssetBrowserQuery& query) const noexcept;
    void SortChildren() noexcept;
    void Clear() noexcept;

    Allocator& allocator_;
    Array<UniquePtr<AssetBrowserFolder>> folders_;
    Array<uint32> roots_;
    // 비교 키 → 폴더 번호다(키 view는 folders_ 항목의 문자열 — UniquePtr라 주소가 바뀌지 않는다).
    HashMap<StringView, uint32> folderIndex_;
    Array<UniquePtr<AssetBrowserItem>> items_;
    // 목록 부품 키(폴더·에셋) → 항목이다.
    HashMap<uint64, AssetBrowserViewEntry> viewKeyIndex_;
    // 비교 키 → 에셋 번호다(키 view는 items_ 항목의 문자열).
    HashMap<StringView, uint32> itemIndex_;
    uint64 revision_ = AssetBrowserNoRevision;
    // 형식 칸 캐시다(Rebuild가 지우지 않는다).
    Array<UniquePtr<AssetBrowserType>> types_;
    HashMap<TypeId, uint32> typeIndex_;
};

} // namespace rocks::editor
