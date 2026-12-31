#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class Allocator;
class EditorPackageSet;

// 한 호출이 스스로 연 패키지를 그 호출이 끝날 때 닫는 범위다. 패키지를 열거나 만들어 고치고
// 저장하는 에디터 코드는 모두 이것을 쓴다(임포트, 복제, 새 에셋 만들기, 실패한 창 열기의 뒷정리).
// 처음부터 열려 있던 패키지는 그대로 둔다.
//
// EditorPackageSet::Close·CloseOpened로 직접 닫지 않는다. 그것은 닫기 guard를 거치고, 에디터의
// guard는 패키지가 닫힐 때 열린 모든 창의 실행 취소 기록을 지운다(Docs/Design/RocksStrata/
// 19-EditDocuments.ko.md 19.5절). 이 범위는 guard에 묻지 않는다(EditorPackageSet::DiscardOpened).
// 저장하지 못해 바뀐 채 남은 패키지도 편집을 버리고 닫는다. 그대로 두면 볼 화면이 없는 dirty
// 패키지가 된다.
//
// 범위가 살아 있는 동안 연 패키지를 사용자에게 보일 것이면 Keep을 부른다. 집합보다 먼저 끝나야
// 하고, 집합의 소유 스레드에서만 쓴다.
//
// 사용 예:
//   OpenedPackages opened(allocator, set);
//   if (auto begun = opened.Begin(); !begun) { return begun; }
//   auto package = set.Open(id);      // 실패해 돌아가도 연 것이 닫힌다
//   ... 고치고 저장한다 ...
//   opened.Close(path);               // 부르지 않으면 소멸할 때 닫는다
class ROCKS_ASSETDATABASE_API OpenedPackages final {
public:
    OpenedPackages(Allocator& allocator, EditorPackageSet& packages) noexcept;
    ~OpenedPackages() noexcept;

    OpenedPackages(const OpenedPackages&) = delete;
    OpenedPackages& operator=(const OpenedPackages&) = delete;

    // 지금 열린 패키지를 적어 둔다. 실패하면 아무것도 닫지 않는다. 오류: 할당 실패.
    Result<void> Begin() noexcept;

    // Begin 뒤에 열린 패키지를 닫고 범위를 끝낸다. 닫지 못하면 Warning을 남기고 그 패키지는 열린
    // 채다. subject는 그 로그에 쓰는 이름이다(에셋 경로 등). 다시 불러도 된다.
    void Close(StringView subject) noexcept;

    // 연 패키지를 열린 채 두고 범위를 끝낸다(창이 열렸다).
    void Keep() noexcept {
        active_ = false;
    }

private:
    EditorPackageSet& packages_;
    // id 순서다.
    Array<AssetId> before_;
    bool active_ = false;
};

} // namespace rocks
