#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 값을 떠 온 열린 객체들과 그때의 변경 표지다. 편집 화면이 다시 읽을 때를 안다. 에셋만이 아니라
// 그것이 쓰는 클립과 스켈레톤도 적어 두면 어느 것이 바뀌어도 따라간다.
//
// 사용 예:
//   sources.Clear();
//   (void)sources.Add(packages, blend);
//   ... blend를 읽는다 ...
//   if (sources.HaveChanged(packages)) { ... 다시 읽는다 ... }
class AssetSources final {
public:
    explicit AssetSources(Allocator& allocator) noexcept : sources_(allocator) {
    }

    void Clear() noexcept {
        sources_.Clear();
    }

    // object의 지금 표지를 적는다. null이면 아무 일도 하지 않는다. 풀리지 않는 객체도 적어 두고,
    // 다시 풀리면 바뀐 것으로 본다. 오류: 할당 실패.
    Result<void> Add(EditorPackageSet& packages, ObjectHandle object) noexcept;
    // 적은 뒤에 바뀐 객체가 있는지다. Registry가 바쁘면 거짓이고, 하나도 적지 못했으면 참이다.
    bool HaveChanged(EditorPackageSet& packages) const noexcept;

private:
    struct Source {
        ObjectHandle object{};
        uint64 stamp = 0;
    };

    Array<Source> sources_;
};

} // namespace rocks::editor
