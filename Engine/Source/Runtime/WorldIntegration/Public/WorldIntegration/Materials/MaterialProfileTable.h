#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 렌더 머티리얼의 subsurface profile 표다(Docs/Design/Renderer 32.6.12절). 칸은 artifact 주인
// 번호 공간 순이고(ResolveMaterialReferenceTables subsurfaceProfiles), 칸마다 profile 에셋 id와
// 설정 값을 복사한다(렌더러 profile id는 장면 연결이 매긴다).
struct MaterialProfileTable {
    explicit MaterialProfileTable(Allocator& allocator) noexcept
        : assets(allocator), settings(allocator) {
    }

    // 칸을 비우고 override를 없앤다.
    void Clear() noexcept {
        assets.Clear();
        settings.Clear();
        overrideProfile = AssetId{};
        overrideSettings = material::SubsurfaceProfileSettings{};
    }

    // 칸마다 profile 에셋이다(null 칸은 없다 — 있으면 BuildMaterialProfileTable이 실패한다).
    Array<AssetId> assets;
    // assets와 같은 순서의 설정 값이다.
    Array<material::SubsurfaceProfileSettings> settings;
    // 인스턴스 override profile이다(ResolveMaterialSubsurfaceProfileOverride — null이면 없음).
    AssetId overrideProfile;
    // override가 있을 때만 뜻이 있다.
    material::SubsurfaceProfileSettings overrideSettings;
};

// material의 profile 표를 만든다. profiles는 artifact 주인 번호 공간의 profile handle 표
// (MaterialReferenceTables::subsurfaceProfiles)이고, override는 material부터 인스턴스 사슬을
// 따라 푼다(ResolveMaterialSubsurfaceProfileOverride).
// - 칸이 null이면 NotFound다. UE는 null profile을 기본 행으로 보지만, Rocks는 쿠킹이 null 기본을
//   첫 profile 칸으로 이미 바꾸므로(32.6.5절) 런타임 null 칸은 깨진 데이터다 — 렌더러는 살아 있는
//   profile만 받으므로 기본 행으로 조용히 바꾸지 않는다.
// 오류: null 칸(NotFound), profile 객체를 열지 못함(Resolve의 오류 — SubsurfaceProfile이 아니면
// TypeMismatch), override 사슬 오류, 할당 실패. 실패하면 out은 빈 표다. 에셋 Registry 접근 범위
// 안에서 부른다.
//
// 사용 예:
//   MaterialReferenceTables owner(allocator);
//   ResolveMaterialReferenceTables(registry, access, artifactOwner, owner);
//   MaterialProfileTable profiles(allocator);
//   if (auto built = BuildMaterialProfileTable(registry, access, owner.subsurfaceProfiles.View(),
//                                              material, profiles);
//       !built) { /* 머티리얼 Failed */ }
ROCKS_WORLDINTEGRATION_API Result<void>
BuildMaterialProfileTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                          Span<const ObjectHandle> profiles, ObjectHandle material,
                          MaterialProfileTable& out) noexcept;

} // namespace rocks
