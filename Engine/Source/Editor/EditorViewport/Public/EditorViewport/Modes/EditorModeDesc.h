#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 편집 모드 등록 정보다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.4절). 이동 전용이다.
struct EditorModeDesc {
    // 고정 이름이다(예 "Terrain"). 관리자가 복사한다.
    StringView id{};
    // 콤보와 탭에 보이는 이름이다(보통 Loc). 콤보는 뒤에 "Mode"를 붙인다.
    Text displayName{};
    // 16 × 16 아이콘이다.
    ui::VectorImageKey icon{};
    // 이 모드를 켜는 명령의 id다. 사용자가 고친 단축키가 이 id로 저장되므로 바꾸지 않는다.
    Guid command{};
    // 목록 순서다. 작은 것이 먼저이고, 같으면 먼저 등록한 것이 먼저다. Selection은 늘 맨 앞이다.
    int32 order = 0;
    // 모드 객체를 만든다(처음 켤 때 한 번).
    Delegate<Result<UniquePtr<EditorMode>>(Allocator&)> make{};
    // 등록한 모듈의 코드 lease다(ModuleStartContext::Lease 사본).
    ModuleLease lease{};
};

} // namespace rocks::editor
