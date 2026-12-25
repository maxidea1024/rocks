#pragma once

#include "MaterialFlatImage.h"
#include "MaterialFlatToolBar.h"
#include "MaterialFlatView.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class MaterialEditorPreferences;

// 평면 화면이 쓰는 서비스다. renderer가 없으면 평면 화면도 없다.
struct MaterialFlatServices {
    SharedPtr<MaterialFlatAccess> materials{};
    SharedPtr<MaterialNodeTextureAccess> textures{};
    ui::UiRenderer* renderer = nullptr;
    // 보기 메뉴의 Settings다. 비면 그 줄이 없다.
    Delegate<void()> openSettings{};
    // 시간에 따라 달라지는 머티리얼을 이어 그리는가다(원격 화면이면 끈다).
    bool isRealtime = true;

    bool CanDraw() const noexcept {
        return materials && textures && renderer != nullptr;
    }
};

// 배율 글이 도로 흐려지는 시간(초)이다.
inline constexpr double MaterialFlatFadeSeconds = 1.0;

// UI 도메인 머티리얼의 미리보기다(Docs/Design/MaterialEditor 12.5c절 — UE
// SMaterialEditorUIPreviewViewport). 그림(MaterialFlatImage), 화면(MaterialFlatView),
// 툴바(MaterialFlatToolBar)와 설정을 잇는다. View와 ToolBar는
// EditorPreviewViewport::SetReplacement에 넘긴다.
//
// 사용 예:
//   auto flat = MaterialFlatPreview::Create(allocator, shaper, preferences, Move(services));
//   (void)viewport.SetReplacement(flat.Value()->View(), flat.Value()->ToolBar());
//   flat.Value()->Show(asset);
//   flat.Value()->Update(seconds);    // 프레임마다, UI를 그리기 전에
//   flat.Value()->Release();
//
// 수명: preferences와 services의 renderer는 Release까지 산다. 메뉴와 부품은 이 객체를 약하게
// 잡는다. 스레드: UI 스레드 전용이다.
class MaterialFlatPreview final {
public:
    // 처음 크기, 배경 종류, 경계선은 preferences의 지금 값이다. 오류: services로 그릴 수 없음
    // InvalidArgument, 할당 실패.
    static Result<SharedPtr<MaterialFlatPreview>> Create(Allocator& allocator,
                                                         const SharedPtr<ui::TextShaper>& shaper,
                                                         MaterialEditorPreferences& preferences,
                                                         MaterialFlatServices&& services) noexcept;

    MaterialFlatPreview(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                        MaterialEditorPreferences& preferences,
                        MaterialFlatServices&& services) noexcept;
    ~MaterialFlatPreview() noexcept;

    MaterialFlatPreview(const MaterialFlatPreview&) = delete;
    MaterialFlatPreview& operator=(const MaterialFlatPreview&) = delete;

    void Release() noexcept;

    const SharedPtr<MaterialFlatView>& View() const noexcept {
        return view_;
    }

    const MaterialFlatToolBar& ToolBar() const noexcept {
        return toolBar_;
    }

    // 보일 에셋이다. null이면 자원을 놓는다. Update처럼 UI를 그리기 전에 부른다.
    void Show(AssetId asset) noexcept;
    void Update(double seconds) noexcept;
    // 다음 프레임이 필요한가다.
    bool NeedsFrames() const noexcept;

    const MaterialFlatImage* Image() const noexcept {
        return image_.Get();
    }

    const MaterialFlatLayout& Layout() const noexcept {
        return view_->Layout();
    }

    const MaterialFlatLook& Look() const noexcept {
        return look_;
    }

    IntVec2 ImageSize() const noexcept {
        return Layout().ImageSize();
    }

    // 이 창에만 남는다. 범위를 넘으면 자른다.
    void SetImageSize(IntVec2 size) noexcept;
    // 배경 종류와 경계선이다. 다음에 여는 창의 처음 값으로도 저장한다.
    void SetBackground(MaterialPreviewBackground background) noexcept;
    void ShowBorder(bool isShown) noexcept;
    // 배경 종류와 경계선을 저장하지 않고 이 창에만 보인다.
    void ShowLook(MaterialPreviewBackground background, bool showsBorder) noexcept;
    void ZoomToActual() noexcept;
    // 배율 글의 불투명도다. 휠을 돌리면 1이 되었다가 0.5로 돌아간다.
    float ZoomTextOpacity() const noexcept;

    bool CanOpenSettings() const noexcept {
        return services_.openSettings.IsBound();
    }

    void OpenSettings() noexcept;

private:
    Result<void> Build(const SharedPtr<MaterialFlatPreview>& self) noexcept;
    Result<SharedPtr<ui::Element>>
    MakeContextMenu(const SharedPtr<MaterialFlatPreview>& self) noexcept;
    // 색과 바둑판은 설정의 지금 값, 배경 종류와 경계선은 이 창의 값이다.
    void UpdateLook() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    // Release 뒤에는 null이다.
    MaterialEditorPreferences* preferences_ = nullptr;
    MaterialFlatServices services_;
    // Release가 비운다.
    UniquePtr<MaterialFlatImage> image_;
    SharedPtr<MaterialFlatView> view_;
    MaterialFlatToolBar toolBar_;
    MaterialFlatLook look_{};
    // 마지막으로 배율을 바꾸려 한 뒤 흐른 시간(초)이다.
    double fadeSeconds_ = MaterialFlatFadeSeconds;
};

} // namespace rocks::editor
