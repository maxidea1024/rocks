#pragma once

#include <Object/ObjectHandle.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

namespace rocks {

class World;

// 에디터 조명 유효성 판정 hook이다(Docs/Design/Ignis 11.3.1·14.6.8절). 구운 결과가 지금 편집 상태와
// 맞는지(입력 지문·관련 Static 광원)를 Ignis가 판정한다 — 지문 계산에 머티리얼 컴파일(Developer)이
// 필요하기 때문이다. 프로세스에 하나이고 에디터 데이터 빌드(ROCKS_WITH_EDITOR_DATA)에서만 쓴다.
// 등록부의 FindValidInstance·FindValidLight·FindValidVolume이 부른다. hook이 없으면 찾기와 같다.
//
// 함수는 게임 스레드에서 불리고 World 구조를 바꾸지 않는다.
//
// 사용 예(Ignis 에디터 시작 — IG3):
//   static IgnisValidity validity;
//   LightingValidityProvider* previous = SetLightingValidityProvider(&validity);
class LightingValidityProvider {
public:
    virtual ~LightingValidityProvider() = default;

    // component(굽기 키를 만든 컴포넌트)의 지금 지문이 entry와 같은지다.
    virtual bool IsInstanceValid(World& world, ObjectHandle component,
                                 const LightmapInstanceEntry& entry) noexcept = 0;

    // key 광원 결과가 유효한지다. lightComponent는 광원 컴포넌트이고, 관련 광원처럼 키만 알 때는
    // null이다(Ignis가 키 → 광원 컴포넌트 테이블을 둔다).
    virtual bool IsLightValid(World& world, ObjectHandle lightComponent, const LightBakeKey& key,
                              const LightBakeLightEntry& entry) noexcept = 0;

    // level 몫 볼륨 라이트맵이 유효한지다(포함된 Static 광원은 등록부가 IsLightValid로 따로
    // 묻는다).
    virtual bool IsVolumeValid(World& world, ObjectHandle level,
                               const VolumeLightmapEntry& entry) noexcept = 0;
};

// 프로세스 hook을 provider로 바꾸고 이전 값을 돌려준다(null이면 hook 없음). provider는 다시 바꿀
// 때까지 살아 있어야 한다. 게임 스레드 전용이다.
ROCKS_STATICLIGHTINGWORLD_API LightingValidityProvider*
SetLightingValidityProvider(LightingValidityProvider* provider) noexcept;

// 지금 hook이다(없으면 null).
ROCKS_STATICLIGHTINGWORLD_API LightingValidityProvider* GetLightingValidityProvider() noexcept;

} // namespace rocks
