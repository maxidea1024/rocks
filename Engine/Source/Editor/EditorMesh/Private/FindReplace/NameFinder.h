#pragma once

#include "NameFindResult.h"
#include "NameFindSettings.h"
#include "NameTextTable.h"
#include "NamedAsset.h"
#include "NamedAssetReader.h"

#include <AnimationTools/AnimationNameEditing.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 프로젝트의 에셋에서 이름을 찾는다(Docs/Design/MeshEditor 17.12절 MX9h2 4). 색인과 열린 패키지의
// 이름을 모아 두고, 그 어느 쪽이 바뀌면 Update가 다시 모은다. 소유 스레드 전용이다.
//
// 사용 예:
//   NameFinder finder(allocator, packages);
//   auto updated = finder.Update(AnimationNameKind::Curve);
//   Array<NameFindResult> results(allocator);
//   auto found = finder.Find(settings, results);   // 이름 차례
class NameFinder final {
public:
    // packages는 이 객체보다 오래 산다.
    NameFinder(Allocator& allocator, EditorPackageSet& packages) noexcept;

    NameFinder(const NameFinder&) = delete;
    NameFinder& operator=(const NameFinder&) = delete;

    // kind의 이름을 최신으로 모은다. 다시 모았으면 true다: 앞서 찾은 것이 낡았다. 바뀐 것이 없으면
    // 열린 패키지의 세대만 훑는다. 읽지 못한 열린 에셋은 빼고 에셋마다 한 번 Warning을 남긴다.
    // 실패하면 비고 다음 호출이 다시 모은다. 오류: 색인이 없음 NotReady, 할당 실패.
    Result<bool> Update(AnimationNameKind kind) noexcept;
    // 다음 Update가 바뀐 것이 없어도 다시 모은다(Refresh 단추).
    void Invalidate() noexcept;
    // 색인과 열린 패키지의 판을 섞은 값이다. 달라지면 모은 이름이 낡았을 수 있다. 싸서 프레임마다
    // 물어도 된다.
    uint64 SourceStamp() const noexcept;

    // 맞는 이름이 있는 에셋을 이름, 경로 차례로 out에 채운다(앞 내용은 버린다). 찾는 글이 비면
    // 없다. 이름의 글은 Texts에 있다. 오류: 할당 실패.
    Result<void> Find(const NameFindSettings& settings, Array<NameFindResult>& out) noexcept;
    // 모은 이름 모두를 글 차례로 out에 채운다(앞 내용은 버린다). 커브면 morph target과 머티리얼의
    // 스칼라 파라미터도 든다. 오류: 할당 실패.
    Result<void> CollectNames(Array<NameTextId>& out) noexcept;

    // 찾은 이름의 글이다. 늘기만 한다.
    const NameTextTable& Texts() const noexcept {
        return texts_;
    }

private:
    // 열린 패키지의 id와 handle과 세대를 섞은 값이다. 여닫기와 편집마다 달라진다.
    uint64 OpenStamp() const noexcept;
    Result<void> ReadClosed() noexcept;
    Result<void> ReadOpen() noexcept;
    // asset이 쓰는 머티리얼의 맞는 스칼라 파라미터와 그것을 가진 머티리얼을 out에 더한다.
    Result<void> AddParameters(const NamedAsset& asset, const NameFindSettings& settings,
                               NameFindResult& out) noexcept;
    Result<const Array<NameTextId>*> Parameters(AssetId material) noexcept;
    // 테이블에 새로 든 글이 찾는 글에 맞는지 본다. 글마다 한 번이다.
    Result<void> MatchTexts(const NameFindSettings& settings) noexcept;
    // names 가운데 맞는 것을 out 끝에 더한다.
    Result<void> AddMatches(Span<const NameTextId> names, Array<NameTextId>& out) const noexcept;
    Result<void> FindIn(const NamedAsset& asset, const NameFindSettings& settings,
                        Array<NameFindResult>& out) noexcept;
    // 읽지 못한 asset을 뺀다. 할당 실패면 그 오류다.
    Result<void> Skip(AssetId asset, ErrorCode error) noexcept;
    Result<void> SetPath(NameFindResult& result) const noexcept;
    // 닫힌 에셋과 열린 에셋을 fn(asset)으로 훑는다. fn은 Result<void>를 준다.
    template <class Fn>
    Result<void> ForEach(Fn&& fn) noexcept;
    void Clear() noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    NameTextTable texts_;
    NamedAssetReader reader_;
    AnimationNameKind kind_ = AnimationNameKind::Curve;
    // 색인의 모든 에셋이다. 열린 것은 훑을 때 건너뛴다.
    Array<NamedAsset> closed_;
    Array<NamedAsset> open_;
    // 머티리얼마다의 스칼라 파라미터다. 처음 물을 때 채운다.
    HashMap<AssetId, Array<NameTextId>, SeededHash<AssetId>> parameters_;
    // 글 번호마다 지금 찾는 글에 맞는지다. Find가 채운다.
    Array<bool> matches_;
    // 읽지 못했다고 알린 에셋이다.
    HashSet<AssetId, SeededHash<AssetId>> skipped_;
    uint64 indexRevision_ = 0;
    uint64 openStamp_ = 0;
    bool closedReady_ = false;
    bool openReady_ = false;
};

} // namespace rocks::editor
