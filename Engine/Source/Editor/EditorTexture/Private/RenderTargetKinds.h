#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

} // namespace rocks

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class ShellExtensions;

// render target 종류의 수다(2D·2D 배열·cube·volume).
inline constexpr usize RenderTargetKindCount = 4;

// index번째 종류의 타입이다(RenderTargetKindCount보다 작다).
TypeId RenderTargetKindType(usize index) noexcept;

// render target 에셋의 셸 등록이다(Docs/Design/RenderTargetTexture.ko.md 4.3절). 종류 넷을 묶는
// 추상 종류(함께 고를 때의 문맥 메뉴 — 8.1절)와, 종류 넷의 표시
// 이름·아이콘과 새 에셋 메뉴(Texture 묶음)를 올린다. 편집기와 썸네일은 텍스처 편집기의 것을 나눠
// 쓴다(TextureEditorRegistration). 소유 스레드 전용이다.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)renderTargets.Register(shell->AssetKinds(), shell->Extensions(),
//                                &shell->Notifications(), context.Lease());
//   renderTargets.Release();
class RenderTargetKinds final {
public:
    explicit RenderTargetKinds(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~RenderTargetKinds() noexcept {
        Release();
    }

    RenderTargetKinds(const RenderTargetKinds&) = delete;
    RenderTargetKinds& operator=(const RenderTargetKinds&) = delete;

    // 종류 넷을 올린다. extensions와 notifications(없어도 된다 — 만들기 실패를 로그로만 알린다)는
    // Release까지 산다. 오류: 두 번 AlreadyExists, 종류 등록의 오류(올린 것은 모두 놓는다).
    Result<void> Register(AssetKindRegistry& kinds, ShellExtensions& extensions,
                          EditorNotifications* notifications, const ModuleLease& lease) noexcept;
    void Release() noexcept;

private:
    Result<AssetId> Create(const AssetCreateArgs& args) noexcept;
    void NotifyCreateFailed(ErrorCode error) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    AssetKindToken baseKind_;
    AssetKindToken kinds_[RenderTargetKindCount];
};

// 메뉴로 만든 새 render target의 크기를 넣는다(UE factory 기본값 — 2D·배열·cube 256, volume 64,
// 배열은 층 하나). 명령 asset-new는 클래스 기본값(1×1)을 쓴다. 오류: render target이 아닌 객체
// TypeMismatch, 객체 접근의 오류.
Result<void> FillNewRenderTarget(ObjectRegistry& objects, const ObjectAccessContext& access,
                                 ObjectHandle object) noexcept;

} // namespace rocks::editor
