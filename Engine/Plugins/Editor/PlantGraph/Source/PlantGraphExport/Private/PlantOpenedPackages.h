#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <AssetDatabase/EditorPackageSet.h>

namespace rocks::plant {

// 여러 프레임에 나눠 도는 일이 연 패키지만 닫는다(Docs/Design/Foliage 21.7절). 처음과 끝만 견주면
// 그 사이에 편집기의 다른 부분이 연 것까지 닫는다.
//
// 사용 예:
//   if (auto begun = opened.BeginStep(); !begun) { ... }   // 단계마다
//   ... 패키지를 연다 ...
//   if (auto ended = opened.EndStep(); !ended) { ... }
//   if (auto closed = opened.CloseFrom(0); !closed) { ... }   // 모두 닫는다
//
// 스레드: packages의 소유 스레드다.
class PlantOpenedPackages {
public:
    PlantOpenedPackages(EditorPackageSet& packages, Allocator& allocator) noexcept
        : packages_(packages), before_(allocator), opened_(allocator) {
    }

    // BeginStep과 EndStep 사이에 열린 것이 이 일의 것이다. 오류: 할당 실패.
    Result<void> BeginStep() noexcept;
    Result<void> EndStep() noexcept;

    // 지금까지 연 것의 수다. CloseFrom에 넘긴다. 단계 안에서도 맞다.
    Result<usize> Mark() noexcept;

    // 연 차례로 mark번째부터 닫는다. 오류: DiscardOpened의 오류, 할당 실패.
    Result<void> CloseFrom(usize mark) noexcept;

    // 이 일이 열었고 아직 닫지 않은 것인지다. 지금 단계에서 연 것은 Mark나 EndStep 뒤에 안다.
    bool Contains(AssetId id) const noexcept {
        return opened_.Contains(id);
    }

private:
    // 단계 밖에서 열린 것은 이 일의 것이 아니므로 보지 않는다.
    Result<void> Track() noexcept;

    EditorPackageSet& packages_;
    Array<AssetId> before_;
    Array<AssetId> opened_;
    bool isInStep_ = false;
};

} // namespace rocks::plant
