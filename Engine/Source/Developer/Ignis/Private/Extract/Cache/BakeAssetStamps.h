#pragma once

#include "../../Validity/AssetStamp.h"
#include "AssetChanges.h"

#include <Core/Containers/Span.h>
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
    explicit BakeAssetStamps(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 새 추출을 시작한다. 적어 둔 판과 달라진 에셋을 changes에 담는다. 그것들은 다시 읽기 전까지
    // 가리키기만 한 것으로 본다. 파일이 없는 파생 에셋은 원본이 바뀌어도 판이 그대로라, 내용을
    // 읽었으면 늘 달라진 것으로 본다. 오류: 할당 실패. 이때는 적은 것이 바뀌지 않는다.
    Result<void> Begin(const EditorPackageSet& packages, AssetChanges& changes) noexcept;

    // 방금 내용을 읽은 asset의 판을 적는다. 이미 다른 판이 적혀 있으면 앞의 것을 읽은 뒤에 바뀐
    // 것이라 이번 추출의 결과는 쓸 수 없다. 가리키기만 한 에셋이 그 뒤에 사라졌거나 생겼어도
    // 같다. 오류: 할당 실패.
    Result<void> NoteContent(const EditorPackageSet& packages, AssetId asset) noexcept;

    // 내용은 읽지 않고 가리키기만 한 asset을 적는다. 사라졌는지만 본다. 오류: 할당 실패.
    Result<void> NoteReference(const EditorPackageSet& packages, AssetId asset) noexcept;

    // 이번 추출이 읽은 에셋과, 간직한 것을 쓰면서 기댄 에셋(used)이 모두 적은 판 그대로인지다.
    bool IsCurrent(const EditorPackageSet& packages, Span<const AssetId> used) const noexcept;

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
};

} // namespace rocks::bake_extract
