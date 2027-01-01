#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Rendering/ReadbackRequestState.h>
#include <WorldIntegration/Rendering/SceneSurfaceMaterialTraceResult.h>
#include <WorldIntegration/Rendering/SurfaceMaterialTraceDraw.h>

namespace rocks {

// 표면 물리 재질 요청 하나다(ReadbackRequestQueue의 항목 — Docs/Design/MaterialSystem 21.7절).
struct ROCKS_WORLDINTEGRATION_API SurfaceMaterialTraceEntry {
    explicit SurfaceMaterialTraceEntry(Allocator& allocator) noexcept
        : components(allocator), draws(allocator), physicalMaterials(allocator) {
    }

    // 렌더러의 답(픽셀 하나)을 draws로 풀어 result에 담는다. 오류: 깨진 픽셀이거나 이 요청에 없는
    // 그리기나 출력 번호면 CorruptData.
    Result<void> Decode(Span<const uint8> pixel) noexcept;
    void ClearResult() noexcept;

    ReadbackRequestState state = ReadbackRequestState::Waiting;
    Array<ObjectHandle> components;
    Vec3d start;
    // 단위 벡터다.
    Vec3d direction;
    double maxDistance = 0.0;
    // 마지막으로 packet에 실은 그리기다. 렌더러의 그리기 번호가 이 배열의 자리다.
    Array<SurfaceMaterialTraceDraw> draws;
    Array<AssetId> physicalMaterials;
    // 요청 번호는 result.request다.
    SceneSurfaceMaterialTraceResult result;
};

} // namespace rocks
