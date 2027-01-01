#pragma once

namespace rocks {

class FoliageEditorMode;

// 패널의 부품들이 나눠 쥐는 모드다. 모드가 끝나면 패널이 null로 바꾼다. 부품은 화면에서 떨어진
// 뒤에도 잠시 살아 있을 수 있으므로 쓸 때마다 본다.
struct FoliagePanelLink {
    FoliageEditorMode* mode = nullptr;
};

} // namespace rocks
