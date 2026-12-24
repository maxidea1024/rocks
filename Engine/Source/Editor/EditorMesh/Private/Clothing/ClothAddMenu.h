#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class ActionButton;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ClothingState;
class EditorAssetSession;
class ShellAssetBrowsing;

// Clothing Data 머리의 "Add Clothing" 단추다(Docs/Design/MeshEditor 15.4절 2 — UE
// SClothAssetSelector OnGenerateSkeletalMeshPickerForClothCopy). 누르면 스킨 메시 목록이 열리고,
// 하나를 고르면 그 메시의 천을 모두 복사하고 메뉴를 닫는다. 소유 스레드 전용이다.
//
// 사용 예:
//   ClothAddMenu add(allocator, {.state = state, .shaper = shaper, .assets = assets,
//                                .browsing = browsing});
//   auto button = add.MakeButton(*this);
//   add.Sync();      // 상태가 바뀔 때마다
//   add.Release();   // 문서를 닫기 전
class ClothAddMenu final {
public:
    // assets와 browsing은 Release까지 산다. 둘 가운데 하나라도 없으면 단추가 꺼져 있다.
    struct Args {
        SharedPtr<ClothingState> state{};
        SharedPtr<ui::TextShaper> shaper{};
        EditorAssetSession* assets = nullptr;
        ShellAssetBrowsing* browsing = nullptr;
    };

    ClothAddMenu(Allocator& allocator, Args&& args) noexcept;
    ~ClothAddMenu() noexcept;

    ClothAddMenu(const ClothAddMenu&) = delete;
    ClothAddMenu& operator=(const ClothAddMenu&) = delete;

    // 단추를 만든다. owner는 메뉴의 창과 초점을 찾는 요소이고 Release까지 산다. 오류: 두 번
    // AlreadyExists, 할당·셰이핑의 오류.
    Result<SharedPtr<ui::ActionButton>> MakeButton(const ui::Element& owner) noexcept;
    // 단추의 켜짐을 지금 상태에 맞춘다.
    void Sync() noexcept;
    // 열린 메뉴를 닫고 재료를 놓는다.
    void Release() noexcept;

    ui::ActionButton* Button() const noexcept {
        return button_.Get();
    }

private:
    bool CanOpen() const noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakePicker(uint64 opened, Delegate<void()>&& close) noexcept;
    // 고른 메시를 열어 천을 복사한다. 실패는 로그와 알림으로 알린다.
    void Copy(AssetId asset) noexcept;
    Result<ObjectHandle> OpenMesh(AssetId asset) noexcept;

    Allocator& allocator_;
    Args args_;
    const ui::Element* owner_ = nullptr;
    SharedPtr<ui::ActionButton> button_;
    // 메뉴를 연 번호다. 한 번 고르면 올라, 같은 메뉴의 다음 고름(두 번 누르기·Enter)을 무시한다.
    uint64 opened_ = 0;
};

} // namespace rocks::editor
