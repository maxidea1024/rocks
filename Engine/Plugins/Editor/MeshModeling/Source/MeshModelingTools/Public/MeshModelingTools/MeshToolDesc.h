#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <MeshModelingTools/MeshTool.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

class MeshToolHost;

// 메시 도구 등록 정보다(Docs/Design/MeshModeling 2.2절 — UE UInteractiveToolBuilder와 도구 명령).
// 이동 전용이다.
struct MeshToolDesc {
    // 고정 이름이다(예 "Smooth"). 등록부가 복사한다.
    StringView id{};
    // Toolbox에 보이는 이름과 도움말이다(보통 Loc).
    Text displayName{};
    Text toolTip{};
    ui::VectorImageKey icon{};
    // Toolbox의 묶음이다(예 "Deform"). 등록부가 복사한다.
    StringView group{};
    // 묶음 안의 순서다. 작은 것이 먼저이고, 같으면 먼저 등록한 것이 먼저다.
    int32 order = 0;
    // 설정 class다. 켤 때마다 이 class의 객체를 하나 만들고 지난번 값을 채운다. class는 Transient로
    // 선언한다(에셋에 저장되지 않고 에셋을 고친 것으로도 세지 않는다). 0이면 설정이 없다.
    TypeId settings{};
    // 지금 켤 수 있는가다. 비면 늘 켤 수 있다. 단추가 물을 때도 불리므로 빠르고 부수 효과가 없다.
    Delegate<bool(const MeshToolHost&)> canStart{};
    // 도구 객체를 만든다(켤 때마다).
    Delegate<Result<UniquePtr<MeshTool>>(Allocator&)> make{};
    // 등록한 모듈의 코드 lease다(ModuleStartContext::Lease 사본).
    ModuleLease lease{};
};

} // namespace rocks::editor
