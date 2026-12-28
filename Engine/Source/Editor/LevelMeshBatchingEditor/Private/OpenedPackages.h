#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 일을 하는 동안 새로 열린 패키지를 끝날 때 닫는다. 처음부터 열려 있던 것은 그대로 둔다. 저장에
// 실패해 새 내용을 쥔 채 남은 패키지는 버리고 닫는다. 그대로 두면 볼 화면이 없는 dirty 패키지가
// 된다.
//
// 사용 예:
//   OpenedPackages opened(allocator, packages);
//   if (auto begun = opened.Begin(); !begun) { return begun; }
//   ... packages의 패키지를 여는 일 ...
//   opened.Close(name);   // 부르지 않으면 소멸할 때 닫는다
class OpenedPackages final {
public:
    OpenedPackages(Allocator& allocator, EditorPackageSet& packages) noexcept;
    ~OpenedPackages() noexcept;

    OpenedPackages(const OpenedPackages&) = delete;
    OpenedPackages& operator=(const OpenedPackages&) = delete;

    // 지금 열린 패키지를 적어 둔다. 실패하면 아무것도 닫지 않는다. 오류: 할당 실패.
    Result<void> Begin() noexcept;
    // Begin 뒤에 열린 패키지를 닫는다. 닫지 못하면 Warning을 남긴다. subject는 로그에 쓰는
    // 이름이다.
    void Close(StringView subject) noexcept;

private:
    EditorPackageSet& packages_;
    // id 순서다.
    Array<AssetId> before_;
    bool active_ = false;
};

} // namespace rocks::editor
