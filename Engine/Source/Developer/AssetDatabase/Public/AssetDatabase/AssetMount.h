#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 에셋 마운트 번호다(Docs/Design/AssetSystem 4.7절, 4.8절 1). `/Game`·`/Engine`은 고정이고
// 플러그인은 `ProjectLayout`이 이름 순서로 번호를 준다. 번호는 그 배치 안에서만 뜻이 있다 —
// 저장하지 않고, 다른 배치의 번호와 견주지 않는다.
//
// 사용 예:
//   for (usize index = 0; index < layout.MountCount(); ++index) {
//       const AssetMount mount = AssetMountAt(index);
//       if (layout.HasMount(mount)) { scan(layout.ContentDirectory(mount)); }
//   }
namespace rocks {

// 프로젝트 콘텐츠 마운트다(UE `/Game/` → 프로젝트 Content).
inline constexpr StringView GameMount = "/Game";
// 엔진 콘텐츠 마운트다(UE `/Engine/` → 엔진 Content — Docs/Design/AssetSystem 4.7절).
inline constexpr StringView EngineMount = "/Engine";
// 위 두 마운트의 비교 키(LogicalPath::Key의 첫 구성 요소)다.
inline constexpr StringView GameMountKey = "game";
inline constexpr StringView EngineMountKey = "engine";

enum class AssetMount : uint8 {
    Game = 0,
    Engine = 1,
    // 첫 플러그인 마운트다. 그 뒤 번호는 플러그인 이름 키 순서다.
    FirstPlugin = 2,
    // 이 배치에 없는 마운트다.
    None = 255
};

// 플러그인 마운트의 상한이다(번호가 None에 닿지 않는다).
inline constexpr usize MaxPluginMounts = 250;

// index번째 마운트다(index는 ProjectLayout::MountCount() 미만).
constexpr AssetMount AssetMountAt(usize index) noexcept {
    return static_cast<AssetMount>(index);
}

// 마운트의 번호(배열 index)다.
constexpr usize AssetMountIndex(AssetMount mount) noexcept {
    return static_cast<usize>(mount);
}

// 마운트의 소유자다(4.8절 4 — 잠금·삭제·원본 규칙이 이것으로 갈린다).
enum class AssetMountOwner : uint8 {
    Project, // `/Game`과 `<프로젝트>/Plugins`의 플러그인
    Engine   // `/Engine`과 `<엔진>/Plugins`의 플러그인
};

} // namespace rocks
