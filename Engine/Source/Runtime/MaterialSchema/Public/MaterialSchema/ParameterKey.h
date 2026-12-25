#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

// 머티리얼 파라미터 식별이다(Docs/Design/MaterialSystem 9.2절). 이름이 아니라 (정의 에셋,
// ParameterId, scope)로 식별해, 이름 변경·레이어 순서 변경·함수 반복 호출에도 override가 키로
// 남는다(MS-T9).
namespace rocks::material {

// scope 종류다(9.2절).
ROCKS_ENUM()
enum class ParameterScopeKind : uint8 {
    Global = 0,
    FunctionCall = 1,
    Layer = 2,
    LayerBlend = 3
};

ROCKS_STRUCT()
struct ParameterScope {
    ROCKS_GENERATED_BODY()

    explicit ParameterScope(Allocator& allocator) noexcept : callPath(allocator) {
    }

    ROCKS_PROPERTY() ParameterScopeKind kind = ParameterScopeKind::Global;
    // Layer·LayerBlend의 레이어 Guid다(그 밖은 0).
    ROCKS_PROPERTY() Guid layer;
    // 함수 호출 위치 NodeId 경로(바깥 → 안)다.
    ROCKS_PROPERTY() Array<Guid> callPath;
};

ROCKS_STRUCT()
struct ParameterKey {
    ROCKS_GENERATED_BODY()

    explicit ParameterKey(Allocator& allocator) noexcept : scope(allocator) {
    }

    // 파라미터 노드가 있는 에셋(머티리얼 또는 함수)이다.
    ROCKS_PROPERTY() AssetId ownerAssetId;
    // 파라미터 노드의 안정 Guid다(이름과 무관).
    ROCKS_PROPERTY() Guid parameterId;
    ROCKS_PROPERTY() ParameterScope scope;
};

// 두 키의 순서다(소유 에셋 → parameterId → scope 종류 → layer → callPath 사전 순, 앞부분이 같으면
// 짧은 쪽 먼저 — Guid는 GuidLess). 쿠킹 파라미터 표(Material::parameters)가 이 순으로 정렬되고
// 유일하다(로드 검증 ValidateMaterialParameterTable, 12.8절 MS3d3). 음수면 left가 앞, 0이면 같다.
ROCKS_MATERIALSCHEMA_API int32 CompareParameterKeys(const ParameterKey& left,
                                                    const ParameterKey& right) noexcept;

// key와 부품으로 준 키의 순서다(CompareParameterKeys(key, 부품 키)와 같다 — 키 사본을 만들지 않고
// 표를 이진 탐색할 때).
//
// 사용 예:
//   const int32 order = CompareParameterKeyParts(entry.key, owner, parameterId, kind, layer,
//                                                callPath.View());
ROCKS_MATERIALSCHEMA_API int32 CompareParameterKeyParts(const ParameterKey& key, AssetId owner,
                                                        Guid parameterId, ParameterScopeKind kind,
                                                        Guid layer,
                                                        Span<const Guid> callPath) noexcept;

// from을 to에 복사한다(to는 자기 allocator를 쓴다). 오류: 할당 실패(to는 일부만 바뀐 상태다).
ROCKS_MATERIALSCHEMA_API Result<void> CopyParameterKey(const ParameterKey& from,
                                                       ParameterKey& to) noexcept;

} // namespace rocks::material
