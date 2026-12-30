#pragma once

#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>

namespace rocks::editor {

// 설정 화면 절 하나의 대리 객체다(Docs/Design/RocksStrata 31장 STD129 — UE가 설정 클래스 CDO를
// 디테일 보기에 넣는 자리). 설정 문서가 자기 Registry에 절마다 하나 만들고, value에 그 설정 struct
// 값 사본을 담는다. FlattenStruct라 담긴 멤버가 Inspector 범주 자리에 선다. 값을 바꾸는 길은 편집
// 명령(Transaction)과 설정 문서의 기록 없는 다시 읽기뿐이다.
ROCKS_CLASS()
class SettingsSectionObject final : public Object {
    ROCKS_GENERATED_BODY()

public:
    // 올린 멤버는 자기 Category에 선다(이 범주는 멤버 범주가 struct 표시 이름과 같을 때만 쓰인다).
    ROCKS_PROPERTY(Edit, Category = "Settings", FlattenStruct) InstancedStruct<> value;
};

} // namespace rocks::editor
