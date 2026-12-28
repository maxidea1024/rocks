#pragma once

#include <AssetRuntime/PerPlatformBool.h>
#include <AssetRuntime/PerPlatformFloat.h>
#include <AssetRuntime/PerPlatformInt32.h>
#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class NamePool;

// type이 플랫폼별 값(PerPlatformBool·Float·Int32)인지다. 어느 스레드에서나 부른다.
ROCKS_ASSETRUNTIME_API bool IsPerPlatformType(TypeId type) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 플랫폼별 값 타입의 필드 ID다(경로나 저장 byte로 값을 읽는 쪽이 쓴다).
struct PerPlatformFields {
    Guid defaultValue{};
    Guid perPlatform{};
};

// type(IsPerPlatformType)의 필드 ID다. 다른 타입이면 둘 다 0이다. 어느 스레드에서나 부른다.
ROCKS_ASSETRUNTIME_API PerPlatformFields PerPlatformFieldsOf(TypeId type) noexcept;
#endif

// 쿠킹이 저장하는 플랫폼별 값을 대상 프로파일의 값 하나로 바꾼다(Docs/Design/VirtualTexture 5.4절,
// UE FPerPlatformProperty의 쿠킹 Serialize). 게임은 defaultValue만 읽으므로 그 자리에 대상의 값을
// 쓴다. 객체를 저장하는 쪽이 FieldCodecHooks::SubstituteStruct에서 부른다. 객체의 값은 바꾸지
// 않는다.
//
// 사용 예:
//   PerPlatformResolver resolver(allocator);
//   if (auto begun = resolver.Begin(objects.Names(), profileId); !begun) { return begun; }
//   // SubstituteStruct에서
//   return Result<const void*>::Success(resolver.Substitute(type, in));
//
// 스레드: 한 저장이 혼자 쓴다(동기화 없음).
class ROCKS_ASSETRUNTIME_API PerPlatformResolver {
public:
    explicit PerPlatformResolver(Allocator& allocator) noexcept;

    PerPlatformResolver(const PerPlatformResolver&) = delete;
    PerPlatformResolver& operator=(const PerPlatformResolver&) = delete;

    // 대상 프로파일을 정한다. names는 저장하는 Registry의 이름 pool이다(perPlatform의 키가 그
    // pool의 이름이다 — null이면 덮어쓴 값도 있을 수 없다). profileId가 비면 아무것도 바꾸지
    // 않는다. pool에 없는 이름이면 덮어쓴 값이 없는 것이라 기본값을 쓴다. 오류: NamePool::TryFind의
    // NotFound 밖 오류.
    Result<void> Begin(const NamePool* names, StringView profileId) noexcept;

    // 저장할 struct 값 in 대신 쓸 값이다. 플랫폼별 값이 아니거나 바꿀 것이 없으면 in이다. 돌려준
    // 값은 다음 호출까지 유효하다(세 타입은 서로를 담지 않으므로 encode 한 번에 하나면 된다).
    const void* Substitute(TypeId type, const void* in) noexcept;

private:
    bool active_ = false;
    Name profile_;
    PerPlatformBool boolean_;
    PerPlatformFloat number_;
    PerPlatformInt32 integer_;
};

} // namespace rocks
