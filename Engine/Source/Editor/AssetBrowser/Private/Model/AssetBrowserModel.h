#pragma once

#include "AssetBrowserFolder.h"
#include "AssetBrowserItem.h"
#include "AssetBrowserQuery.h"
#include "AssetBrowserType.h"
#include "AssetBrowserViewEntry.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;

// 형식 표시 이름을 지금 언어로 푸는 함수다(보기가 건다 — Element::ResolveDisplayText). 오류는 할당
// 실패·무효 Text만이다(해석 실패는 원문을 담고 성공).
using AssetBrowserLabelResolver = Delegate<Result<void>(const Text&, String&)>;

// 모델을 만든 적 없음을 뜻하는 revision이다(AssetBrowserModel::Revision).
inline constexpr uint64 AssetBrowserNoRevision = NumericLimits<uint64>::Max();
// 형식 칸 번호가 없음을 뜻한다(AssetBrowserModel::FindTypeIndex).
inline constexpr uint32 AssetBrowserNoType = NumericLimits<uint32>::Max();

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

    // 세션 색인에서 폴더 표·에셋 표를 다시 만든다. 폴더는 배치의 마운트 뿌리, 에셋이 있는 논리
    // 디렉터리와 색인 폴더 목록(빈 폴더 포함 — 33.12절 4)이다. 임시 항목(AddPendingItem)은
    // 지운다. types는 형식 이름을 푸는 등록부다(null이면
    // 모든 형식이 Unknown — 시험·형식 없는 셸, 형식 칸 캐시는 Rebuild 사이에도 남는다). kinds는
    // 형식 표시 이름·아이콘·범주를 주는 종류 등록부다(33장 STD146 — null이면 도구 이름과 일반
    // 아이콘). types가 있으면 등록된 모든 종류의 형식 칸도 만든다(색인에 없어도 Filters 메뉴에
    // 보인다 — STD149). 마운트 밖 항목은 Error와 빠진다. 오류: 색인 ListUnder의 오류, 할당 실패
    // (실패하면 모델은 빈 상태다).
    Result<void> Rebuild(EditorAssetSession& session, TypeRegistry* types,
                         const AssetKindRegistry* kinds = nullptr) noexcept;

    // 형식 표시 이름을 푸는 함수를 건다(없으면 원문 — 시험). 이미 있는 칸은 ResolveTypeLabels로
    // 다시 푼다.
    void SetLabelResolver(AssetBrowserLabelResolver resolver) noexcept {
        resolver_ = Move(resolver);
    }

    // 모든 형식 칸의 label을 다시 푼다(언어가 바뀔 때). 바뀐 칸이 있으면 changed를 켠다. 오류:
    // 푸는 함수의 오류, 할당 실패.
    Result<void> ResolveTypeLabels(bool& changed) noexcept;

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

    // 타입 id의 형식 칸 번호다(아직 칸이 없으면 AssetBrowserNoType).
    uint32 FindTypeIndex(const TypeId& id) const noexcept;
    // 이름 짓기 중인 새 에셋 임시 항목을 folder 안에 더하고 목록 부품 키를 돌려준다(33.12절 5 —
    // UE OnBeginCreateAsset의 임시 항목). 경로는 folder 경로 + "/" + name이다. 다음 Rebuild가
    // 지운다. 오류: 모르는 폴더·형식 칸 InvalidArgument, 경로 규칙 위반(ParseLogicalPath의 오류),
    // 같은 비교 키의 폴더·에셋이 있음 AlreadyExists, 할당 실패.
    Result<uint64> AddPendingItem(uint32 folder, StringView name, uint32 type) noexcept;
    // 이름 짓는 중인 새 폴더 임시 항목을 parent 안에 더하고 그 폴더 번호를 돌려준다(36장 STD183 —
    // UE SPathView·SAssetView NewFolderItemRequested의 임시 폴더). 경로는 parent 경로 + "/" +
    // name이고 빈 폴더다. 다음 Rebuild가 지운다. 오류: 모르는 폴더·'/'가 든 이름
    // InvalidArgument, 경로 규칙 위반(ParseLogicalPath의 오류), 같은 비교 키의 폴더·에셋이 있음
    // AlreadyExists, 할당 실패.
    Result<uint32> AddPendingFolder(uint32 parent, StringView name) noexcept;

    // folder가 두 설정에서 보이는지다(엔진 소유는 showEngine, 플러그인은 showPlugins가 켜져야
    // 한다). folder는 있는 번호여야 한다.
    bool IsShown(uint32 folder, bool showEngine, bool showPlugins) const noexcept;

    // folder가 ancestor이거나 그 아래인지다(ancestor가 AssetBrowserNoFolder — All — 면 늘 참).
    bool IsBelow(uint32 folder, uint32 ancestor) const noexcept;

    // 뿌리부터 folder까지 폴더 번호다(folder 포함, All은 넣지 않는다). 오류: 모르는 번호
    // InvalidArgument, 할당 실패.
    Result<void> PathTo(uint32 folder, Array<uint32>& out) const noexcept;

    // 자산 보기 목록(목록 부품 키)이다(22.5절 ST8a4 4). 검색어·형식 필터가 없으면 지금 폴더의 하위
    // 폴더(All이면 보이는 마운트 뿌리)와 바로 아래 에셋, 있으면 지금 폴더 아래(All이면 보이는 모든
    // 마운트) 에셋 중 맞는 것만이다. 폴더가 먼저고 열·방향으로 정렬하며(이름·경로 끝의 숫자는
    // 값이다 — CompareNamesByNumberSuffix) 같은 값은 경로 비교 키 오름이다. 오류: 모르는 폴더
    // InvalidArgument, 할당 실패(out은 빈 상태다).
    Result<void> Collect(const AssetBrowserQuery& query, Array<uint64>& out) const noexcept;

private:
    // key 폴더를 찾거나 만든다(parent의 자식으로 — engineOwned·plugin은 parent를 따르고, 뿌리는
    // Rebuild가 배치에서 정한다).
    Result<uint32> FindOrAddFolder(StringView path, StringView key, uint32 parent,
                                   AssetMount mount) noexcept;
    // id가 null이면 이름 짓기 중인 임시 항목이다(색인에 없다).
    Result<void> AddItem(StringView path, StringView key, uint32 folder, uint32 type,
                         AssetId id) noexcept;
    // 타입 id의 형식 칸 번호다(처음이면 types로 풀고 kinds에서 종류를 찾아 만든다 — 못 풀면
    // Unknown과 Warning 한 번, session이 그 형식의 플러그인을 알면 까닭도 둔다).
    Result<uint32> FindOrAddType(EditorAssetSession& session, const TypeId& id, TypeRegistry* types,
                                 const AssetKindRegistry* kinds) noexcept;
    // 풀지 못한 type의 이름과 까닭을 채우고 Warning을 남긴다. 오류: 할당 실패.
    Result<void> DescribeUnknownType(EditorAssetSession& session, ErrorCode error,
                                     AssetBrowserType& type) noexcept;
    // 칸의 종류 값(표시 이름·아이콘·색·범주)을 kinds에서 다시 찾고 label을 푼다.
    Result<void> ApplyKind(AssetBrowserType& type, const AssetKindRegistry* kinds) noexcept;
    // 칸의 label을 지금 언어로 푼다(바뀌면 changed를 켠다).
    Result<void> ResolveLabel(AssetBrowserType& type, bool& changed) noexcept;
    // 종류 등록부가 바뀌었으면 캐시된 칸의 종류 값을 다시 찾고 모든 종류의 칸을 만든다.
    Result<void> SyncKinds(EditorAssetSession& session, TypeRegistry* types,
                           const AssetKindRegistry* kinds) noexcept;
    // seed 해시에서 시작해 0·All 키·이미 쓴 키를 비킨 목록 부품 키다.
    uint64 UniqueViewKey(uint64 seed) const noexcept;
    // a가 b 앞인지다(폴더 먼저, 열·방향, 같은 값은 경로 비교 키 오름). typeRanks는 형식 열로 정렬할
    // 때만 읽는다(RankTypes).
    bool Precedes(uint64 left, uint64 right, const AssetBrowserQuery& query,
                  Span<const uint32> typeRanks) const noexcept;
    // 형식 칸마다 보이는 이름의 화면 언어 순위를 out에 둔다(Localization 5.11절). 줄마다 이름을
    // 비교하지 않고 순위만 견준다. 오류: 할당 실패.
    Result<void> RankTypes(Array<uint32>& out) const noexcept;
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
    AssetBrowserLabelResolver resolver_;
    // 마지막으로 맞춘 종류 등록부와 그 Revision이다(바뀌면 SyncKinds가 다시 찾는다).
    const AssetKindRegistry* syncedKinds_ = nullptr;
    uint64 kindsRevision_ = NumericLimits<uint64>::Max();
};

} // namespace rocks::editor
