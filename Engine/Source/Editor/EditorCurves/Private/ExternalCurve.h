#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks {

class CurveAsset;

} // namespace rocks

namespace rocks::editor {

class FieldHandle;
struct AssetOperationReport;

// 커브 원천과 외부 곡선 에셋 사이의 읽기와 옮기기다(Docs/Design/RocksStrata 29.8절 ST6d23).

// 커브 원천에서 외부 곡선 참조의 멤버 도구 이름이다.
inline constexpr StringView ExternalCurveMember = "asset";

// 원천 형식 source가 받는 곡선 에셋의 형식이다. 커브 원천이 아니면 0이다.
TypeId ExternalCurveType(TypeId source) noexcept;

// 참조 asset이 가리키는 곡선 에셋이다. 비었거나 풀리지 않으면 null이다. row는 그 참조를 읽은 행이나
// 그 struct 행이다. 다음 에셋 작업까지만 쓴다.
const CurveAsset* FindExternalCurve(const FieldHandle& row, ObjectHandle asset) noexcept;

// 외부 곡선의 모든 성분을 원천 행 source의 인라인 곡선에 복사하고 참조를 비운다. title 이름의
// 되돌리기 하나다. 대상은 하나여야 한다. 실패하면 바뀐 것이 없다. 오류: 커브 원천이 아님
// InvalidArgument, 외부 곡선을 읽지 못함 NotFound, FieldHandle::BeginEdit의 오류, 명령의 거부
// PermissionDenied(까닭은 Inspector가 적는다).
//
// 사용 예:
//   (void)ConvertToInternalCurve(args.handle.Parent(), "Convert to Internal Curve");
Result<void> ConvertToInternalCurve(const FieldHandle& source, StringView title) noexcept;

// 원천 행 source의 인라인 곡선을 담은 새 곡선 에셋을 path에 만들고 저장한다. 원천은 바꾸지 않는다.
// 성공하면 report.id가 새 에셋이다. 오류: 커브 원천이 아니거나 대상이 하나가 아님 InvalidArgument,
// 프로젝트가 열리지 않음 NotReady, 이미 쓰는 경로 AlreadyExists, 그 밖은
// EditorAssetSession::CreateAsset과 같다.
Result<void> CreateExternalCurve(const FieldHandle& source, StringView path,
                                 AssetOperationReport& report) noexcept;

} // namespace rocks::editor
