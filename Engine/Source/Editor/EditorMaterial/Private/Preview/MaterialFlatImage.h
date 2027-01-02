#pragma once

#include "../NodePreviews/MaterialNodeTextures.h"
#include "MaterialFlatAccess.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class MaterialBrush;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

// 평면 그림을 보일 수 없는 까닭이다.
enum class MaterialFlatProblem : uint8 {
    None,
    // 머티리얼이나 셰이더를 만들지 못했다.
    Material,
    // 텍스처를 읽지 못했다.
    Texture,
    // 읽는 파라미터 컬렉션이 없거나 쿠킹한 뒤 배치가 바뀌었다.
    ParameterCollection,
    // UI 렌더러가 그리지 못하는 머티리얼이다(UiMaterialLimit).
    TextureKind
};

// UI 머티리얼 에셋 하나를 UI 브러시로 만든다(Docs/Design/MaterialEditor 12.5c절 MED55). 새 판의
// 셰이더와 텍스처가 갖춰질 때까지 앞 그림을 남긴다.
//
// 사용 예(프레임마다):
//   (void)image.Show(asset);                       // 보일 에셋이 바뀔 때
//   if (image.Update()) { view.SetBrush(image.Brush()); }
//   image.ReleaseRetired();                        // 화면이 앞 브러시를 놓은 뒤
//
// 수명: renderer는 이 객체보다 오래 산다. 스레드: UI 스레드 전용이다.
class MaterialFlatImage final {
public:
    MaterialFlatImage(Allocator& allocator, SharedPtr<MaterialFlatAccess> materials,
                      SharedPtr<MaterialNodeTextureAccess> textures,
                      ui::UiRenderer& renderer) noexcept;
    ~MaterialFlatImage() noexcept;

    MaterialFlatImage(const MaterialFlatImage&) = delete;
    MaterialFlatImage& operator=(const MaterialFlatImage&) = delete;

    // 보일 에셋을 바꾼다(같으면 무동작). null이면 앞 그림과 자원을 모두 놓는다.
    void Show(AssetId asset) noexcept;

    // 한 프레임 진행한다. 그림이나 문제가 바뀌었으면 참이다.
    bool Update() noexcept;
    // 앞 브러시가 쓰던 텍스처를 놓는다. 그 브러시를 쥔 화면이 없어야 한다.
    void ReleaseRetired() noexcept;

    AssetId Asset() const noexcept {
        return asset_;
    }

    // 지금 그림이다(없으면 null).
    const SharedPtr<ui::MaterialBrush>& Brush() const noexcept {
        return brush_;
    }

    MaterialFlatProblem Problem() const noexcept {
        return problem_;
    }

    // 새 판을 보이지 못해 앞 그림이 남아 있다.
    bool IsOld() const noexcept {
        return isOld_ && brush_;
    }

    // 새 그림을 준비하는 중이다(앞 그림이 남아 있어도).
    bool IsWaiting() const noexcept {
        return problem_ == MaterialFlatProblem::None && (needsBrush_ || IsPreparing());
    }

    // 보일 그림도 문제도 아직 없다.
    bool IsPreparing() const noexcept {
        return !asset_.IsNull() && !brush_ && problem_ == MaterialFlatProblem::None;
    }

private:
    // 에셋을 잡는다. 장면 연결이 아직 없으면 다음 프레임에 다시 한다.
    void Hold() noexcept;
    // reading의 텍스처를 잡고 그 판을 준비한다. 앞 그림은 남는다.
    Result<void> BeginVersion(const MaterialFlatReading& reading) noexcept;
    // reading에 요청하지 못한 텍스처나 UI가 못 그리는 것이 있으면 그 까닭이다.
    MaterialFlatProblem ProblemOf(const MaterialFlatReading& reading) const noexcept;
    MaterialNodeTextureState TextureState() const noexcept;
    Result<void> MakeBrush(const MaterialFlatReading& reading) noexcept;
    // 그림 대신 problem을 보인다. 달라졌으면 참이다.
    bool Refuse(MaterialFlatProblem problem) noexcept;
    void DropTextures(Array<AssetId>& textures) noexcept;

    Allocator& allocator_;
    SharedPtr<MaterialFlatAccess> materials_;
    ui::UiRenderer& renderer_;
    MaterialNodeTextures textures_;
    AssetId asset_{};
    bool isHeld_ = false;
    // 에셋을 잡지 못했다. 다시 하지 않는다.
    bool isRefused_ = false;
    // 준비했거나 준비하는 판이다(없으면 0).
    uint64 version_ = 0;
    // version_이 읽는 텍스처다(칸 순서, null은 텍스처 없음).
    Array<AssetId> versionTextures_;
    // 지금 그림의 판이 version_보다 앞이면 그 판의 텍스처다.
    Array<AssetId> shownTextures_;
    // version_의 브러시를 만들어야 한다.
    bool needsBrush_ = false;
    // 지금 그림의 텍스처가 새 판으로 바뀌었다.
    bool isStale_ = false;
    bool isOld_ = false;
    SharedPtr<ui::MaterialBrush> brush_;
    MaterialFlatProblem problem_ = MaterialFlatProblem::None;
};

} // namespace rocks::editor
