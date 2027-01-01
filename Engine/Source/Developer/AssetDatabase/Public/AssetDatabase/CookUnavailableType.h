#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 쿠킹 대상의 게임이 모르는 플러그인 타입 하나다(Docs/Design/BuildTargets 3.15절 BD66).
// ProjectCookPluginMounts가 모으고, 쿠커가 이 타입이 든 결과를 오류로 막는다.
struct CookUnavailableType {
    TypeId type{};
    // 띄어 쓴 타입 이름이다("Texture Graph").
    String typeName;
    // 사용자에게 보일 플러그인 이름이다(기술자의 friendlyName, 비었으면 이름).
    String plugin;
    // 타입이 든 모듈의 이름이다.
    String module;
    // 플러그인은 게임에서 켜졌지만 이 모듈이 게임에 들지 않는다(Editor 종류나 다른 플랫폼 전용).
    // 거짓이면 플러그인이 꺼졌다.
    bool isPluginEnabled = false;
};

// types(type의 GuidLess 순서)에서 type을 찾는다. 없으면 null이다.
ROCKS_ASSETDATABASE_API const CookUnavailableType*
FindCookUnavailableType(Span<const CookUnavailableType> types, TypeId type) noexcept;

} // namespace rocks
