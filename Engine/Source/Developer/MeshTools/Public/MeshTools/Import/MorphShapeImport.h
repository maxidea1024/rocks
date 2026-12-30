#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 형상 하나를 다른 원본의 morph target으로 만드는 함수들이다(Docs/Design/MeshEditor 17.10절 MX9f3,
// UE UInterchangeMeshUtilities::ImportMorphTarget). 메시 에셋은 모르고 원본만 고친다.
namespace rocks {

class MeshSource;

// 형상을 morph target으로 쓸 수 없는 까닭이다.
enum class MorphShapeIssue : uint8 {
    None,
    // 정점 수가 다르다.
    VertexCount,
    // 다각형 수나, 다각형이 쓰는 정점의 차례가 다르다.
    Topology,
};

// 형상의 코너 법선을 morph에 넣을지다.
enum class MorphShapeNormals : uint8 {
    // 넣지 않는다.
    Ignore,
    // 파일에 있던 법선이다. 차이를 넣는다.
    Authored,
    // 전부나 일부가 리더가 만든 평면 법선이다. 형상에서 평면 법선인 삼각형이 base에서도 모두 평면
    // 법선일 때만 차이를 넣는다. 아니면 부드러운 base가 morph를 켤 때 각져 보인다.
    Generated,
};

// shape의 정점과 다각형이 base와 하나씩 맞는지 본다. 다각형마다 둘레의 정점 번호를 차례대로 견준다.
// 코너 번호·변·삼각형 분할·섹션은 보지 않는다. UE는 정점 수만 본다.
ROCKS_MESHTOOLS_API MorphShapeIssue CompareMorphShape(const MeshSource& shape,
                                                      const MeshSource& base) noexcept;

// shape와 base의 차이를 base의 morph target name으로 쓴다. 정점 위치의 차는 "Morph-<이름>"이고,
// normals가 허락하고 둘 다 코너 법선이 있으면 그 차는 "MorphNormal-<이름>"이다. 같은 값은 넣지
// 않는다. 있던 morph는 바꾼다. "MorphNormal-<이름>"이 없으면 메시 빌드가 법선을 다시 계산한다.
//
// 사용 예:
//   MorphShapeIssue issue;
//   auto written = WriteMorphShape(file.mesh.source, "Smile",
//                                  MorphShapeNormals::Authored, source, &issue);
//   if (!written && issue != MorphShapeIssue::None) { /* 파일의 형상이 다르다 */ }
//
// 오류: 형상이 맞지 않음 InvalidArgument(issue에 까닭 — base는 그대로), 속성 이름이 될 수 없는 name
// InvalidArgument, 할당 실패(base는 일부를 고친 뒤일 수 있어 버린다).
ROCKS_MESHTOOLS_API Result<void> WriteMorphShape(const MeshSource& shape, StringView name,
                                                 MorphShapeNormals normals, MeshSource& base,
                                                 MorphShapeIssue* issue = nullptr) noexcept;

// mesh에 morph target name의 정점이나 코너 속성이 있는지다(이름은 대소문자를 가리지 않는다).
ROCKS_MESHTOOLS_API bool HasMorphShape(const MeshSource& mesh, StringView name) noexcept;

// mesh의 morph target name이 옮기는 원본 정점 수다. 없는 이름이면 0이다.
ROCKS_MESHTOOLS_API uint32 CountMorphVertices(const MeshSource& mesh, StringView name) noexcept;

// from의 morph target name을 to로 옮긴다. to에 있던 것은 바꾼다. from에 없으면 아무것도 하지
// 않는다. 위치의 차를 그대로 옮기므로, 기본 형상이 달라졌으면 morph도 그만큼 따라간다. 오류:
// CompareMorphShape가 다름 InvalidArgument(to는 그대로), 할당 실패(to는 버린다).
ROCKS_MESHTOOLS_API Result<void> CarryMorphShape(const MeshSource& from, StringView name,
                                                 MeshSource& to) noexcept;

} // namespace rocks
