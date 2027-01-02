#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <StaticLighting/LightBakeInstanceGroup.h>

namespace rocks {

// 굽기 결과를 컴포넌트·광원에 잇는 키다(Docs/Design/Ignis 9.6·14.6.2절 — UE의 MapBuildDataId
// FGuid 대응). (Entity Guid, 컴포넌트 경로)에서 MakeLightBakeKey가 만들고, 같은 입력은 늘 같은
// 키다. 레벨 인스턴스의 Entity Guid는 인스턴스마다 다르므로 키도 인스턴스마다 다르다. 0(두 값
// 모두 0)은 "키 없음"이다.
//
// 사용 예:
//   const LightBakeKey key = MakeLightBakeKey(entityGuid, "LightComponent");
//   if (LightBakeKeyLess(key, other)) { /* 정렬 표의 앞 */ }
ROCKS_STRUCT()
struct LightBakeKey {
    ROCKS_GENERATED_BODY()

    // 해시 앞 8 byte(첫 byte가 최상위 byte)다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Light Bake") uint64 high = 0;
    // 해시 다음 8 byte(첫 byte가 최상위 byte)다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Light Bake") uint64 low = 0;

    constexpr bool IsNull() const noexcept {
        return high == 0 && low == 0;
    }

    friend constexpr bool operator==(const LightBakeKey&, const LightBakeKey&) noexcept = default;
};

// 정렬 표(LevelLightingData의 instances·lights)의 순서다(high, 그다음 low 오름차순).
constexpr bool LightBakeKeyLess(const LightBakeKey& left, const LightBakeKey& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

// (entity, componentPath)의 굽기 키다(14.6.2절). 엔진 콘텐츠 해시(BLAKE3)에 domain 문자열
// "Rocks.LightBakeKey.1"(UTF-8), entity.high·entity.low(각각 little-endian 8 byte),
// componentPath byte 수(u32 little-endian), componentPath UTF-8을 차례로 넣은 해시의 앞 16
// byte다.
//
// - entity: 컴포넌트를 가진 Actor의 World 안 Entity Guid(World::MakeEntityRef — 레벨 인스턴스면
//   인스턴스 Guid).
// - componentPath: Actor 아래 객체 경로('.'로 이은 이름, 빈 값이면 Actor 자신 — 레벨 패키지
//   LevelComponentData::subPath와 같은 규칙). 호출 동안만 읽는다.
//
// 실패하지 않는다. 경로가 4 GiB 이상이면 byte 수 칸이 넘치므로 호출자가 그런 경로를 넘기지
// 않는다(World 객체 경로는 그보다 훨씬 짧다).
// 예: MakeLightBakeKey(actorGuid, "Mesh") != MakeLightBakeKey(actorGuid, "")
ROCKS_STATICLIGHTING_API LightBakeKey MakeLightBakeKey(const Guid& entity,
                                                       StringView componentPath) noexcept;

// 컴포넌트가 저장한 인스턴스 묶음의 굽기 키다(14.8.11절). domain 문자열은
// "Rocks.LightBakeKey.Instances.1"이고, 위와 같은 입력 뒤에 group.asset(high·low 각각 little-endian
// 8 byte), part, partInstance, duplicate(각각 u32 little-endian)를 넣는다. 컴포넌트 자신의 키와
// 겹치지 않는다.
//
// 실패하지 않는다. 인자의 규칙은 위와 같다.
// 예: MakeLightBakeKey(actorGuid, "Cells", LightBakeInstanceGroup{treeType.value, 0, 0, 0})
ROCKS_STATICLIGHTING_API LightBakeKey MakeLightBakeKey(
    const Guid& entity, StringView componentPath, const LightBakeInstanceGroup& group) noexcept;

} // namespace rocks
