#pragma once

#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class ObjectRegistry;
struct ObjectAccessContext;

// 열린 편집용 패키지의 정적 메시 mesh의 지역 상자를 원본에서 구해 box에 쓰고 참이다
// (Docs/Design/WorldStreaming 2.5.1절). StaticMesh의 AssetBoundsHook과 같은 값이다. 메시를 가리키는
// 에셋(식생 타입)이 자기 AssetBoundsHook에서 부른다. 패키지 집합은 Hard 의존을 함께 열므로 그
// 에셋의 메시도 열려 있다. 원본이 없으면 거짓이다.
//
// 오류: 객체 접근 오류(정적 메시가 아님, 사라진 handle), 손상된 원본, 할당 실패. 스레드: registry
// 소유 스레드.
//
// 사용 예(hook 안):
//   return ReadStaticMeshSourceBounds(allocator, registry, access, type.mesh.Handle(), box);
ROCKS_MESHTOOLS_API Result<bool> ReadStaticMeshSourceBounds(Allocator& allocator,
                                                            ObjectRegistry& registry,
                                                            const ObjectAccessContext& access,
                                                            ObjectHandle mesh,
                                                            Box<double>& box) noexcept;

} // namespace rocks
