#pragma once

#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class MenuRegistry;
class ShellAssetBrowsing;
class ShellExtensions;

// 고른 사운드 클립으로 임펄스 응답을 만든다(Docs/Design/AudioSystem 3.67.4절 — UE
// FAudioImpulseResponseExtension). Sound Clip의 문맥 메뉴에 "Create Impulse Response"를 둔다. 소유
// 스레드 전용이다.
//
// 사용 예:
//   ImpulseResponseCreation creation(allocator);
//   (void)creation.Register({.extensions = extensions, .menus = menus,
//                            .notifications = notifications}, lease);
//   ...
//   creation.Release();
class ImpulseResponseCreation {
public:
    // 등록을 놓을 때까지 산다.
    struct Shell {
        const ShellExtensions& extensions;
        MenuRegistry& menus;
        EditorNotifications& notifications;
    };

    // 문맥 메뉴 묶음의 이름이다(UE "Sound").
    static constexpr StringView MenuSection = "Sound";

    explicit ImpulseResponseCreation(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ImpulseResponseCreation(const ImpulseResponseCreation&) = delete;
    ImpulseResponseCreation& operator=(const ImpulseResponseCreation&) = delete;

    // 메뉴를 더한다. 오류: 두 번째 AlreadyExists, 메뉴 등록부의 오류(남는 등록이 없다).
    Result<void> Register(const Shell& shell, ModuleLease lease) noexcept;
    // 메뉴를 떼고 답을 기다리는 이름 짓기를 놓는다. 그 뒤에 이름을 확정하면 Cancelled다.
    void Release() noexcept;

    // 묶음 항목을 채운다. 오류: 문맥에 AssetContextMenuContext가 없으면 NotFound, 할당 실패.
    Result<void> FillMenu(ui::MenuBuilder& menu, const MenuFillContext& context) noexcept;

    // clips마다 "<이름>_IR"을 만든다. 하나이고 browsing이 있으면 이름을 짓게 하고, 그 밖에는 바로
    // 만들어 browsing에서 고른다. 실패는 알린다.
    void CreateFrom(Span<const AssetId> clips, ShellAssetBrowsing* browsing) noexcept;

    // args.path에 clip의 원본 PCM이 든 임펄스 응답을 만들어 저장한다. 실패는 로그와 알림으로
    // 남긴다. 오류: 등록하지 않음·닫힌 세션 NotReady, 원본이 없는 클립 NotFound, 클립이 아닌
    // 에셋 TypeMismatch, 원본 읽기와 만들기의 오류.
    Result<AssetId> Create(const AssetCreateArgs& args, AssetId clip) noexcept;

private:
    // detail은 알림의 둘째 줄이다.
    void NotifyFailed(AssetId clip, ErrorCode error, Text detail) noexcept;

    Allocator& allocator_;
    const ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    MenuOwnerToken menu_;
    // 답을 기다리는 이름 짓기다. 만드는 함수가 this를 잡으므로 등록을 풀 때 먼저 놓는다.
    AssetBrowsingToken naming_;
};

} // namespace rocks::editor
