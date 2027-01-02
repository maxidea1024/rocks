#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <HlodBuildInterface/HlodBuildInput.h>
#include <HlodBuildInterface/HlodBuilder.h>

namespace rocks {

class ObjectRegistry;
struct TargetProfile;

// 굽기가 같은 입력에서 다른 결과를 내게 바뀔 때마다 올린다(빌더가 아닌 공통 코드, 메시를 읽는
// 코드, TargetProfile의 기본값). 올리면 모든 대신을 다시 굽는다.
inline constexpr uint32 HlodBuildFormatVersion = 1;

// 다시 구울지 정하는 key를 만든다(Docs/Design/Hlod 3.5절). 빌더가 볼 수 있는 모든 값이 든다. key가
// 앞 결과의 것과 같으면 다시 굽지 않는다.
//
// 사용 예:
//   auto profile = HashHlodProfile(allocator, registry, hostProfile);
//   auto key = MakeHlodBuildKey(allocator, registry, builder, input, layer.castShadow,
//                               profile.Value());
//   if (key && key.Value() == record.key) { ... 앞 결과를 그대로 쓴다 ... }
//
// 오류: 설정이나 custom이 저장할 수 없는 struct InvalidArgument, 할당 실패. registry의 소유
// 스레드에서 부른다.
ROCKS_HLODBUILD_API Result<ContentHash>
MakeHlodBuildKey(Allocator& allocator, ObjectRegistry& registry, const HlodBuilder& builder,
                 const HlodBuildInput& input, bool castShadow, const ContentHash& profile) noexcept;

// 굽는 호스트 프로필에서 기본값과 다른 칸만의 해시다. 엔진이 프로필에 칸을 더해도 그대로다. 굽기
// 한 번에 한 번만 부른다.
ROCKS_HLODBUILD_API Result<ContentHash> HashHlodProfile(Allocator& allocator,
                                                        ObjectRegistry& registry,
                                                        const TargetProfile& profile) noexcept;

} // namespace rocks
