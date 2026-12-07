#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Platform/CrashReporting.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks {

class Engine;
class HostSettings;
class Material;
class ModuleLoader;
class NamePool;

} // namespace rocks

namespace rocks::ui::gallery {

// 갤러리 UI 머티리얼이다(Programs/UiDemo/GalleryContent — Docs/Design/UiToolkit 41.15절 b7a).
enum class GalleryMaterial : uint32 {
    TimeGradient,
    Progress,
    RetainerRipple,
    Count
};

// 갤러리 콘텐츠 쿠킹을 읽어 UI 머티리얼을 만든다. 쿠킹 루트에서 Engine + EngineAssets 문맥을 띄워
// 머티리얼 셋과 엔진 기본 머티리얼을 읽고, 기본 머티리얼을 렌더러의 대체 머티리얼로 둔다.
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
//   materials.Load(context.Modules(), root.View(), renderer);
//   auto ripple = materials.MakeBrush(GalleryMaterial::RetainerRipple);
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
    // SetDefaultMaterial로 둔다. 오류: 설정·엔진 시작 실패, 머티리얼이 없거나 읽지 못함 NotFound,
    // 렌더러 등록 오류. 실패하면 원인을 Error로 남기고 엔진 문맥을 정리한다(조용히 대체하지 않는다
    // — 41.15절 개정 22 4항). 한 번만 부른다.
    Result<void> Load(ModuleLoader& modules, StringView root, UiRenderer& renderer) noexcept;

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

private:
    Result<const Material*> LoadMaterial(AssetId id) noexcept;
    // 기본 머티리얼 해제 → lease → 엔진 종료 → 설정 순으로 비우고 크래시 기록 단계를 되돌린다.
    void Release() noexcept;
    void RestoreRunPhase() const noexcept;

    Allocator& allocator_;
    UniquePtr<HostSettings> host_;
    UniquePtr<Engine> engine_;
    Array<AssetLease> leases_;
    const Material* materials_[static_cast<uint32>(GalleryMaterial::Count)] = {};
    UiRenderer* renderer_ = nullptr;
    UiMaterialId defaultMaterial_ = NoUiMaterial;
    bool loaded_ = false;
    // Load 전 호스트의 크래시 기록 단계다(엔진 Initialize·Shutdown이 바꾼다).
    platform::RunPhase hostPhase_ = platform::RunPhase::Running;
    const char* hostStage_ = nullptr;
    bool hostPhaseSaved_ = false;
};

// Material을 UI 머티리얼 desc로 옮긴다(WorldIntegration MaterialRenderCache의 RenderMaterialDesc와
// 같은 필드 규칙 — 41.15절 2항). 텍스처 칸은 모두 NoUiTexture다(쿠킹 텍스처는 UI로 오지 않는다 —
// 41.11절). textures는 desc보다 오래 살아야 한다. asset brush 단계에서 런타임으로 옮긴다(41.4절 b5
// 3항).
Result<void> MakeGalleryMaterialDesc(const Material& material, Array<UiTextureId>& textures,
                                     UiMaterialDesc& desc) noexcept;

} // namespace rocks::ui::gallery
