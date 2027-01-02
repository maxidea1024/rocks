#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialNodePreview.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <Object/AssetId.h>

#include "MaterialNodeTextureAccess.h"

namespace rocks {

class MaterialTranslationPrepared;

} // namespace rocks

namespace rocks::ui {

class MaterialBrush;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialNodePreviewBundles;
class MaterialNodeTextures;

// 메모리에서 만든 UI 머티리얼 하나가 그리는 동안 쥐는 것이다: 셰이더 묶음과 텍스처다. 노드
// 그림(MaterialNodePreviews)과 텍스처로 굽기(MaterialBakery)가 함께 쓴다.
//
// 사용 예:
//   MaterialNodeDrawing drawing(allocator, Move(preview));
//   auto held = drawing.Hold(prepared, {}, textures, bundles);
//   ... 프레임마다: bundles.StateOf(*drawing.preview.bundle)와 drawing.TextureState(textures)가
//       Ready가 될 때까지 기다린다 ...
//   auto brush = drawing.MakeBrush(allocator, renderer, textures, true);
//   drawing.Release(textures, bundles);   // 브러시를 놓은 뒤
//
// 스레드: UI 스레드 전용이다.
struct MaterialNodeDrawing {
    MaterialNodeDrawing(Allocator& allocator, MaterialNodePreview&& built) noexcept;

    MaterialNodeDrawing(const MaterialNodeDrawing&) = delete;
    MaterialNodeDrawing& operator=(const MaterialNodeDrawing&) = delete;

    // preview가 읽는 텍스처와 셰이더 묶음을 쥔다. preview는 IsReady이고 prepared로 만든 것이다.
    // added는 참조 표 뒤에 덧붙인 텍스처다(인스턴스가 고른 것 — BuildMaterialTextureTable의 순서).
    // 실패해도 Release를 부른다. 오류: 텍스처 통로의 오류, 할당 실패.
    Result<void> Hold(const MaterialTranslationPrepared& prepared, Span<const AssetId> added,
                      MaterialNodeTextures& held, MaterialNodePreviewBundles& bundles) noexcept;
    // 쥔 것을 모두 놓는다. 브러시가 텍스처를 쓰므로 먼저 놓는다. 여러 번 불러도 된다.
    void Release(MaterialNodeTextures& held, MaterialNodePreviewBundles& bundles) noexcept;

    // 쥔 텍스처가 모두 준비되었는가다. 하나라도 실패했으면 Failed다.
    MaterialNodeTextureState TextureState(const MaterialNodeTextures& held) const noexcept;
    // 이은 텍스처를 잃었는가다.
    bool LostTexture(const MaterialNodeTextures& held) const noexcept;
    // 지금 이은 텍스처로 그리는 브러시다. 오류: 렌더러의 오류, 할당 실패.
    Result<SharedPtr<ui::MaterialBrush>> MakeBrush(Allocator& allocator, ui::UiRenderer& renderer,
                                                   const MaterialNodeTextures& held,
                                                   bool freezeTime) const noexcept;

    MaterialNodePreview preview;
    // 참조 표의 텍스처 순서다. 이 그림이 읽지 않는 칸은 null이다.
    Array<AssetId> textures;
    // 참조 표의 컬렉션 순서다. values는 collectionValues를 가리킨다. 읽지 못한 칸은 비었다.
    Array<material::MaterialCollectionValues> collections;
    Array<Vec4> collectionValues;
    uint32 sparseVolumeTextureCount = 0;
    uint32 virtualTextureCount = 0;
    // 묶음 표에 올렸다.
    bool holdsBundle = false;

private:
    // 참조 표의 컬렉션마다 배치와 기본값을 옮긴다. 그림은 World 밖이라 기본값으로 그린다
    // (Docs/Design/MaterialSystem 9.10절).
    Result<void> FillCollections(const MaterialTranslationPrepared& prepared) noexcept;
};

} // namespace rocks::editor
