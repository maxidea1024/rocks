#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <CurveAssets/ColorCurveSource.h>
#include <Material/SpecularProfileFormat.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Texture/Texture.h>

// specular profile 에셋이다(Docs/Design/LayeredSurface 12.3절, UE USpecularProfile —
// EN/Classes/Engine/SpecularProfile.h). Surface Slab 노드와 머티리얼 인스턴스가 Hard로 참조하고,
// 렌더러가 profile 표 행과 atlas slice를 만든다. 쿠킹 데이터는 필드 그대로다.
namespace rocks {

// 각도에 따라 반사에 곱하는 색이다. 무지갯빛 코팅이나 보는 방향마다 색이 도는 도장에 쓴다.
//
// 색 = viewColor(첫째 각도) × lightColor(둘째 각도)이고, texture가 있으면 두 곡선 대신
// texture(첫째, 둘째)를 쓴다. 어느 각도인지는 format이 정한다. 키가 없는 곡선은 흰색이다. 에디터의
// 새 에셋은 TrySetDefaultColors로 흰 키를 채워 보여 준다.
//
// 사용 예(코드에서 profile 만들기 — 비스듬히 보면 붉어진다):
//   REQUIRE(profile.TrySetDefaultColors());
//   profile.viewColor.g.Reset();
//   REQUIRE(profile.viewColor.g.TryAddKey(0.0f, 0.2f));
//   REQUIRE(profile.viewColor.g.TryAddKey(1.0f, 1.0f));
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_MATERIAL_API SpecularProfile final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SpecularProfile(Allocator& allocator) noexcept
        : viewColor(allocator), lightColor(allocator) {
    }

    // 두 곡선의 인라인 키를 흰색 직선으로 바꾼다. 커브 에셋 참조는 그대로 둔다. 오류: 할당
    // 실패(그때 곡선 내용은 정해지지 않는다).
    Result<void> TrySetDefaultColors() noexcept;

    ROCKS_PROPERTY(Edit, Category = "Specular Profile")
    SpecularProfileFormat format = SpecularProfileFormat::ViewLight;
    // 첫째 각도(NoV 또는 VoH)의 색 곡선이다. 가로 0–1이 코사인이다(UE ViewColor).
    ROCKS_PROPERTY(Edit, Category = "Specular Profile") ColorCurveSource viewColor;
    // 둘째 각도(NoL 또는 NoH)의 색 곡선이다(UE LightColor).
    ROCKS_PROPERTY(Edit, Category = "Specular Profile") ColorCurveSource lightColor;
    // 두 곡선 대신 쓰는 texture다. 가로가 첫째 각도, 세로가 둘째 각도다(UE Texture).
    ROCKS_PROPERTY(Edit, Category = "Specular Profile") ObjectRef<Texture> texture;
};

} // namespace rocks
