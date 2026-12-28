#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/SkeletalMeshLodEditing.h>

// LOD 설정 에셋(SkeletalMeshLodSettings)과 스킨 메시 사이에서 LOD 값을 옮긴다(Docs/Design/
// MeshAnimationAssets 6.9.2절). 메시 편집기와 쿠킹이 쓴다.
namespace rocks {

class SkeletalMesh;
class SkeletalMeshLodSettings;

// settings의 값을 메시에 쓴다(UE USkeletalMeshLODSettings::SetLODSettingsToMesh). 둘 다 가진 LOD와
// minLod만 쓴다. 바꾼 것이 있으면 참이다(EditFields 쓰기 함수 계약).
// - 쓸 수 없는 축소 기준은 쓸 수 있는 가장 가까운 앞 번호로 바꾼다.
// - 메시에 없는 본과 섹션은 뺀다. 뺄 본은 빼는 가지마다 가장 위의 본만 적는다.
// - bakePoseOverride, 빌드 설정, 원본 파일, 섹션 정보는 메시의 것이라 그대로다.
// - 축소 설정이 바뀌어 일어나는 일(baked 원본 지우기, 섹션 번호로 적은 값 옮기기, 떨어진 천을
//   lost에 더하기)은 ApplySkeletalMeshLodSettings와 같다. groups도 그쪽과 같다.
//
// 사용 예:
//   auto changed = ApplySkeletalMeshLodPresets(mesh, settings, groups.View(), lost);
//
// 오류: 할당 실패 OutOfMemory, 에셋의 클립 참조가 잘못됨 InvalidArgument. 일부를 고친 뒤일 수
// 있으므로 부르는 쪽이 편집을 취소해 되돌린다.
ROCKS_MESHTOOLS_API Result<bool>
ApplySkeletalMeshLodPresets(SkeletalMesh& mesh, const SkeletalMeshLodSettings& settings,
                            Span<const SkeletalLodGroupNames> groups,
                            Array<LostClothBinding>& lost) noexcept;

// ApplySkeletalMeshLodPresets가 축소 설정을 바꿀지다. 거짓이면 섹션 번호로 적은 값이 그대로라
// groups를 비워도 결과가 같다. 이름을 얻으려고 원본을 여는 비용을 아낄 때 쓴다.
//
// 사용 예:
//   if (SkeletalMeshLodPresetsChangeReduction(mesh, settings)) { ... } // 묶음 이름을 읽는다
ROCKS_MESHTOOLS_API bool
SkeletalMeshLodPresetsChangeReduction(const SkeletalMesh& mesh,
                                      const SkeletalMeshLodSettings& settings) noexcept;

// ApplySkeletalMeshLodPresets가 메시에서 무엇이라도 바꿀지다. 메시의 값이 에셋보다 낡았는지 볼 때
// 쓴다. 메시는 그대로다.
//
// 사용 예:
//   auto stale = SkeletalMeshLodPresetsDiffer(mesh, settings);
//   if (stale && stale.Value()) { ... } // 다시 적용한다
//
// 오류: 할당 실패 OutOfMemory.
ROCKS_MESHTOOLS_API Result<bool>
SkeletalMeshLodPresetsDiffer(const SkeletalMesh& mesh,
                             const SkeletalMeshLodSettings& settings) noexcept;

// 새 에셋의 기본값을 settings에 쓴다(UE BaseEngine.ini의 SkeletalMeshLODSettings). LOD 넷이고 뒤로
// 갈수록 화면 크기와 삼각형 비율이 작다.
//
// 오류: 할당 실패 OutOfMemory(settings는 그대로다).
ROCKS_MESHTOOLS_API Result<void>
MakeDefaultSkeletalMeshLodPresets(SkeletalMeshLodSettings& settings) noexcept;

// 거꾸로 메시의 값을 settings에 쓴다(UE SetLODSettingsFromMesh). lods는 메시의 LOD 수가 되고, 뺄
// 본은 Remove 목록이 된다. bakePoseOverride는 메시에 남으므로 옮기지 않는다.
//
// 사용 예:
//   if (auto made = MakeSkeletalMeshLodPresets(mesh, settings); !made) { return made; }
//
// 오류: 할당 실패 OutOfMemory(settings는 그대로다).
ROCKS_MESHTOOLS_API Result<void>
MakeSkeletalMeshLodPresets(const SkeletalMesh& mesh, SkeletalMeshLodSettings& settings) noexcept;

} // namespace rocks
