#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

// Sparks 런타임 노출 표지(Docs/Design/ScriptRuntime/10-EI2g.ko.md) fixture다: 노출 표지가 있는
// 선언과 없는 선언을 나란히 두어 host 링크 검사(비노출 거부·읽기 노출의 일반 쓰기 거부·생성 쓰기
// 허용)를 본다.

namespace rocks::reflection_fixture {

// 읽기 노출 멤버(fixed), 쓰기 노출 멤버(open), 비노출 멤버(hidden)를 가진 struct다.
ROCKS_STRUCT(ScriptType)
struct ScriptExposurePair {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptReadOnly) int32 fixed = 0;
    ROCKS_PROPERTY(ScriptWritable) int32 open = 0;
    ROCKS_PROPERTY() int32 hidden = 0;
};

// 노출 표지별 필드·함수·계산 속성 접근자를 가진 클래스다. seen은 읽기 노출, open은 쓰기 노출,
// hidden은 비노출 필드, Touch는 노출·Secret은 비노출 함수, View는 getter만 있는 계산 속성(GetView —
// ScriptGetter)이고 Peek·SetView는 접근자 모양이지만 표지가 없다.
ROCKS_CLASS(ScriptType)
class ScriptExposureTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY(ScriptReadOnly) int32 seen = 0;
    ROCKS_PROPERTY(ScriptWritable) int32 open = 0;
    ROCKS_PROPERTY() int32 hidden = 0;
    ROCKS_PROPERTY(ScriptWritable) ScriptExposurePair pair;

    ROCKS_FUNCTION(ScriptCallable) void Touch() noexcept {
        ++open;
    }

    ROCKS_FUNCTION() void Secret() noexcept {
        ++hidden;
    }

    ROCKS_FUNCTION(Pure, ScriptGetter = "View") int32 GetView() const noexcept {
        return seen;
    }

    ROCKS_FUNCTION(Pure) int32 Peek() const noexcept {
        return hidden;
    }

    ROCKS_FUNCTION() void SetView(int32 value) noexcept {
        seen = value;
    }
};

} // namespace rocks::reflection_fixture
