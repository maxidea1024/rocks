#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Optional.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class NamePool;

// 복사한 spline을 OS 클립보드로 주고받는다(Docs/Design/Terrain 8.12.6절 — UE는
// FPlatformApplicationMisc::ClipboardCopy). 가진 사본은 없다: 붙일 때마다 클립보드를 읽는다.
//
// 사용 예:
//   if (clipboard.Write(copied, world.Objects().Names())) { ... }
//   if (Optional<TerrainSplineNetwork> pasted = clipboard.Read(names)) { ... }
//
// 창의 이벤트 스레드(편집기 UI 스레드) 전용이다.
class TerrainSplineClipboard final {
public:
    // platform의 함수가 null이면 클립보드가 없는 것으로 본다.
    explicit TerrainSplineClipboard(const ui::Platform& platform) noexcept : platform_(platform) {
    }

    // 클립보드에 spline의 글이 있는지다. 앞부분만 본다.
    bool HasSplines() const noexcept;

    // 넣지 못했으면 Error 로그와 거짓이다.
    bool Write(const TerrainSplineNetwork& network, NamePool& names) const noexcept;

    // 클립보드의 spline이다. 다른 것이 있으면 비어 있다. 잘못된 글이면 Error 로그와 함께 비어 있고,
    // 이을 수 없는 segment를 버렸으면 Warning을 남긴다.
    Optional<TerrainSplineNetwork> Read(NamePool& names) const noexcept;

private:
    ui::Platform platform_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
