#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Platform/CrashReporting.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <RenderBase/RenderLane.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiWindowHost/Text/UiFontSourceId.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

class Engine;
class HostSettings;
class Material;
class MaterialRenderCache;
class ModuleLoader;
class NamePool;
class TextureRenderCache;

} // namespace rocks

namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::ui {

class FontText;
class UiAssetBrushes;
class UiAssetFonts;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 갤러리 UI 머티리얼이다(Programs/UiDemo/GalleryContent — Docs/Design/UiToolkit 41.15절 b7a).
enum class GalleryMaterial : uint32 {
    TimeGradient,
    Progress,
    RetainerRipple,
    // LUT Noise(41.17절 — 내장 팩 noise 텍스처)다.
    Noise,
    Count
};

// GalleryMaterials::Tick이 렌더 lane 업로드를 기다릴지다. Uploads는 lane 표지로 업로드를 기다려
// 반복이 결정적으로 끝난다(SettleAssets). None은 기다리지 않고 받은 통지만 처리한다(배경 갱신).
enum class GalleryAssetWait : uint8 {
    None,
    Uploads
};

// 갤러리가 키로 쓰는 에셋이다(Docs/Design/UiToolkit 41.16절 10항 — 매니페스트 경로로 찾는다).
enum class GalleryAsset : uint32 {
    SampleTexture,
    ProgressMaterial,
    // 거리장 텍스처(T_UiGlassDrop — 유리 모양, UiToolkit 43.8절 16)다.
    GlassDropTexture,
    // 글꼴 셋을 조합한 글꼴(GalleryFont — Docs/Design/Font 14.7절)이다.
    Font,
    Count
};

// 갤러리 콘텐츠 쿠킹을 읽어 UI 머티리얼을 만들고 에셋 brush와 글꼴 에셋을 준다. 쿠킹 루트에서
// Engine + EngineAssets 문맥을 띄워 머티리얼 셋과 엔진 기본 머티리얼을 읽고, 기본 머티리얼을
// 렌더러의 대체 머티리얼로 둔다.
//
// 수명: 렌더러보다 짧고 갤러리 위젯(쥔 MaterialBrush)과 Names() pool로 만든 Registry보다 길다 —
// 갤러리 brush·Registry 해제 → 이 객체(기본 머티리얼 해제·엔진 종료) → 렌더러 순이다(41.15절
// 개정 22 4항). Load가 실패하면 그 자리에서 엔진 문맥을 정리해 쿠킹 없음과 같은 상태가 된다.
// 엔진 시작·종료가 바꾼 크래시 기록 단계(platform::SetRunPhase)는 호스트 값으로 되돌린다.
//
// 사용 예:
//   String root(allocator);
//   if (GalleryMaterials::FindCookedRoot(StringView(), root)) {
//       shaderHost.AttachCookedLibraries(allocator, root.View());   // lane 시작 전
//   }
//   GalleryMaterials materials(allocator);
//   materials.Load(context.Modules(), root.View(), renderer, lane, device);
//   auto ripple = materials.MakeBrush(GalleryMaterial::RetainerRipple);
//   windows.SetAssetResolver(materials.AssetResolver());   // 에셋 brush(41.16절 10항)
//   // 유휴 갱신에서 materials.Tick(GalleryAssetWait::None), 끝낼 때
//   windows.SetAssetResolver(nullptr)
class GalleryMaterials {
public:
    explicit GalleryMaterials(Allocator& allocator) noexcept;
    ~GalleryMaterials() noexcept;
    GalleryMaterials(const GalleryMaterials&) = delete;
    GalleryMaterials& operator=(const GalleryMaterials&) = delete;

    // 쿠킹 루트다: override가 있으면 그것, 없으면
    // `<엔진>/../Programs/UiDemo/GalleryContent/Saved/Cooked/<프로파일>`(Sandbox
    // FindTestContentCook과 같다). 매니페스트(CookedManifest.rman)가 있을 때만 참이다.
    static bool FindCookedRoot(StringView override, String& root) noexcept;

    // root의 머티리얼 셋과 엔진 기본 머티리얼을 읽고, 기본 머티리얼을 renderer에 등록해
    // SetDefaultMaterial로 둔다. 에셋 brush 해석기(텍스처·머티리얼 렌더 캐시와 UiAssetBrushes —
    // lane·device 위)와 글꼴 에셋 소스를 만들고 T_UiSample·T_UiGlassDrop·GalleryFont를 미리
    // 상주시킨다(41.16절 10항, Docs/Design/Font 14.7절). 오류:
    // 설정·엔진 시작 실패, 머티리얼·에셋이 없거나 읽지 못함 NotFound, 렌더러 등록 오류. 실패하면
    // 원인을 Error로 남기고 엔진 문맥을 정리한다(조용히 대체하지 않는다 — 41.15절 개정 22 4항). 한
    // 번만 부른다. lane·device는 이 객체보다 오래 산다.
    Result<void> Load(ModuleLoader& modules, StringView root, LaneUiRenderer& renderer,
                      render::RenderLane& lane, const graphics::Device& device) noexcept;

    bool IsLoaded() const noexcept {
        return loaded_;
    }

    // 머티리얼의 동적 brush를 만든다(호출마다 새 brush — 위젯마다 하나). 오류: 읽지 않음 NotReady,
    // MaterialBrush 생성 오류.
    Result<SharedPtr<MaterialBrush>> MakeBrush(GalleryMaterial which) noexcept;

    // 읽은 머티리얼이다(읽지 않았으면 null — self-test가 desc 사본을 만든다, 41.15절 b7b2 3항).
    const Material* Find(GalleryMaterial which) const noexcept;
    // renderer에 등록해 SetDefaultMaterial로 둔 기본 머티리얼 id다(읽지 않았으면 NoUiMaterial).
    UiMaterialId DefaultMaterial() const noexcept {
        return defaultMaterial_;
    }

    // 머티리얼 이름 pool이다(엔진 이름 pool — 갤러리 위젯 Registry가 같은 pool을 써야 트랙·파라미터
    // 이름을 찾는다, 41.15절 개정 22 3항). 읽지 않았으면 null이다.
    NamePool* Names() noexcept;

    // 에셋 brush 해석기다(읽지 않았으면 null). Application·UiWindowSet에 달고, 이 객체를 부수기
    // 전에 뗀다(UiAssetResolver 계약).
    UiAssetResolver* AssetResolver() noexcept;
    // 갤러리 에셋의 키다(읽지 않았으면 null 키).
    UiAssetKey AssetKey(GalleryAsset which) const noexcept;

    // 글꼴 에셋 소스를 text에 붙인다(Docs/Design/Font 14.7절). 그 뒤 FontSource()의 번호로 만든
    // FontTextShaper가 AssetKey(GalleryAsset::Font)를 푼다. 창 하나의 FontText에 한 번 붙이고,
    // 글꼴을 쓰는 화면을 없앤 뒤 DetachFonts로 뗀다. text가 먼저 부서지면 저절로 떨어지지만, 이
    // 객체를 부수거나 text를 다시 쓰려면 직접 뗀다. 오류: 읽지 않음 NotReady, 이미 붙임 Busy,
    // FontText::AddFontSource의 오류.
    //
    // 사용 예:
    //   if (auto attached = materials.AttachFonts(font); !attached) { ... }
    //   ROCKS_ON_SCOPE_EXIT { materials.DetachFonts(); };
    Result<void> AttachFonts(FontText& text) noexcept;
    // 붙인 FontText가 살아 있을 때만 부른다. 붙이지 않았으면 아무 일도 없다.
    void DetachFonts() noexcept;
    // 붙인 소스의 번호다(붙이지 않았으면 None).
    UiFontSourceId FontSource() const noexcept {
        return fontSource_;
    }
    // 글꼴 에셋 소스다(읽지 않았으면 null — self-test가 푼 글꼴을 본다).
    const UiAssetFonts* Fonts() const noexcept {
        return loaded_ ? fonts_.Get() : nullptr;
    }

    // 에셋 brush와 글꼴을 한 걸음 진행한다(41.16절 10항): 에셋 Pump → 글꼴 Update → lane 표지
    // 기다림(wait가 Uploads일 때만) → 통지 → 텍스처 캐시 → 머티리얼 캐시 → 해석기 Update → 준비
    // callback. 새로 준비된 글꼴은 다음 FontText::BeginFrame이 반영한다. 읽는 키가
    // 남았으면 참이다(유휴 대기를 줄인다). 읽지 않았으면 거짓이다. UI lane 통지를 모두 가져가는
    // 유일한 소비자다. 게임(UI) 스레드.
    bool Tick(GalleryAssetWait wait) noexcept;
    // Tick을 읽는 키가 없어질 때까지 되풀이한다(명시 상한 — 시간이 아니다). 상한을 넘겨도 읽는
    // 중이면 NotReady와 Error다(캡처·self-test가 조용히 반쯤 그리지 않게).
    Result<void> SettleAssets() noexcept;

    // key의 lease가 있고 Ready·Failed가 되면 Tick 안에서 run을 한 번 부른다(동적 머티리얼 줄이
    // 파라미터를 넣는 자리). 표지를 돌려준다 — run이 가리키는 쪽이 먼저 부서지면
    // CancelWhenAssetSettled로 지운다. 오류: 읽지 않음 NotReady, 빈 run InvalidArgument, 할당 실패.
    Result<uint64> WhenAssetSettled(UiAssetKey key, Delegate<void()>&& run) noexcept;
    void CancelWhenAssetSettled(uint64 token) noexcept;

private:
    struct SettledWait {
        uint64 token = 0;
        UiAssetKey key;
        Delegate<void()> run;
    };

    Result<const Material*> LoadMaterial(AssetId id) noexcept;
    // 캐시·해석기를 만들고 미리 읽을 에셋을 상주시킨다(Load의 마지막 단계).
    Result<void> StartAssetBrushes(LaneUiRenderer& renderer, render::RenderLane& lane,
                                   const graphics::Device& device) noexcept;
    // 준비된 키의 callback을 부른다(Tick 끝).
    void RunSettledWaits() noexcept;
    // 미리 상주시키는 에셋 하나를 읽어 쥔다.
    Result<void> KeepResident(GalleryAsset asset, TypeId type) noexcept;
    // 기본 머티리얼 해제 → lease → 엔진 종료 → 설정 순으로 비우고 크래시 기록 단계를 되돌린다.
    void Release() noexcept;
    void RestoreRunPhase() const noexcept;

    Allocator& allocator_;
    UniquePtr<HostSettings> host_;
    UniquePtr<Engine> engine_;
    Array<AssetLease> leases_;
    // 에셋 brush(41.16절 10항): 해석기 → 머티리얼 캐시 → 텍스처 캐시 순으로 닫는다.
    render::RenderLane* lane_ = nullptr;
    UniquePtr<TextureRenderCache> textureCache_;
    UniquePtr<MaterialRenderCache> materialCache_;
    UniquePtr<UiAssetBrushes> assetBrushes_;
    // 글꼴 에셋 소스와 그것을 붙인 FontText다.
    UniquePtr<UiAssetFonts> fonts_;
    FontText* fontText_ = nullptr;
    UiFontSourceId fontSource_ = UiFontSourceId::None;
    Array<render::RenderNotice> notices_;
    // Tick이 바꾼 새 판의 목록이다(할당을 다시 쓴다).
    Array<AssetId> changedTextures_;
    Array<RuntimeRenderTargetId> changedTargets_;
    AssetId assets_[static_cast<uint32>(GalleryAsset::Count)] = {};
    Array<SettledWait> settledWaits_;
    uint64 nextSettledToken_ = 1;
    const Material* materials_[static_cast<uint32>(GalleryMaterial::Count)] = {};
    UiRenderer* renderer_ = nullptr;
    UiMaterialId defaultMaterial_ = NoUiMaterial;
    bool loaded_ = false;
    // Load 전 호스트의 크래시 기록 단계다(엔진 Initialize·Shutdown이 바꾼다).
    platform::RunPhase hostPhase_ = platform::RunPhase::Running;
    const char* hostStage_ = nullptr;
    bool hostPhaseSaved_ = false;
};

// Material을 텍스처 칸이 모두 NoUiTexture인 UI 머티리얼 desc로 옮긴다(UiWorld MakeUiMaterialDesc에
// 칸 배열을 채워 넘긴다 — 41.16절 6항). textures는 desc보다 오래 살아야 한다.
Result<void> MakeGalleryMaterialDesc(const Material& material, Array<UiTextureId>& textures,
                                     UiMaterialDesc& desc) noexcept;

} // namespace rocks::ui::gallery
