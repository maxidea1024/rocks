#pragma once

#include <Base/Compiler.h>
#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainCollisionShapes.h>
#include <World/Physics/CookedShape.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

class CookedLevelDataReader;
class NativeEditDataReader;
class NativeEditDataWriter;
struct TerrainSharedCollisionSettings;

// 지형 충돌 component 하나다(Docs/Design/Terrain 4.6절 — UE
// ULandscapeHeightfieldCollisionComponent, L/Classes/LandscapeHeightfieldCollisionComponent.h).
// 렌더 component(TerrainComponent)마다 같은 proxy에 짝 하나를 두고, 짝은 지형 색인의 같은 칸 키로
// 찾는다(TerrainInfo::FindCollisionComponent — UE는 서로 참조를 저장한다).
//
// 데이터(TerrainCollisionData — 높이, 우세 layer, 풀어 둔 칸 재질과 재질 테이블)는 리플렉션 밖
// 소유 값이고 Transaction이 기록하지 않는다(UE 충돌 데이터 갱신도 기록하지 않는다). 리플렉션 필드는
// sectionBase와 outputPhysicalMaterials다. 에디터는 병합 처리가 SetCollisionData로 넣고, 쿠킹한
// 레벨은 ReadCookedLevelData로 데이터와 쿠킹한 물리 형상을 함께 넣는다(9.7.4절).
//
// body: 데이터가 있으면 Static heightfield 원소 하나(단순 형상이 같으면) 또는 둘(복잡 —
// complexQuery만, 단순 — simpleQuery만)이다. 원소 샘플 간격은 (collisionScale, collisionScale,
// 1/128)이고 body scale은 component world scale(주인 root scale)이다. 칸 재질 테이블은 데이터의
// materials 그대로이고 body override 재질이 있어도 바꾸지 않는다(UE는 지형 칸 재질에 override를
// 쓰지 않는다 — 기반 규칙과 다르다).
//
// 생성 기본은 UE 생성자와 같다(L/Private/LandscapeCollision.cpp:2496–2503): profile BlockAll,
// overlap 사건 없음, 그림자 끔, Mobility Static, 내비 관여 켬, occluder, cull distance volume 무시.
//
// 등록(OnRegister) 규칙은 TerrainComponent와 같다: 주인이 TerrainProxy가 아니면 InvalidArgument,
// 부모가 없으면 주인 root에 붙이고 다른 부모면 InvalidArgument(둘 다 Error 로그), 상대 transform이
// (sectionBase − proxy sectionBase, 0)·회전 0·scale 1이 아니면 고치고 Warning이다. 에디터 데이터
// 빌드에서는 주인의 충돌 값(TerrainSharedCollisionSettings)을 넣는다(실패는 Error 로그만). 기반
// 등록 뒤 주인 proxy가 지형 색인에 있으면 충돌 칸 테이블에 넣는다.
//
// 사용 예(만들기 — TerrainCreate가 렌더 component와 짝으로 더한다):
//   auto collision = world.AddComponent<TerrainCollisionComponent>(terrain.Value());
//   // sectionBase를 짝 TerrainComponent와 같게 정한다
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Terrain Collision", HiddenInPicker)
class ROCKS_TERRAIN_API TerrainCollisionComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainCollisionComponent(Allocator& allocator) noexcept;
    ~TerrainCollisionComponent() noexcept override;

    // 지형 전체 quad 좌표에서 이 component의 시작점이다(UE SectionBaseX·SectionBaseY — 짝
    // TerrainComponent와 같다).
    ROCKS_PROPERTY()
    IntVec2 sectionBase{};

    // 지형 머티리얼이 정한 물리 머티리얼이다(4.7절). 충돌 데이터의 outputMaterials와 같은 에셋이고
    // SetCollisionData가 함께 바꾼다. 사람이 고치는 값이 아니다. 머티리얼 그래프의 참조는 게임에
    // 없으므로, 질의가 돌려주는 에셋을 레벨이 이 참조로 함께 쿠킹한다.
    ROCKS_PROPERTY()
    Array<SoftObjectRef<PhysicalMaterial>> outputPhysicalMaterials;

    // 충돌 데이터다(없으면 null). 포인터는 다음 SetCollisionData·ResetCollisionData·component
    // 해제까지 유효하다.
    const TerrainCollisionData* CollisionData() const noexcept {
        return data_.Get();
    }

    // 데이터를 넘겨받고 물리에 반영한다(Docs/Design/Terrain 4.6절 3). outputPhysicalMaterials도
    // 데이터의 것으로 바꾼다:
    // - 등록돼 있고 body가 있으며 원소 구성(원소 수·각 샘플 수)이 같으면(에디터 데이터 빌드) 바뀐
    //   원소만 PhysicsScene::ReplaceHeightfield로 바꾸고, 재질 테이블이 바뀌었으면 삼각형 재질
    //   테이블을 다시 넣는다(잠든 body를 깨우지 않는다).
    // - 그 밖(구성이 다름·body 없음·다른 빌드·바꾸기 실패)은 물리 상태를 다시 만든다.
    // - 반영 뒤 등록돼 있으면 overlap과 내비 알림을 갱신한다.
    // 오류(값은 그대로): data.Validate()의 InvalidArgument, 할당 실패 OutOfMemory. 물리 반영 실패는
    // 오류가 아니다 — Warning(BodyShapeUpdateFailed·SystemStateRecreateFailed)을 남기고 데이터는 새
    // 값이다.
    // 예: (void)collision.SetCollisionData(Move(built.Value()));
    Result<void> SetCollisionData(TerrainCollisionData&& data) noexcept;

    // 데이터를 비우고 body를 지운다(등록돼 있으면 물리 상태를 다시 만든다 — 형상이 없어 만들지
    // 않는다). hook 읽기가 0 byte·실패일 때 부르고, 도구가 충돌을 없앨 때 부른다. 앞서 받은
    // CollisionData() 포인터는 무효가 된다. 데이터가 없으면 아무것도 하지 않는다.
    void ResetCollisionData() noexcept;

    // 주인의 충돌 값을 넣는다(TerrainSharedCollisionSettings::ApplyTo — proxy가 등록·편집·undo 뒤
    // 부른다). 값이 이미 같으면 아무것도 하지 않는다. 오류: ApplyTo의 오류(World 밖
    // InvalidArgument, 할당 실패 OutOfMemory — 나머지 값은 넣는다).
    Result<void>
    ApplySharedCollisionSettings(const TerrainSharedCollisionSettings& settings) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 구조 스냅샷·복제·레벨 저장의 hook 짝이다(<Object/NativeEditData.h> — TerrainComponent와 같은
    // 용도). 직접 부르지 않는다.
    //
    // 쓰기: 데이터를 TerrainCollisionDataFormat byte로 붙인다. 데이터가 없으면 아무것도 붙이지
    // 않는다. 오류(아무것도 붙이지 않는다): TryWrite의 오류(Validate 실패 InvalidArgument, 할당
    // OutOfMemory)와 writer의 할당 실패.
    Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept;

    // 읽기: 0 byte면 데이터를 비우고 성공이다. 아니면 TryRead한 값을 SetCollisionData로 넣는다.
    // 오류(데이터를 비운다): TryRead의 오류(손상 CorruptData, 새 판 Unsupported, 할당
    // OutOfMemory)와 SetCollisionData의 오류. 로그는 부르는 쪽이 남긴다.
    Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept;
#endif

    // 쿠킹한 레벨이 이 component의 충돌을 넣는 hook이다(<Object/CookedLevelData.h> — 레벨 로드가
    // World에 넣기 전에 부른다. Docs/Design/Terrain 9.7.4절). TerrainTools의 쿠커가 쓴
    // TerrainCookedCollisionData byte를 읽는다. body는 쿠킹한 형상으로 만들고, 형식이 실행 중인
    // 물리와 다르면 그때 물리가 알리고 body를 만들지 않는다. 직접 부르지 않는다.
    //
    // 오류(데이터를 비운다. 로그는 부르는 쪽이 남긴다): TryRead의 오류, 할당 실패 OutOfMemory.
    Result<void> ReadCookedLevelData(CookedLevelDataReader& in) noexcept;

protected:
    // 등록 규칙(위)을 지난 뒤 기반 등록을 하고 충돌 칸 테이블에 넣는다.
    Result<void> OnRegister() noexcept override;

    // 충돌 칸 테이블에서 빼고 기반 해제를 한다.
    void OnUnregister() noexcept override;

    // 데이터의 heightfield 원소를 더한다(데이터가 없으면 원소 없음 — body를 만들지 않는다).
    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;

    // 단순 형상(없으면 복잡 형상)의 샘플 하나를 더한다(4.5절). 쿠킹한 데이터는 저장한 높이로 샘플을
    // 만든다(쥐지 않는다). 데이터가 없으면 원소 없음이다. 오류: 할당 실패.
    Result<void> BuildNavigationGeometry(BodyGeometry& geometry) const noexcept override;

    // 데이터의 재질 테이블을 out 끝에 더한다(override 재질과 관계없다 — 위).
    Result<void> BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept override;

    // 데이터의 cachedLocalBox다(UE CalcBounds — CachedLocalBox.TransformBy, 구 반지름은 옮긴 상자의
    // |extent|). 데이터가 없으면 거짓이다(위치의 점).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;

    // 옮긴 상자에서 구 반지름을 얻는다(UE FBoxSphereBounds(FBox)).
    BoundsSphereRule LocalBoundsSphereRule() const noexcept override {
        return BoundsSphereRule::BoxExtent;
    }

private:
    // 데이터의 outputMaterials를 가리키는 참조 목록을 만든다. 오류: 할당 실패.
    static Result<Array<SoftObjectRef<PhysicalMaterial>>>
    MakeOutputReferences(const TerrainCollisionData& data) noexcept;

    // 새 형상을 물리에 넣는다(SetCollisionData의 반영 — 위). previous는 바꾸기 전 형상이고
    // previousMaterials는 바꾸기 전 재질 테이블이다.
    void ApplyToPhysics(const TerrainCollisionShapes& previous,
                        const Array<BodyMaterial>* previousMaterials) noexcept;

    // 바뀐 원소만 ReplaceHeightfield로 바꾼다. 모두 바꿨으면 참이다(거짓이면 다시 만든다).
    bool ReplaceShapes(const TerrainCollisionShapes& previous) noexcept;

    // 등록된 component의 물리 상태를 다시 만든다. 실패는 Warning이다.
    void RecreatePhysics() noexcept;

    ROCKS_NATIVE() UniquePtr<TerrainCollisionData> data_;
    // 편집 데이터로 만든 heightfield다. 데이터를 쿠킹한 레벨에서 읽었으면 비어 있고 아래 둘을 쓴다.
    ROCKS_NATIVE() TerrainCollisionShapes shapes_;
    ROCKS_NATIVE() SharedPtr<CookedShape> cookedComplexShape_;
    ROCKS_NATIVE() SharedPtr<CookedShape> cookedSimpleShape_;
};

} // namespace rocks
