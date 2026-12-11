#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Brush.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::ui {

class UiAssetResolver;

// 해석기 생존 표지다(Docs/Design/UiToolkit 41.16절 2항 — 41.12절 6항 UiRendererLifetime과 같은
// 꼴). 해석기가 SharedPtr로 쥐고 lease가 WeakPtr로 본다. 내용은 없다.
struct UiAssetResolverLifetime {};

// 에셋 읽기 상태다.
enum class UiAssetStatus : uint8 {
    // 읽는 중이다(그리지 않는다).
    Loading,
    // UI id가 있다.
    Ready,
    // 읽지 못했다(UiAssetState::error가 원인 — 해석기가 Warning을 남겼다).
    Failed,
};

// 에셋 종류다(Ready 전에는 모를 수 있다).
enum class UiAssetKind : uint8 {
    Unknown,
    Texture,
    Material,
};

// 텍스처 에셋의 거리장 메타다(Docs/Design/UiToolkit 43.8절 16 — 텍스처 모듈의
// TextureDistanceFieldMeta를 UI 값으로 옮긴 것). spread가 0이면 거리장이 아니다. 거리장이면
// 텍스처는 R16Float 부호 거리(texel 단위, 안쪽 음수)이고, 크기는 contentSize + 2·spread, 원래
// 그림은 둘레 spread texel을 뺀 안쪽이다. 예: GlassSurface::SetShapeAsset이 유리 모양 uv를 잇는다.
struct UiAssetDistanceField {
    uint32 spread = 0;
    Vec2 contentSize{};

    bool IsDistanceField() const noexcept {
        return spread != 0;
    }

    friend bool operator==(const UiAssetDistanceField&,
                           const UiAssetDistanceField&) noexcept = default;
};

// 키 하나의 지금 상태다(UiAssetResolver::Find).
struct UiAssetState {
    UiAssetStatus status = UiAssetStatus::Loading;
    UiAssetKind kind = UiAssetKind::Unknown;
    // Ready 텍스처의 UI id다(그 밖 NoUiTexture).
    UiTextureId texture = NoUiTexture;
    // Ready 머티리얼의 UI id다(그 밖 NoUiMaterial).
    UiMaterialId material = NoUiMaterial;
    // Ready 텍스처의 논리 크기다(머티리얼과 그 밖은 0). 거리장이면 여백을 더한 크기다.
    Vec2 size{};
    // Ready 텍스처의 거리장 메타다(거리장이 아니거나 그 밖은 spread 0).
    UiAssetDistanceField distanceField{};
    // Failed의 원인이다(그 밖 None).
    ErrorCode error = ErrorCode::None;
};

// 에셋 사용 lease다(UiAssetResolver::Acquire). 이동 전용 RAII이고, 마지막 lease가 풀리면
// 해석기가 그 키의 GPU 자원과 에셋 lease를 놓는다. 해석기가 먼저 부서졌거나 Shutdown했으면 소멸·
// Release가 무동작이다(생존 표지). 스레드: 게임 lane.
//
// 사용 예:
//   auto lease = resolver.Acquire(key);
//   if (lease && lease.Value().Find().status == ui::UiAssetStatus::Ready) { ... }
class ROCKS_UIFRAMEWORK_API UiAssetLease {
public:
    UiAssetLease() noexcept = default;
    ~UiAssetLease() noexcept;
    UiAssetLease(UiAssetLease&& other) noexcept;
    UiAssetLease& operator=(UiAssetLease&& other) noexcept;
    UiAssetLease(const UiAssetLease&) = delete;
    UiAssetLease& operator=(const UiAssetLease&) = delete;

    // 키를 쥐고 있는지다(빈 lease·Release 뒤 거짓 — 해석기가 죽은 lease도 참이다).
    bool IsHeld() const noexcept {
        return resolver_ != nullptr;
    }

    // 해석기가 아직 살아 있는지다(Shutdown·소멸 뒤 거짓).
    bool IsResolverAlive() const noexcept;

    UiAssetKey Key() const noexcept {
        return key_;
    }

    // 이 lease를 준 해석기다(빈 lease는 null — 살아 있는지는 IsResolverAlive로 본다).
    UiAssetResolver* Resolver() const noexcept {
        return resolver_;
    }

    // 쥔 키의 상태다. 빈 lease는 Failed(NotFound), 해석기가 죽었으면 Failed(Destroyed)다.
    UiAssetState Find() const noexcept;

    // 지금 놓는다(빈 lease는 무동작).
    void Release() noexcept;

private:
    friend class UiAssetResolver;

    UiAssetLease(UiAssetResolver& resolver, WeakPtr<UiAssetResolverLifetime> lifetime,
                 UiAssetKey key) noexcept;

    UiAssetResolver* resolver_ = nullptr;
    WeakPtr<UiAssetResolverLifetime> lifetime_;
    UiAssetKey key_;
};

// UI 에셋 해석 계약이다(Docs/Design/UiToolkit 41.16절 2항 — UE Slate RHI 자원 관리자가 brush의
// ResourceObject를 렌더 자원으로 찾는 자리). 키(텍스처·머티리얼 에셋)를 렌더러 id로 풀고, lease로
// 사용을 센다. 구현은 UiWorld UiAssetBrushes이고, 시험은 가짜 구현을 쓴다.
//
// 다는 곳: Application::SetAssetResolver·UiWindowSet::SetAssetResolver가 UiHostServices에 넣고,
// Image가 host.AssetResolver()로 lease를 얻는다. Revision이 바뀌면 Application이 다음
// PrepareLayout 앞에서 전체를 다시 측정한다(3항).
//
// 구현 계약:
// - OnAcquire(key)는 그 키의 사용 수를 하나 올린다(첫 사용이면 읽기를 시작 — 비동기).
//   OnRelease(key)는 하나 내리고, 0이 되면 자원을 놓는다.
// - Find는 사용 수가 0인 키에 Failed(NotFound)를 준다.
// - 상태·id가 바뀌면 Revision을 올린다(줄지 않는다). 호스트 Update 한 번에 많아야 한 번 올린다 —
//   오를 때마다 붙은 Application이 트리 전체를 다시 스타일·측정한다(41.16절 3항 비용 한계).
// - Shutdown·소멸자는 자원을 놓기 **전에** ShutdownLifetime을 부른다(그 사이 풀리는 lease가 반쯤
//   부서진 객체의 OnRelease를 부르지 않게).
// - 호스트는 해석기를 부수기 전에 모든 Application에서 null로 뗀다. 붙은 Application이 남은 채
//   부서지면 해제 후 사용 대신 Fatal로 멈춘다(계약 위반).
// 수명: 이 객체는 lease를 받은 요소보다 먼저 부서져도 된다(생존 표지). 스레드: 게임 lane.
class ROCKS_UIFRAMEWORK_API UiAssetResolver {
public:
    explicit UiAssetResolver(Allocator& allocator) noexcept;
    virtual ~UiAssetResolver() noexcept;
    UiAssetResolver(const UiAssetResolver&) = delete;
    UiAssetResolver& operator=(const UiAssetResolver&) = delete;

    // 키 사용을 알리고 lease를 준다. 첫 사용이 읽기를 시작한다(비동기 — 상태는 Find로 본다).
    // 오류: null 키 InvalidArgument, ShutdownLifetime 뒤 Destroyed, 할당 실패(생존 표지·구현 표)는
    // 그 오류.
    Result<UiAssetLease> Acquire(UiAssetKey key) noexcept;

    // 키의 지금 상태다. lease가 없는 키는 Failed(NotFound), ShutdownLifetime 뒤에는
    // Failed(Destroyed)다.
    virtual UiAssetState Find(UiAssetKey key) const noexcept = 0;

    // Ready 머티리얼 에셋으로 새 동적 인스턴스를 만든다(UE UImage::GetDynamicMaterial의 MID).
    // 오류: lease가 없으면 NotFound, Loading이면 NotReady, 머티리얼이 아니거나 Failed면
    // InvalidArgument(UE는 null — 실패를 드러낸다), ShutdownLifetime 뒤 Destroyed, 만들기 오류.
    // 수명: 인스턴스는 lease를 살리지 않는다(UE MID는 GC로 부모·텍스처를 살린다). 인스턴스를 쥔
    // 쪽은 같은 키의 lease를 함께 쥐고, lease보다 먼저 인스턴스를 놓는다. lease가 먼저 풀리면 칸
    // 텍스처 id가 해제되어 렌더러의 텍스처 대체 경로로 그려진다(Image는 이 순서를 지킨다).
    virtual Result<SharedPtr<MaterialBrush>> CreateDynamicMaterial(UiAssetKey key) noexcept = 0;

    // 어느 키든 상태·id가 바뀌면 오른다(줄지 않는다).
    virtual uint64 Revision() const noexcept = 0;

    // ShutdownLifetime을 불렀는지다.
    bool IsShutDown() const noexcept {
        return shutDown_;
    }

    // 이 해석기를 단 Application 수다(Application::SetAssetResolver가 센다 — 시험·진단).
    uint32 AttachedHostCount() const noexcept {
        return attachedHosts_;
    }

protected:
    // 키 사용 수를 하나 올린다(Acquire가 null 키·종료를 거른 뒤 부른다).
    virtual Result<void> OnAcquire(UiAssetKey key) noexcept = 0;
    // 키 사용 수를 하나 내린다(살아 있는 lease가 놓일 때만 온다).
    virtual void OnRelease(UiAssetKey key) noexcept = 0;
    // 생존 표지를 놓는다 — 남은 lease는 무동작이 되고 이후 Acquire는 Destroyed다. 구현의
    // Shutdown·소멸자가 자원을 놓기 전에 부른다.
    void ShutdownLifetime() noexcept;

private:
    friend class UiAssetLease;
    friend class Application;

    Allocator* allocator_ = nullptr;
    SharedPtr<UiAssetResolverLifetime> lifetime_;
    uint32 attachedHosts_ = 0;
    bool shutDown_ = false;
};

} // namespace rocks::ui
