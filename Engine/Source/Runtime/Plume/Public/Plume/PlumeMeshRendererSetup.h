#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeMeshEmitterFilterResult.h>
#include <Plume/PlumeMeshPivotOffsetResult.h>
#include <Plume/PlumeMeshRendererSettings.h>
#include <Plume/PlumeMeshUserObjectKind.h>
#include <Plume/PlumeRendererParameterValue.h>
#include <Plume/PlumeUserObjectBinding.h>

namespace rocks {

class NamePool;
class PlumeMeshLayout;
class PlumeMeshRendererProperties;
struct PlumeMeshEntry;

// Mesh 렌더러 설정을 실행 설정으로 복사한다(UE FNiagaraRendererMeshes 생성자 — Docs/Design/Plume/
// 10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.5절). 메시 binding은 PlumeResolveParameterBinding으로
// 풀고 "User."가 아니면 Warning 뒤 없음이다. meshesBinding이 있으면 Warning 뒤 무시한다(포트는
// PU15). 길이 1e-4 이하인 고정 축은 (0, 0, 1)과 Warning이다(PUD240 — UE SMALL_NUMBER).
// rendererIndex·label은 경고에 쓴다(label 예: "Sky.Sparks"). names는 덮어쓰기 User binding 이름
// (Name)을 문자열로 읽는 pool이다(렌더러 자산 Registry의 이름 pool). out은 먼저 비운다.
//
// 사용 예:
//   PlumeMeshRendererSettings settings(allocator);
//   if (auto made = PlumeMakeMeshRendererSettings(mesh, 0, "Sparks", "Sky.Sparks", names,
//                                                 settings);
//       !made) { return made; }
//
// 오류: InvalidArgument(메시 binding이 "Particles." — PlumeResolveParameterBinding), names.Acquire
// 오류(pool에 없는 이름), OutOfMemory.
// 오류면 out의 목록은 빈 상태다.
ROCKS_PLUME_API Result<void>
PlumeMakeMeshRendererSettings(const PlumeMeshRendererProperties& renderer, uint32 rendererIndex,
                              StringView emitterName, StringView label, NamePool& names,
                              PlumeMeshRendererSettings& out) noexcept;

// mesh나 meshUser가 있는 원소가 하나라도 있는가(UE CreateEmitterRenderer — 없으면 렌더러를 만들지
// 않는다).
//
// 사용 예:
//   if (!PlumeMeshRendererHasMesh(settings)) { /* 경고 뒤 목록에 넣지 않음 */ }
ROCKS_PLUME_API bool PlumeMeshRendererHasMesh(const PlumeMeshRendererSettings& settings) noexcept;

// User 객체 리더 binding 목록을 out에 다시 채운다(메시 원소들의 meshUser — 타입 staticMesh — 다음
// 덮어쓰기들의 materialUser — 타입 material). 빈 이름 원소도 자리를 지킨다.
//
// 사용 예:
//   Array<PlumeUserObjectBinding> bindings(allocator);
//   if (auto listed = PlumeMeshUserObjectBindings(settings, bindings); !listed) { return listed; }
//   if (auto built = reader.Build(bindings.View(), users, label); !built) { return built; }
//
// 오류: OutOfMemory(out은 빈 상태). 수명: out의 이름은 settings 문자열을 가리킨다.
ROCKS_PLUME_API Result<void>
PlumeMeshUserObjectBindings(const PlumeMeshRendererSettings& settings,
                            Array<PlumeUserObjectBinding>& out) noexcept;

// User 객체 리더 원소 번호다(Mesh면 index, Material이면 메시 원소 수 + index). index는 그 종류
// 목록 안 번호다.
//
// 사용 예:
//   reader.Read(users, indices, PlumeMeshUserObjectIndex(settings, PlumeMeshUserObjectKind::Mesh,
//                                                        0));
ROCKS_PLUME_API usize PlumeMeshUserObjectIndex(const PlumeMeshRendererSettings& settings,
                                               PlumeMeshUserObjectKind kind, usize index) noexcept;

// 입자가 아닌 보이기 tag·메시 번호 binding 값의 판정이다(소스 모드와 상관없음 — UE NRM:384–394·
// 1425–1480, 10.17.6절). parameters는 layout
// ParameterBindings() 차례로 PlumeRendererParameterReader가 읽은 값이다. 보이기 tag는 부호 없는
// 비교(uint32(v) == rendererVisibility), Zero는 0, Default·binding 없음은 참이다. 메시 번호는 Value
// v, Zero 0, Default·binding 없음 −1(모든 메시)이다.
//
// 사용 예:
//   const PlumeMeshEmitterFilterResult filter = PlumeMeshEmitterFilter(settings, layout, values);
//
// parameters 크기가 layout ParameterBindings() 크기와 다르면 Fatal(호출자 계약).
ROCKS_PLUME_API PlumeMeshEmitterFilterResult
PlumeMeshEmitterFilter(const PlumeMeshRendererSettings& settings, const PlumeMeshLayout& layout,
                       Span<const PlumeRendererParameterValue> parameters) noexcept;

// 메시 원소의 프레임 pivot offset이다(UE PreparePerMeshData, NRM:742–762). Mesh는 메시 공간 값
// 그대로, Local이나 로컬 공간 이미터의 Simulation은 localToWorld.TransformVector, 그 밖(World,
// 세계 공간 이미터의 Simulation)은 값 그대로인 세계 공간이다.
//
// 사용 예:
//   const PlumeMeshPivotOffsetResult pivot =
//       PlumeMeshPivotOffset(entry, emitter.localSpace, component.transform);
ROCKS_PLUME_API PlumeMeshPivotOffsetResult PlumeMeshPivotOffset(
    const PlumeMeshEntry& entry, bool localSpace, const Transform& localToWorld) noexcept;

} // namespace rocks
