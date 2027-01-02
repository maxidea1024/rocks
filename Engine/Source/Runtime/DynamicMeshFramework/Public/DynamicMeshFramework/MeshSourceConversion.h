#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <DynamicMeshFramework/MeshReadOptions.h>
#include <DynamicMeshFramework/MeshReadReport.h>
#include <DynamicMeshFramework/MeshWriteOptions.h>

// 메시 에셋의 원본(MeshSource)과 DynamicMesh 사이의 변환이다(UE FMeshDescriptionToDynamicMesh,
// FDynamicMeshToMeshDescription — Docs/Design/DynamicMesh 5.6.2절). World가 필요 없고 어느
// 스레드에서나 부른다.
//
// 사용 예(에셋을 고쳐 다시 담는다):
//   DynamicMesh mesh(allocator);
//   MeshReadReport report;
//   if (auto read = ReadMeshSource(source, {}, mesh, report); !read) { return read; }
//   Smooth(mesh);
//   if (auto computed = RecomputeNormals(mesh); !computed) { return computed; }
//   Array<StringView> slots(allocator);
//   if (auto named = ReadMaterialSlotNames(source, slots); !named) { return named; }
//   if (auto written = WriteMeshSource(mesh, {slots.View()}, source); !written) { return written; }
namespace rocks {

class DynamicMesh;
class MeshSource;
struct MeshDiagnostic;

// 엔진 이름이 없는 층을 담는 원본 속성의 이름이다. 채널 하나가 층 하나다. 정적 메시 빌드는 보지
// 않는다.
struct DynamicMeshAttributeName {
    // 삼각형 UInt32 속성이다. MeshAttributes::GroupLayer다.
    static constexpr StringView GroupLayers{"GroupLayers"};
    // 정점 Float 속성이다. MeshAttributes::WeightLayer다.
    static constexpr StringView WeightLayers{"WeightLayers"};
};

// source를 mesh로 옮긴다. mesh의 내용과 층은 모두 바뀌고 allocator는 그대로다.
//
// 정점과 삼각형의 번호는 원본과 같다. 뺀 삼각형의 번호는 비고, 복제한 정점은 원본의 정점 뒤에 온다.
// 머티리얼 번호는 다각형 묶음의 번호다. 한 정점에서 값이 같은 코너끼리 원소 하나를 쓴다. 원본에
// 없는 속성의 층은 켜지 않는다. 접선은 Tangent와 BinormalSign이 모두 있어야 옮긴다. 부호는 음수면
// -1, 아니면 +1이다.
//
// 딱딱한 모서리(IsHard)는 법선 층의 이음매가 된다. 그 모서리의 양쪽은 법선이 같아도 원소를 따로
// 쓴다. 원본에 법선이 없고 딱딱한 모서리만 있으면 법선 층을 켜고 0을 담는다. 어느 쪽이든
// RecomputeNormals가 딱딱한 모서리를 지켜 다시 센다.
//
// 스킨 가중치(SkinWeights, SkinWeights-<이름>)와 morph의 위치 차이(Morph-<이름>)는 이름이 같은 층이
// 된다. 기본 가중치는 이름이 빈 층이다. 합이 맞지 않는 가중치는 비율을 지켜 맞춘다.
//
// 길이가 0인 법선과 접선은 그대로 둔다(원본에서 "빌드가 계산할 값"이라는 뜻이다). 유한하지 않은
// 값은 법선·접선이면 0, UV면 그 성분만 0, 가중치와 morph면 0, 색이면 흰색으로
// 고친다(SanitizeMeshSource와 같다). 옮기지 않는 것: 다각형, 삼각형이 쓰지 않는 모서리와 코너,
// 머티리얼 슬롯 이름 (ReadMaterialSlotNames로 따로 읽는다), 부분 이름, morph의 법선
// 차이(MorphNormal-<이름>. 없으면 스킨 메시 빌드가 다시 센다), 그 밖의 사용자 속성.
//
// 오류: source가 ValidateMeshSource를 통과하지 못하면 그 오류이고 failure를 채운다. 그 밖은
// CapacityExceeded와 allocator 오류다. 실패하면 mesh와 report는 그대로다.
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void>
ReadMeshSource(const MeshSource& source, const MeshReadOptions& options, DynamicMesh& mesh,
               MeshReadReport& report, MeshDiagnostic* failure = nullptr) noexcept;

// 다각형 묶음마다의 머티리얼 슬롯 이름이다. MeshWriteOptions::materialSlotNames에 그대로 넘긴다.
// names를 비우고 채운다. 원본에 이름이 없으면 비어 있다. source를 고치거나 없앨 때까지 유효하다.
// 오류: allocator 오류(names는 그대로다).
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void>
ReadMaterialSlotNames(const MeshSource& source, Array<StringView>& names) noexcept;

// mesh를 source로 옮긴다. source의 내용은 모두 바뀌고 allocator는 그대로다. 결과는
// ValidateMeshSource를 통과한다(materialSlotNames가 Name의 내용 규칙을 지킬 때).
//
// 번호는 mesh에서 쓰는 것만 차례로 다시 매긴다. 삼각형마다 다각형 하나이고, 머티리얼 번호가 다각형
// 묶음의 번호다. 코너는 삼각형마다 셋을 새로 만든다(정적 메시 빌드가 같은 정점을 다시 합친다).
// 법선 층이 있으면 그 이음매가 딱딱한 모서리(IsHard)가 된다. 값이 없는 삼각형은 법선·접선·종법선의
// 부호·UV가 0이고 색이 흰색이다. 0인 법선은 정적 메시 빌드가 다시 센다. materialSlotNames는
// source의 내용을 가리켜도 된다.
//
// 스킨 가중치와 morph 층은 위의 이름으로 담는다. 층의 이름이 원본 속성의 이름 규칙에 맞지 않으면
// InvalidArgument다.
//
// 오류: float에 담을 수 없는 위치는 Overflow, 머티리얼 번호가 MeshMaxPolygonGroups 이상이거나
// materialSlotNames가 그보다 많거나 묶음·가중치 층이 255개를 넘으면 CapacityExceeded, 그 밖은
// allocator 오류다. 실패하면 source는 그대로다.
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void> WriteMeshSource(const DynamicMesh& mesh,
                                                            const MeshWriteOptions& options,
                                                            MeshSource& source) noexcept;

} // namespace rocks
