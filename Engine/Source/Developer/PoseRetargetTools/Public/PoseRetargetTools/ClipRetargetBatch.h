#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PoseRetargetTools/ClipRetargetContext.h>
#include <PoseRetargetTools/ClipRetargetPlan.h>
#include <PoseRetargetTools/ClipRetargetRequest.h>

// 클립과 컴포지션 여럿을 다른 메시의 새 에셋으로 만드는 도구다(Docs/Design/PoseRetarget 6.3절,
// 6.4절 — UE UIKRetargetBatchOperation). 편집기의 창과 commandlet이 함께 쓴다. 모두 에셋의 소유
// 스레드에서 부른다.
//
//   ClipRetargetRequest request;
//   request.retarget = retarget;
//   request.sourceMesh = human;
//   request.targetMesh = dwarf;
//   request.assets = chosen;
//   request.suffix = "_Dwarf";
//   ClipRetargetPlan plan(allocator);
//   if (auto planned = PlanClipRetarget(service, request, allocator, plan, &failure); !planned) {
//   ... }
//   // plan.items를 보여 주고 고르게 한다
//   if (auto ran = RunClipRetarget(context, plan, allocator, &failure); !ran) { ... }
namespace rocks {

struct AssetDiagnostic;

// 옮길 에셋을 모두 찾고 새 경로를 정해 out에 둔다. 파일도 열린 에셋도 바꾸지 않는다. 에셋 하나의
// 잘못은 그 줄의 issue다. 오류(Error 로그, failure 진단): 리타깃 에셋이나 메시가 없거나 타입이
// 다르거나 메시에 뼈대가 없음 NotFound·TypeMismatch·InvalidArgument와 여는 오류, 대상 뼈대에
// pose나 슬롯을 더해야 하는데 저장하지 않은 편집이 있음 Busy, 리타깃을 메시에 연결할 수 없음, 그
// 뼈대를 저장할 수 없음 (EditorPackageSet::CheckWritable의 것), OutOfMemory. 실패하면 out은
// 그대로다.
ROCKS_POSERETARGETTOOLS_API Result<void>
PlanClipRetarget(AssetService& service, const ClipRetargetRequest& request, Allocator& allocator,
                 ClipRetargetPlan& out, AssetDiagnostic* failure = nullptr) noexcept;

// plan에서 아직 만들지 않은 줄을 차례로 만들고 저장한다. 에셋 하나가 실패하면 그 줄에 적고(Error
// 로그) 계속한다. allocator는 여러 스레드가 함께 써도 되는 것이어야 한다. 진행은 부른 스레드의
// ProgressScope로 알린다.
//
// 오류(failure 진단): 빈 context InvalidArgument, 리타깃을 만들거나 메시에 연결하지 못함, 대상
// 뼈대를 저장하지 못함, OutOfMemory, 취소 Cancelled. 이때는 이번에 새로 만든 에셋을 지운다.
// 덮어쓴 에셋과 그것이 가리키는 새 클립, 뼈대에 더한 pose와 슬롯은 남는다. 줄의 state가 무엇이
// 남았는지 알려 준다.
//
// 실행하느라 연 패키지는 끝날 때 닫는다. 닫을 메모리가 모자라면 Error 로그를 남기고 열어 둔다.
// 파일과 줄의 state는 그래도 맞고, EditorPackageSet::CloseTemporary로 다시 닫을 수 있다. 열려 있던
// 클립을 덮어썼으면 그 클립이 가리키는 패키지는 열어 둔다.
//
// 클립이 많으면 도중에 에셋 Registry의 GC를 돌린다(ObjectRegistry::Collect). 부르기 전에, 필요한
// 객체는 RootRef나 참조로 붙들어 둔다.
ROCKS_POSERETARGETTOOLS_API Result<void>
RunClipRetarget(const ClipRetargetContext& context, ClipRetargetPlan& plan, Allocator& allocator,
                AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
