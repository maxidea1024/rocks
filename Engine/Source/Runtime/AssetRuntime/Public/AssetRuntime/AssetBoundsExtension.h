#pragma once

#include <Base/Types.h>
#include <Core/Guid.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class ObjectRegistry;
struct ObjectAccessContext;

// 편집용 대표 에셋에서 지역 bounds 상자를 구하는 타입 확장의 종류다(AssetTypeHooks::extensionKind).
inline constexpr Guid AssetBoundsExtension{0x415353424f554e44ull, 0x4558543031ull};

// 에셋 타입이 지역 bounds를 알려 주는 확장이다(Docs/Design/WorldStreaming 2.5.1절). 레벨 저장이
// 아직 읽지 않은 메시의 크기를 물을 때 쓴다. 등록보다 오래 살아야 한다.
//
// 사용 예:
//   const auto* hook =
//       static_cast<const AssetBoundsHook*>(table.FindExtension(type, AssetBoundsExtension));
//   auto found = hook->read(allocator, registry, access, object, box);
struct AssetBoundsHook {
    // object(편집용 패키지의 대표 에셋)의 지역 상자를 box에 쓰고 참이다. 크기를 구할 원본이 없으면
    // 거짓이다. 오류: 객체 접근 오류, 손상된 원본, 할당 실패. 스레드: registry 소유 스레드.
    Result<bool> (*read)(Allocator& allocator, ObjectRegistry& registry,
                         const ObjectAccessContext& access, ObjectHandle object,
                         Box<double>& box) noexcept = nullptr;
};

} // namespace rocks
