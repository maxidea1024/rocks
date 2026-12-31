#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class ObjectRegistry;

// Actor에서 뽑은 정적 메시 하나다(FoliageActorProbe::CapturePieces).
struct CapturedFoliagePiece {
    SoftObjectRef<StaticMesh> mesh{FoliageAllocator()};
    // 메시의 재질 칸 순서다. 빈 것은 메시의 재질을 쓴다. 뒤쪽의 빈 칸은 들지 않는다.
    Array<SoftObjectRef<MaterialBase>> materials{FoliageAllocator()};
    // Actor의 뿌리에 대한 변환이다. 하나 이상이다.
    Array<Transform> transforms{FoliageAllocator()};
};

// 식생 타입과 같은 Registry에 에셋을 여는 길이다. 부르는 쪽(식생 모드, 명령)이 자기 패키지 집합으로
// 만든다. 연 에셋은 StoreFoliageActorPieces가 끝날 때까지 살려 둔다.
class FoliageAssetOpener {
public:
    // 에셋 객체의 핸들이다. path가 비면 패키지의 대표 객체다.
    virtual Result<ObjectHandle> Open(const AssetId& asset, StringView path) noexcept = 0;

protected:
    ~FoliageAssetOpener() noexcept = default;
};

// 뽑은 것을 편집하는 타입 에셋 type(FoliageTypeActor)의 pieces에 적고, 바뀌었는지를 돌려준다
// (Docs/Design/Foliage 9.9절). 같으면 에셋을 건드리지 않는다. 고쳤다고 알리고 저장하는 것은 부르는
// 쪽의 일이다.
//
// 오류: type이 FoliageTypeActor가 아님(Registry의 오류), opener의 오류, 메시나 재질이 아닌 에셋
// TypeMismatch. 이때 에셋은 그대로다. 적는 도중의 할당 실패면 목록이 빈다.
//
// 사용 예(타입의 클래스를 바꾼 뒤):
//   auto pieces = probe.CapturePieces();
//   auto changed = StoreFoliageActorPieces(set.Registry(), access, type, pieces.Value().View(),
//                                          opener);
//   if (changed && changed.Value()) { (void)set.MarkDirty(typeId); }
//
// 스레드: registry의 소유 스레드 전용이다.
ROCKS_FOLIAGETOOLS_API Result<bool> StoreFoliageActorPieces(ObjectRegistry& registry,
                                                            const ObjectAccessContext& access,
                                                            ObjectHandle type,
                                                            Span<const CapturedFoliagePiece> pieces,
                                                            FoliageAssetOpener& opener) noexcept;

// type이 이미 pieces 그대로인지다. 그러면 StoreFoliageActorPieces가 거짓을 준다. 되돌리기를 열기
// 전에 본다. 오류는 같다.
ROCKS_FOLIAGETOOLS_API Result<bool> HasFoliageActorPieces(ObjectRegistry& registry,
                                                          const ObjectAccessContext& access,
                                                          ObjectHandle type,
                                                          Span<const CapturedFoliagePiece> pieces,
                                                          FoliageAssetOpener& opener) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
