#pragma once

namespace rocks::editor {

// Inspector 사용자 설정이다(Docs/Design/RocksStrata 29장 ST6d2c2 — UE는 보기마다가 아니라 편집기
// 설정 하나). Inspector 모듈이 하나를 쥐고 보기·원본에 준다(InspectorViewArgs::settings — 설정은
// 보기보다 오래 산다). 같은 설정을 쓰는 다른 보기는 다음 다시 보이기에 따른다. 파일 저장은 29.7절
// 사용자 설정 후속이다. 소유 스레드(편집기 UI 스레드) 전용이다.
//
// 사용 예:
//   InspectorUserSettings settings;
//   (void)view->Initialize({.editors = &editors, .settings = &settings});
struct InspectorUserSettings {
    // 배율 잠금이다(UE SelectionDetails.PreserveScaleRatio — 기본 꺼짐). 켜면 비율 행(Actor
    // Transform의 Scale 행)의 한 축을 바꿀 때 대상마다 다른 축을 같은 비율로 맞춘다(새 값 / 옛 값 —
    // 옛 값이 0 근처면 다른 축은 그대로). 이름 칸 잠금 버튼이 바꾼다.
    bool preserveScaleRatio = false;
};

} // namespace rocks::editor
