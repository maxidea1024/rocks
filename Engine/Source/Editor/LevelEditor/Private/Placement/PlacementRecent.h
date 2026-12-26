#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 최근 배치 목록의 상한이다(UE FPlacementModeModule RecentlyPlaced 20개).
inline constexpr usize PlacementRecentMax = 20;
// 메뉴 Recent 묶음에 보이는 수다(UE AddQuickMenu Recent 5개 — PA3).
inline constexpr usize PlacementRecentVisible = 5;

// 최근 배치한 타입 이름 목록이다(Docs/Design/RocksStrata 36.3절 15 — UE
// FPlacementModeModule::AddToRecentlyPlaced). 앞이 최근이다. 이름은 타입 도구 이름, 기본 도형 경로,
// 에셋 id 이름(PlacementAsset.h) 가운데 하나이고 비교는 ASCII 대소문자 무시다(도구 이름 규칙과
// 같다). 설정 읽기·쓰기는 PlacementPreferences 몫이다.
//
// 사용 예:
//   PlacementRecent recent(allocator);
//   (void)recent.Assign(loadedNames);                 // Span<const StringView>
//   Array<StringView> names(allocator);
//   if (recent.Push("PointLight") && recent.Names(names)) {
//       (void)preferences.SetRecent(names.View());
//   }
//
// 수명: 이름은 이 객체가 복사해 가진다. Names의 view는 다음 Assign·Push까지 쓴다.
class PlacementRecent final {
public:
    explicit PlacementRecent(Allocator& allocator) noexcept;

    PlacementRecent(const PlacementRecent&) = delete;
    PlacementRecent& operator=(const PlacementRecent&) = delete;

    // names로 바꾼다(설정에서 읽은 순서). 빈 이름·앞과 겹치는 이름은 빼고, 상한을 넘으면 뒤를
    // 버린다(뺀 것이 있으면 그 수로 Info 하나). 오류: 할당 실패(목록은 비운다).
    Result<void> Assign(Span<const StringView> names) noexcept;
    // name을 맨 앞에 넣는다. 이미 있으면 그 항목을 name 철자로 바꿔 앞으로 옮기고, 상한을 넘으면
    // 끝을 버린다. 오류: 빈 이름
    // InvalidArgument, 할당 실패(목록은 그대로).
    Result<void> Push(StringView name) noexcept;

    usize Count() const noexcept {
        return names_.Size();
    }

    // 모든 이름의 view다(앞이 최근).
    Result<void> Names(Array<StringView>& out) const noexcept;

private:
    Array<String> names_;
};

} // namespace rocks::editor
