#pragma once

#include <Base/Types.h>
#include <Core/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetBoundsData.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class ObjectRegistry;
struct ObjectAccessContext;

// 편집용 대표 에셋에서 크기를 셈할 값의 사본을 만드는 타입 확장의
// 종류다(AssetTypeHooks::extensionKind).
inline constexpr Guid AssetBoundsDataExtension{0x4153534244415441ull, 0x4558543031ull};

// 상자 하나로 크기를 답할 수 없는 에셋 타입의 확장이다(Docs/Design/WorldStreaming 2.5.1절). 상자로
// 되는 타입은 AssetBoundsHook을 쓴다. 등록보다 오래 살아야 한다.
//
// 사용 예:
//   const auto* hook = static_cast<const AssetBoundsDataHook*>(
//       table.FindExtension(type, AssetBoundsDataExtension));
//   auto data = hook->read(allocator, registry, access, object);
struct AssetBoundsDataHook {
    // object(편집용 패키지의 대표 에셋)의 값을 복사한다. 크기를 구할 수 없으면 null이다. 오류: 객체
    // 접근 오류, 손상된 원본, 할당 실패. 스레드: registry 소유 스레드.
    Result<SharedPtr<const AssetBoundsData>> (*read)(Allocator& allocator, ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle object) noexcept = nullptr;
};

} // namespace rocks
