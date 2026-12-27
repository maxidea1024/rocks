#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <MeshSource/MeshSource.h>
#include <Object/AssetId.h>
#include <PhysicsAssets/SimpleCollision.h>

namespace rocks {

class ProceduralMeshComponent;

} // namespace rocks

namespace rocks::editor {

// 만들 정적 메시의 머티리얼 슬롯이다. 다각형 묶음과 같은 차례다.
struct StaticMeshDraftSlot {
    // 비었으면 엔진 기본 머티리얼이다.
    AssetId material{};
    // 이 슬롯을 처음 쓴 구간의 번호다. 슬롯 이름이 된다.
    uint32 section = 0;
    bool collision = false;
};

// 절차 메시 컴포넌트에서 읽은, 정적 메시로 저장할 값이다(Docs/Design/DynamicMesh 4.7절). 컴포넌트와
// 따로 살므로 이름을 고르는 동안 컴포넌트가 바뀌거나 사라져도 된다.
struct StaticMeshDraft {
    explicit StaticMeshDraft(Allocator& allocator) noexcept
        : mesh(allocator), slots(allocator), convexes(allocator) {
    }

    MeshSource mesh;
    Array<StaticMeshDraftSlot> slots;
    Array<ConvexGeometry> convexes;
    // 옮긴 UV 채널 수다. 라이트맵 UV는 그다음 채널에 만든다.
    uint32 uvChannels = 1;
    bool complexAsSimple = true;
};

// 슬롯과 다각형 묶음의 이름이다: 구간 3을 처음 쓴 슬롯이면 "Section3". 오류: 할당 실패.
Result<String> StaticMeshDraftSlotName(Allocator& allocator,
                                       const StaticMeshDraftSlot& slot) noexcept;

// component의 지금 값을 비어 있는 draft에 옮긴다. 쓸 수 없는 구간과 볼록체는 빼고 Warning을 남긴다.
//
// 오류: 옮길 삼각형이 없으면 NotFound, 구간의 값이 정적 메시의 한계를 넘으면 CapacityExceeded, 할당
// 실패. 실패하면 draft를 버린다.
//
// 사용 예:
//   StaticMeshDraft draft(allocator);
//   if (auto read = ReadStaticMeshDraft(component, draft); !read) { ... }
//   session.CreateAsset(path, TypeIdOf<StaticMesh>(), AssetCreateInitializer::CreateLambda(
//       [&](const AssetCreateInitArgs& args) noexcept { return WriteStaticMeshDraft(draft, args);
//       }), report);
Result<void> ReadStaticMeshDraft(const ProceduralMeshComponent& component,
                                 StaticMeshDraft& draft) noexcept;

// draft를 새 StaticMesh 에셋 args.object에 쓴다. 열 수 없는 머티리얼은 슬롯을 비우고 Warning을
// 남긴다. 머티리얼 패키지를 args.packages에 열어 둔다. 부른 쪽이 에셋을 만든 뒤
// EditorPackageSet::CloseTemporary로 닫는다. 오류: 메시 원본·볼록 형상의 검사, bulk와 참조 쓰기,
// 할당 실패.
Result<void> WriteStaticMeshDraft(const StaticMeshDraft& draft,
                                  const AssetCreateInitArgs& args) noexcept;

} // namespace rocks::editor
