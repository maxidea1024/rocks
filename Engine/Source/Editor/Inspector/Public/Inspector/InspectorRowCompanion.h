#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

struct InspectorValueArgs;

// Inspector 행 하나와 함께 사는 객체다(Docs/Design/RocksStrata 29.8절 ST6d23 STD418 — UE
// IPropertyTypeCustomization 객체의 수명). 격자는 화면 밖 행의 값 칸을 버리므로, 칸보다 오래 살아야
// 하는 것(행이 연 창, 보기 설정)을 여기에 둔다.
//
// 수명: Inspector 원본이 쥔다. 표를 다시 지어도 같은 행이 있으면 남는다. 대상이 바뀌거나, 행이
// 없어지거나, 행의 값 형식이 바뀌면 부순다. 부술 때 원본은 살아 있고 그 행의 끌기는 이미 취소됐다.
//
// 사용 예(값 칸 공장):
//   auto* row = args.handle.Companion() != nullptr && args.handle.Companion()->Kind() == "Curve"
//                   ? static_cast<CurveRow*>(args.handle.Companion())
//                   : nullptr;
//   if (row == nullptr) { ... (void)args.handle.SetCompanion(Move(made)); }
class InspectorRowCompanion {
public:
    virtual ~InspectorRowCompanion() = default;
    // 만든 쪽이 정한 이름이다. 형 변환 앞에 본다.
    virtual StringView Kind() const noexcept = 0;
    // 값을 다시 읽은 뒤마다 부른다. 칸이 화면에 없어도 부르고, 그 행을 끄는 동안에는 부르지
    // 않는다. 안에서 행의 값을 고치거나 대상을 바꾸지 않는다. 오류는 원본이 Warning으로 남긴다.
    virtual Result<void> Refresh(const InspectorValueArgs& args) noexcept = 0;
};

} // namespace rocks::editor
