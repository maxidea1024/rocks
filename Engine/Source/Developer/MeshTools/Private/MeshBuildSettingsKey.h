#pragma once

#include <AssetNugget/NuggetKey.h>
#include <AssetNugget/NuggetReflected.h>
#include <Mesh/MeshBuildSettings.generated.h>
#include <Mesh/MeshBuildSettings.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

namespace rocks::mesh_cook {

// 유효 빌드 설정을 키에 쓴다(리플렉션 값 — 쿠킹 지역 키, complex 충돌 메시 키, 굽기 모양 키가 같이
// 쓴다).
inline Result<void> WriteBuildSettingsKey(ObjectRegistry& registry,
                                          const ObjectAccessContext& access, Allocator& allocator,
                                          NuggetKeyWriter& writer,
                                          const MeshBuildSettings& settings) noexcept {
    auto lease =
        registry.Types().AcquireValueType(GeneratedType<MeshBuildSettings>::Id(), TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    MeshBuildSettings keyed = settings;
    return WriteReflected(writer, reflection_text::AssignmentTarget::Value(
                                      registry, access, lease.Value(), &keyed, allocator));
}

} // namespace rocks::mesh_cook
