#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>

namespace rocks {

class LightingValidityTable;
class World;
struct LightBakeInstanceQuery;

// 에디터 조명 유효성 판정 hook이다(Docs/Design/Ignis 11.3.1·14.9.10절). 구운 결과가 지금 편집
// 상태와 맞는지를 Ignis가 판정한다 — 지문의 재료(메시 원본·조명 자료의 EditorOnly 칸)를 에디터
// 패키지에서 읽어야 하기 때문이다. 프로세스에 하나이고 에디터 데이터가 있는
// 빌드에서만 쓴다. 등록부의 FindValid…와 UpdateValidity가 부른다. hook이 없으면 찾기와 같다.
//
// World 상태(광원 키 테이블·광원 답 기억)는 등록부가 갖고 hook은 갖지 않는다(결정 IGD65). 함수는
// 게임 스레드에서 불리고 World 구조를 바꾸지 않으며 에셋을 읽어 들이지 않는다(모르면 적어 두고
// "유효"로 답한다).
//
// 사용 예(편집기 셸):
//   IgnisValidityProvider provider(packages);
//   LightingValidityProvider* previous = SetLightingValidityProvider(&provider);
class LightingValidityProvider {
public:
    virtual ~LightingValidityProvider() = default;

    // 지금 항목 지문의 정의 버전이다. 테이블의 버전과 다르면 등록부는 지문을 묻지 않고 유효로 본다.
    virtual uint32 FingerprintVersion() const noexcept = 0;

    // 같은 물음에 다른 답을 할 수 있게 될 때마다 오르는 번호다. 등록부의 UpdateValidity가 달라진
    // 것을 보고 다시 묻게 한다.
    virtual uint64 Revision() const noexcept = 0;

    // 조명 자료 lightingData의 판정 테이블이다. 아직 읽지 않았거나 읽을 수 없으면 null이다(판정하지
    // 않는다). 포인터는 provider를 다음에 갱신할 때까지 유효하다.
    virtual const LightingValidityTable* FindTable(AssetId lightingData) noexcept = 0;

    // component(굽기 키를 만든 컴포넌트)의 지금 지문이 entry(판정 테이블의 항목)와 같은지다. 재료를
    // 아직 모르면 참이다.
    virtual bool IsInstanceValid(World& world, ObjectHandle component,
                                 const LightmapInstanceEntry& entry) noexcept = 0;

    // query의 인스턴스들의 지금 지문이 entry와 같은지다(14.8.12절). 재료를 아직 모르면 참이다.
    virtual bool AreInstancesValid(World& world, const LightBakeInstanceQuery& query,
                                   const LightmapInstanceEntry& entry) noexcept = 0;

    // light(살아 있는 광원 컴포넌트)의 지금 지문이 entry(판정 테이블의 항목)와 같은지다.
    virtual bool IsLightValid(World& world, ObjectHandle light,
                              const LightBakeLightEntry& entry) noexcept = 0;
};

// 프로세스 hook을 provider로 바꾸고 이전 값을 돌려준다(null이면 hook 없음). provider는 다시 바꿀
// 때까지 살아 있어야 한다. 그리는 쪽은 다음 UpdateValidity에서 알림을 받는다. 게임 스레드 전용이다.
ROCKS_STATICLIGHTINGWORLD_API LightingValidityProvider*
SetLightingValidityProvider(LightingValidityProvider* provider) noexcept;

// 지금 hook이다(없으면 null).
ROCKS_STATICLIGHTINGWORLD_API LightingValidityProvider* GetLightingValidityProvider() noexcept;

} // namespace rocks
