#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

class TerrainChangeSink;
class World;

// edit layer 조작 파일들(TerrainEditLayerOps·TerrainEditLayerClear·TerrainEditLayerLifetime·
// TerrainEditLayerCollapse)이
// 함께 쓰는 helper다(Docs/Design/Terrain 5.5절 TN2d2 세부). 에디터 데이터 빌드에만 있다.

// 경로 단계 수다(최상위 필드 하나 — 원소 index는 같은 단계에 둔다).
inline constexpr usize TerrainLayerOpsPathSteps = 1;

// 조작이 쓰는 필드 id다(처음 부를 때 생성 스키마에서 한 번 만든다).
struct TerrainLayerOpsFields {
    Guid editLayers{};
    Guid name{};
    Guid visible{};
    Guid locked{};
    Guid heightAlpha{};
    Guid weightAlpha{};
    Guid subtractiveLayers{};
    // 위 id를 모두 찾았는지다(생성 스키마 필드 이름이 바뀌면 거짓).
    bool complete = false;
};

// 주인의 edit layer 목록 사본(handle과 GUID — 색인이 같다)과 찾은 layer다.
struct TerrainLayerOpsStack {
    Array<ObjectHandle> layers{TerrainAllocator()};
    Array<Guid> guids{TerrainAllocator()};
    Guid terrainGuid{};
    usize target = 0;
};

// 조작이 보는 layer 값이다.
struct TerrainLayerOpsFacts {
    bool visible = true;
    bool locked = false;
    bool editingTools = false;
    // component마다 데이터를 저장하는지다(NeedsPersistentTextures).
    bool storesData = true;
    bool collapsesTo = false;
    bool collapsedAway = false;
    bool heightAlpha = false;
    bool weightAlpha = false;
    bool visibilityAlpha = false;
    Name name{};
};

// 조작이 쓰는 필드 id다(처음 부를 때 생성 스키마에서 한 번 만든다 — 못 찾은 id는 0).
const TerrainLayerOpsFields& TerrainLayerOpsFieldIds() noexcept;

// 필드 id를 모두 찾았는지 본다. 못 찾으면 Error와 InvalidArgument다(5.5절 — 불변식 위반).
Result<void> TerrainLayerOpsCheckFields() noexcept;

// 주인 editLayers를 읽는다. null 항목은 InvalidArgument, 읽을 수 없는 항목(사라진 handle·다른
// 형)은 그 읽기 오류이고 둘 다 Error 로그다(불변식 위반).
ROCKS_TERRAINTOOLS_API Result<void> TerrainLayerOpsRead(World& world, ObjectHandle terrain,
                                                        TerrainLayerOpsStack& out) noexcept;

// 주인 목록을 읽고 layer(GUID)의 번호를 찾는다. 없는 GUID는 NotFound다.
Result<void> TerrainLayerOpsOpen(World& world, ObjectHandle terrain, const Guid& layer,
                                 TerrainLayerOpsStack& out) noexcept;

// layer 하나에서 조작이 보는 값을 읽는다(읽기 오류는 그대로 — 로그 없음).
Result<TerrainLayerOpsFacts> TerrainLayerOpsReadFacts(World& world, ObjectHandle layer) noexcept;

// 대상 layer가 잠겼으면 Locked다.
Result<TerrainEditLayerRefusal>
TerrainLayerOpsLockedRefusal(World& world, const TerrainLayerOpsStack& stack) noexcept;

// 도구가 layer를 고칠 수 없는 까닭이다(UE CanEditLayer 순서 — 숨김, 잠김, spline 전용, 도구
// 미지원). 정의는 TerrainToolLayer.cpp다.
Result<TerrainEditLayerRefusal> TerrainLayerOpsToolRefusal(World& world,
                                                           ObjectHandle layer) noexcept;

// 이름 토큰의 표시 문자열이다(읽지 못하면 빈 문자열 — 로그에만 쓴다).
StringView TerrainLayerOpsNameText(World& world, Name name, NameLease& holder) noexcept;

// 거부를 알린다: Warning 하나(UE 이유 글)와 InvalidArgument.
Result<bool> TerrainLayerOpsRefuse(const TerrainLayerOpsStack& stack, const Guid& layer,
                                   StringView reason) noexcept;

// 도구가 layer를 고칠 수 없는 까닭(TerrainLayerOpsToolRefusal, NoLayerInfo)을 UE의 글로 알리고
// InvalidArgument를 돌려준다.
ErrorCode TerrainLayerOpsRefuseEdit(World& world, const TerrainLayerOpsStack& stack,
                                    const Guid& layer, TerrainEditLayerRefusal refusal) noexcept;

// layer를 찾고, 도구가 그 layer의 칠 layer layerInfo를 고칠 수 있는지 본다. 거부는
// TerrainLayerOpsRefuseEdit다.
Result<void> TerrainLayerOpsOpenPaintLayer(World& world, ObjectHandle terrain, const Guid& layer,
                                           const AssetId& layerInfo,
                                           TerrainLayerOpsStack& out) noexcept;

// 형 조각이다(객체 이름·이유 글의 형 이름): 도구 이름, 없으면 C++ 이름이고 한정 이름
// (`rocks::A`)·Sparks 이름(`A.B`)은 마지막 조각이다(World::ComposeComponentName — Component
// 이름과 같은 규칙).
StringView TerrainLayerOpsTypeBaseName(const TypeLease& type) noexcept;

// 지형 병합(kinds)을 예약한다. subsystem이 없거나 예약이 실패하면 원인을 적은 Error와 그 오류다.
Result<void> TerrainLayerOpsRequestMerge(World& world, const TerrainLayerOpsStack& stack,
                                         StringView operation, TerrainMergeKind kinds) noexcept;

// 패치 layer가 바꾼 component만 높이와 weight의 병합을 예약한다. layer를 목록에서 뺀 뒤에 부른다.
// 실패는 원인을 적은 Error와 그 오류다.
Result<void> TerrainLayerOpsRequestPatchMerge(World& world, const TerrainLayerOpsStack& stack,
                                              StringView operation, const Guid& layer) noexcept;

// 편집 결과를 정리한다: 쓰기 실패는 Error 로그와 그 오류, 바뀌었고 결과에 영향을 주면 지형 전체
// 병합을 예약한다. 결과는 바뀌었는지다.
Result<bool> TerrainLayerOpsFinish(World& world, const TerrainLayerOpsStack& stack,
                                   StringView operation, const Result<EditOutcome>& edited,
                                   bool requestsMerge) noexcept;

// 항목이 쥔 평면 byte다(기록 예산 셈).
usize TerrainLayerOpsEntryBytes(const TerrainEditLayerData& entry) noexcept;

// component 편집 소스 전체가 쥔 평면 byte다(병합 결과와 모든 layer 항목).
usize TerrainLayerOpsDataBytes(const TerrainComponentEditData& data) noexcept;

// layer 항목 기록 하나를 sink에 넘긴다. 실패는 원인을 적은 Error와 그 오류다.
Result<void> TerrainLayerOpsRecordEntry(TerrainChangeSink& sink, const TerrainLayerOpsStack& stack,
                                        StringView operation,
                                        const TerrainLayerEntryRecord& record) noexcept;

// 조작의 실패 원인 Error를 남기고 그 오류를 돌려준다("could not {What}").
ErrorCode TerrainLayerOpsFailed(const Guid& terrain, StringView operation, StringView what,
                                ErrorCode error) noexcept;

// 편집 소스 묶음을 연다(실패는 원인을 적은 Error와 그 오류). 묶음의 layer 순서가 stack.guids와
// 다르면 불변식 위반 Error와 InvalidArgument다(layer 번호를 두 쪽에 같이 쓴다).
Result<TerrainWorldEdit> TerrainLayerOpsOpenEdit(World& world, const TerrainLayerOpsStack& stack,
                                                 StringView operation,
                                                 TerrainChangeSink& sink) noexcept;

// 주인 editLayers를 출처 Tool로 바꿀 수 있는지 본다(타입 hook — 거부는 Unsupported와 Warning).
Result<void> TerrainLayerOpsCheckOwnerEdit(World& world, ObjectHandle terrain,
                                           const TerrainLayerOpsStack& stack,
                                           StringView operation) noexcept;

// sink 구조 함수로 객체들을 없앤다(DestroySubobjects 한 번). 실패는 원인을 적은 Error와 그
// 오류다. component Borrow를 놓은 뒤에 부른다(Strata DestroySubobjectsRecorded는 GC 안전 지점이
// 아니면 Busy).
Result<void> TerrainLayerOpsDestroy(World& world, TerrainChangeSink& sink,
                                    const TerrainLayerOpsStack& stack, StringView operation,
                                    Span<const ObjectHandle> objects) noexcept;

// component들에서 layer 항목을 뺀다(Create 되돌림·Delete·Collapse — 할당 없음). 첫 실패를
// 돌려주고 남은 component도 계속 뺀다(실패마다 Error).
Result<void> TerrainLayerOpsRemoveEntries(World& world, const TerrainLayerOpsStack& stack,
                                          StringView operation, Span<const ObjectHandle> components,
                                          const Guid& layer) noexcept;

// 요청 이름이 None일 때 새 layer 이름의 base다(UE GenerateUniqueLayerName의 "Layer" — 새 지형의
// 기본 layer 이름도 같다, UE CreateDefaultLayer).
inline constexpr StringView TerrainLayerOpsDefaultLayerName("Layer");

// prefix 뒤에 number를 10진수로 붙인 글을 out에 쓴다(Create 이름 후보). 실패는 할당 오류다.
Result<void> TerrainLayerOpsNumbered(StringView prefix, usize number, String& out) noexcept;

// 새 layer 객체 이름이다(`<형 조각>_<n>` — UE MakeUniqueObjectName의 클래스 이름·번호). n은
// 0부터 outer 아래 IsNameTaken이 거짓인 첫 수이고, 이름이 MaxNameComponentBytes를 넘지 않게 형
// 조각을 자른다(Component 이름과 같다). Create와 새 지형(TN2d3)이 쓴다. 실패는 그 오류다.
Result<void> TerrainLayerOpsUniqueObjectName(World& world, ObjectHandle outer,
                                             const TypeLease& type, String& out) noexcept;

// editLayers 넣기·빼기 요청이다(TerrainLayerOpsChangeList가 EditObjects 콜백에 넘긴다).
struct TerrainLayerOpsListChange {
    World* world = nullptr;
    usize position = 0;
    // insert면 이 layer를 position에 넣는다.
    ObjectHandle inserted{};
    bool insert = false;
    // 빼기면 position부터 count개를 끝에서부터 뺀다(Collapse All은 1번부터 끝까지). 중간에
    // 실패하면 뺀 handle을 제자리에 다시 넣는다(되돌리기도 실패하면 Partial과 Error).
    usize count = 1;
    // 되돌릴 원래 목록이다(TerrainLayerOpsChangeList가 채운다).
    const TerrainLayerOpsStack* stack = nullptr;
};

// editLayers를 바꾼다(EditObjects 한 번 — 출처 Tool, 항목 editLayers Committed). 실패는 원인을
// 적은 Error와 그 오류다.
Result<void> TerrainLayerOpsChangeList(World& world, ObjectHandle terrain,
                                       const TerrainLayerOpsStack& stack, StringView operation,
                                       TerrainLayerOpsListChange& change) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
