#pragma once

#include "../../Validity/AssetContentStamp.h"
#include "AssetChanges.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::bake_extract {

// 추출이 읽은 에셋의 판이다(Docs/Design/Ignis 14.20.9절 "에셋의 판"). 추출은 여러 프레임에 걸쳐
// 읽으므로 그 사이에 에셋이 바뀔 수 있다. 읽은 바로 뒤에 판을 적고, 끝에서 다시 견줘 섞인 결과를
// 가려낸다. 패키지 집합을 읽으므로 모든 함수를 게임 스레드에서 부른다.
//
// 예:
//   stamps.Begin(packages, changes);              // 추출의 시작: 달라진 것에 기댄 것을 버린다
//   stamps.NoteContent(packages, mesh);           // 메시를 읽은 바로 뒤
//   if (!stamps.IsCurrent(packages, used)) { }    // 추출의 끝: 다르면 결과를 버린다
class ROCKS_IGNIS_API BakeAssetStamps {
public:
    explicit BakeAssetStamps(Allocator& allocator) noexcept
        : entries_(allocator), watched_(allocator) {
    }

    // 새 추출을 시작한다. 적어 둔 판과 달라진 에셋을 changes에 담는다. 그것들은 다시 읽기 전까지
    // 가리키기만 한 것으로 본다. 파일이 없는 파생 에셋은 원본이 바뀌어도 판이 그대로라, 내용을
    // 읽었으면 늘 달라진 것으로 본다. 오류: 할당 실패. 이때는 적은 것이 바뀌지 않는다.
    Result<void> Begin(const EditorPackageSet& packages, AssetChanges& changes) noexcept;

    // 방금 내용을 읽은 asset의 판을 적는다. 파생 에셋이면 그 원본의 판도 적는다. 이미 다른 판이
    // 적혀 있으면 앞의 것을 읽은 뒤에 바뀐 것이라 이번 추출의 결과는 쓸 수 없다. 가리키기만 한
    // 에셋이 그 뒤에 사라졌거나 생겼어도 같다. 오류: 할당 실패.
    Result<void> NoteContent(const EditorPackageSet& packages, AssetId asset) noexcept;

    // 내용은 읽지 않고 가리키기만 한 asset을 적는다. 사라졌는지만 본다. 오류: 할당 실패.
    Result<void> NoteReference(const EditorPackageSet& packages, AssetId asset) noexcept;

    // 이번 추출이 읽은 에셋과, 간직한 것을 쓰면서 기댄 에셋(used)이 모두 적은 판 그대로인지다.
    bool IsCurrent(const EditorPackageSet& packages, Span<const AssetId> used) const noexcept;

    // 내용을 읽은 asset의 적은 판이다. 읽지 않았거나, 두 판이 섞였거나, 파생 에셋의 원본을 모르면
    // 비어 있다.
    Optional<bake_validity::AssetContentStamp> FindContent(const EditorPackageSet& packages,
                                                           AssetId asset) const noexcept;

    // 추출이 끝까지 갔다. IsCurrent가 견준 에셋을 이제부터 지켜본다. 오류: 할당 실패.
    Result<void> Watch(Span<const AssetId> used) noexcept;

    // 지켜보는 에셋을 앞에 멈춘 곳부터 limit개까지 견준다. 바뀐 것이 있으면 참이고, 다음 Watch까지
    // 더 지켜보지 않는다. 추출하는 동안에는 부르지 않는다.
    //
    // 예: if (stamps.FindChange(packages, 256)) { ... 장면을 다시 추출한다 ... }
    bool FindChange(const EditorPackageSet& packages, usize limit) noexcept;

    // 지금부터 한 바퀴를 새로 견준다. 끝났는지는 IsRoundDone이 답한다.
    void StartRound() noexcept {
        left_ = watched_.Size();
    }

    // StartRound 뒤에 FindChange가 지켜보는 에셋을 모두 견줬고 바뀐 것이 없다.
    bool IsRoundDone() const noexcept {
        return left_ == 0;
    }

private:
    struct Entry {
        bake_validity::AssetStamp stamp;
        // 마지막으로 읽은 추출의 번호다.
        uint32 round = 0;
        // 내용을 읽었다. 거짓이면 가리키기만 했다.
        bool isContentRead = false;
        // 한 추출이 서로 다른 두 판을 보았다.
        bool isTorn = false;
        // 색인의 원본에서 만드는 에셋이다(EditorPackageInfo::derived).
        bool isDerived = false;
    };

    // 적은 판과 지금이 같은지다.
    static bool IsSame(const EditorPackageSet& packages, AssetId asset,
                       const Entry& entry) noexcept;

    HashMap<AssetId, Entry, SeededHash<AssetId>> entries_;
    uint32 round_ = 0;
    Array<AssetId> watched_;
    // 다음에 견줄 자리다.
    usize next_ = 0;
    // 이번 바퀴에서 아직 견주지 않은 수다.
    usize left_ = 0;
};

} // namespace rocks::bake_extract
