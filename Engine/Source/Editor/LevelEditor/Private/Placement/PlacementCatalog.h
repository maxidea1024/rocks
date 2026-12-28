#pragma once

#include "PlacementAsset.h"
#include "PlacementCategory.h"
#include "PlacementItem.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Result.h>

namespace rocks {

class TypeLease;
class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

// 배치 목록이다(Docs/Design/RocksStrata STD184·36.3절 14 — UE
// FPlacementModeModule의 분류 항목). 분류마다 UE 항목 순서의 Rocks 타입 이름 표를 갖고, 열 때 타입
// 등록부에서 찾는다. 고를 수 없는 이름(등록되지 않음·Actor 파생이 아님·Abstract·Deprecated·
// NotPlaceable)은 빼고 남긴 이름 집합(자기 것 또는 받은 것) 수명 동안 이름마다 한 번 Info를 남긴다.
// Volumes는 `Volume` 파생과 VirtualTextureVolume(36.3절 26), All은 Actor 파생 가운데 고를 수 있고
// HiddenInPicker가 아닌 것이다(표시 이름 순). Shapes는 기본 도형 다섯(StaticMeshActor +
// `/Engine/BasicShapes/<이름>` — 36.3절 24 STD230, 에셋은 놓을 때 찾는다)이고, Recent의 `/`로
// 시작하는 이름은 그 도형 경로, `asset:`으로 시작하는 이름은 끌어 놓은 에셋이다(36.3절 25).
// 메뉴(PA3)와 Place Actors 패널(PA5)이 같은 목록을 쓴다.
//
// 사용 예(메뉴 하위 묶음):
//   PlacementCatalog catalog(allocator, types);
//   Array<PlacementItem> items(allocator);
//   if (catalog.Collect(PlacementCategory::Lights, {}, items) && !items.IsEmpty()) { ... }
//
// 수명: types는 이 객체보다 오래 산다. 소유 스레드 전용이고, 그 스레드는 types를 만든 스레드와
// 같아야 한다(ListTypeVersions — 편집기 UI 스레드).
class PlacementCatalog final {
public:
    PlacementCatalog(Allocator& allocator, TypeRegistry& types) noexcept;
    // leftOut은 Info를 남긴 이름 집합이다(이 객체보다 오래 산다 — 메뉴를 열 때마다 만드는 목록이
    // 모듈 수명 집합을 함께 써서 같은 이름을 되풀이해 알리지 않는다, 36.3절 17). 더하는 이름은
    // allocator로 만든다.
    PlacementCatalog(Allocator& allocator, TypeRegistry& types, Array<String>& leftOut) noexcept;

    PlacementCatalog(const PlacementCatalog&) = delete;
    PlacementCatalog& operator=(const PlacementCatalog&) = delete;

    // Recent의 에셋 항목을 찾는 길을 단다. 달지 않으면 에셋 항목은 빠진다(Info).
    void SetAssetFinder(PlacementAssetFinder&& finder) noexcept {
        assetFinder_ = Move(finder);
    }

    // category의 항목으로 out을 덮어쓴다. recent는 Recent 분류의 이름 순서다(다른 분류는 보지
    // 않는다 — 부르는 동안만 읽는다). 항목이 없는 분류는 빈 목록이다(하위 메뉴를 두지 않는다).
    // 오류: 할당 실패, 등록부 오류(종료 뒤 ShuttingDown, 등록부를 만든 스레드가 아님 WrongThread
    // 등 — 이름을 찾지 못함·빈 이름은 오류가 아니라 빠짐이다). 실패하면 out에는 그때까지 더한
    // 항목이 남는다(부르는 쪽은 버린다).
    Result<void> Collect(PlacementCategory category, Span<const StringView> recent,
                         Array<PlacementItem>& out) noexcept;

    // 표가 있는 분류의 타입 이름 표다(UE 항목 순서). Recent·Shapes(도형 표)·Volumes·All은 빈 표다.
    static Span<const StringView> CategoryTable(PlacementCategory category) noexcept;

private:
    // name 타입을 고를 수 있으면 out 끝에 더한다(아니면 Info 한 번 — 36.3절 14).
    Result<void> AppendNamed(StringView name, Array<PlacementItem>& out) noexcept;
    // path 기본 도형 항목(StaticMeshActor + 도형 경로)을 out 끝에 더한다(36.3절 24 — 표에 없는
    // 경로는 그 경로로, StaticMeshActor를 고를 수 없으면 그 타입 이름으로 Info 한 번 뒤 빠짐).
    Result<void> AppendShape(StringView path, Array<PlacementItem>& out) noexcept;
    // name(`asset:<id>`)의 에셋 항목을 out 끝에 더한다(36.3절 25 — 지워졌거나 놓을 수 없는 에셋은
    // Info 한 번 뒤 빠짐).
    Result<void> AppendAsset(StringView name, Array<PlacementItem>& out) noexcept;
    // base 파생 가운데 고를 수 있고 HiddenInPicker가 아닌 타입을 더하고, out 전체를 표시 이름
    // 순으로 줄 세운다.
    Result<void> AppendDerived(TypeId base, Array<PlacementItem>& out) noexcept;
    Result<void> Append(const TypeLease& lease, Array<PlacementItem>& out) noexcept;
    // name을 처음 빼는지다(처음이면 기록한다 — 할당 실패면 참으로 본다).
    bool NoteLeftOut(StringView name) noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    PlacementAssetFinder assetFinder_{};
    // 자기 남긴 이름 집합이다(집합을 받지 않은 생성자).
    Array<String> ownLeftOut_;
    // Info를 남긴 이름이다(이름마다 한 번 — 자기 집합 또는 받은 집합).
    Array<String>& leftOut_;
};

} // namespace rocks::editor
