#pragma once

namespace rocks::editor {

class MeshEditorWindow;
class TransactionHistory;
struct PanelSelfCheckContext;

// 셸 self-test의 Skeleton Tree 검사다(Docs/Design/MeshEditor 17.4절): 본이 있는 메시의 트리가 본을
// 보이고, 하나를 고르면 그 행이 골라지는지 본 뒤 캡처한다. 고른 것은 되돌린다. context가
// 프레임·캡처 함수를 주지 않으면 아무것도 하지 않고 참이다. 실패는 항목마다 Error 로그와 거짓이다.
bool CheckSkeletonTree(MeshEditorWindow& window, const PanelSelfCheckContext& context) noexcept;

// 셸 self-test의 스킨 메시 viewport 검사다(17.5절): 본을 모두 골라 이름과 함께 그린 화면과 펼친
// Bones 메뉴를 캡처하고, 그린 본을 진짜 클릭으로 고른다. 고른 것과 보기는 되돌리고, 사용자 설정은
// 고치지 않는다. 나머지는 CheckSkeletonTree와 같다.
bool CheckSkeletalMeshView(MeshEditorWindow& window, const PanelSelfCheckContext& context) noexcept;

// 셸 self-test의 본 자세 검사다(17.13절): 첫 본을 돌려 gizmo와 Details 탭을 함께 캡처하고 실행
// 취소한다. 고칠 수 없는 스켈레톤에서도 한다. 나머지는 CheckSkeletonTree와 같다.
bool CheckSkeletonBonePose(MeshEditorWindow& window, TransactionHistory& history,
                           const PanelSelfCheckContext& context) noexcept;

// 셸 self-test의 소켓 검사다(17.8절): 첫 본에 소켓을 더해 gizmo와 Details 탭을 함께 캡처하고 실행
// 취소한다. 스켈레톤을 고칠 수 없으면 건너뛰고 Info를 남긴다. 나머지는 CheckSkeletonTree와 같다.
bool CheckSkeletonSocket(MeshEditorWindow& window, TransactionHistory& history,
                         const PanelSelfCheckContext& context) noexcept;

// 셸 self-test의 가상 본과 "Translation Retargeting" 열 검사다(17.9절): 첫 본에서 다른 본으로 가는
// 가상 본을 더하고 열을 켜서 캡처한 뒤, 실행 취소하고 열을 끈다. 스켈레톤을 고칠 수 없으면 건너뛰고
// Info를 남긴다. 나머지는 CheckSkeletonTree와 같다.
bool CheckSkeletonRetargeting(MeshEditorWindow& window, TransactionHistory& history,
                              const PanelSelfCheckContext& context) noexcept;

// 셸 self-test의 "Blend Profile" 열 검사다(17.9절 MX9e3): Weight 프로필 하나를 만들어 첫 본에 값을
// 쓰고, 칸과 열린 머리글 메뉴와 이름을 고치는 머리글을 캡처한 뒤, 실행 취소하고 열을 끈다.
// 스켈레톤을 고칠 수 없으면 건너뛰고 Info를 남긴다. 나머지는 CheckSkeletonTree와 같다.
bool CheckSkeletonBlendProfiles(MeshEditorWindow& window, TransactionHistory& history,
                                const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
