#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <VirtualTextureEditor/VirtualTextureVolumeFit.h>

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace rocks::editor {

// 가상 텍스처 볼륨을 그 텍스처에 그리는 물체의 범위에 맞춘다(Docs/Design/VirtualTexture 9.1.1절, UE
// RuntimeVirtualTexture::SetBounds). 볼륨의 boundsAlignActor, snapBoundsToTerrain, expandBounds를
// 따른다. 속성 창의 Set Bounds와 지형의 Create Volumes가 쓴다.
//
// 아직 읽지 않은 메시의 크기는 packages에서 읽는다. World 객체를 빌리지 않은 자리에서 부른다.
//
// 사용 예:
//   editor::TransactionScope scope(history, "Set Bounds");
//   auto fit = VirtualTextureVolumeBounds::Set(world, packages, volume);
//   if (fit && fit.Value().problem != VirtualTextureVolumeProblem::None) { /* 까닭을 알린다 */ }
//
// 스레드: 편집 World의 게임 스레드 전용이다.
class ROCKS_VIRTUALTEXTUREEDITOR_API VirtualTextureVolumeBounds {
public:
    // volume(VirtualTextureVolumeComponent)이 있어야 할 자리를 구한다. 아무것도 바꾸지 않는다.
    // 맞출 수 없는 까닭은 problem이다. 오류: volume이 이 World의 볼륨이 아님, 할당 실패.
    static Result<VirtualTextureVolumeFit> Find(World& world, EditorPackageSet& packages,
                                                ObjectHandle volume) noexcept;

    // Find로 구한 자리에 놓는다. 편집으로 기록하므로 열린 Transaction이 있으면 실행 취소에
    // 들어간다. problem이 None이 아니거나 이미 그 자리면 쓰지 않는다. 오류: Find의 것, 편집
    // 쓰기의 것.
    static Result<VirtualTextureVolumeFit> Set(World& world, EditorPackageSet& packages,
                                               ObjectHandle volume) noexcept;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
