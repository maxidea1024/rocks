#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks::editor {

class InspectorSource;

// 여러 대상 값 읽기의 결과다(Docs/Design/RocksStrata 29.4절 3 — UE FPropertyAccess). Single이면
// 모든 대상의 값이 같고, Multiple이면 대상마다 값이 다르다(값 칸은 "Multiple Values" 모양).
enum class InspectorValueState : uint8 {
    Single,
    Multiple
};

// Inspector 행 하나의 값 연결이다(Docs/Design/RocksStrata 29장 STD109 — UE IPropertyHandle). 원본과
// 행 키만 쥐고, 부를 때마다 원본이 지금 마디를 다시 찾는다(원본이 다시 지어 행이 없어졌으면
// NotFound). 값 칸 공장·사용자 정의는 이것만으로 값을 읽고 쓴다. 원본보다 오래 쓰지 않는다(값
// 칸은 원본이 만든 격자 행 안에 산다). 쓰기(Set·끌기)·컨테이너·되돌리기는 ST6b2 이후 단계가
// 더한다.
//
// 사용 예:
//   FieldValue value(allocator);
//   auto read = handle.Read(value);
//   if (read && read.Value() == InspectorValueState::Multiple) { /* "Multiple Values" */ }
class ROCKS_INSPECTOR_API FieldHandle {
public:
    FieldHandle() noexcept = default;
    FieldHandle(InspectorSource& source, uint64 key) noexcept : source_(&source), key_(key) {
    }

    // 원본에 이 키의 필드 행(단일 값·struct)이 있는지다.
    bool IsValid() const noexcept;

    uint64 Key() const noexcept {
        return key_;
    }

    // 잎 필드 스키마다(없는 행·범주 행은 null). 원본이 다시 지을 때까지 유효하다.
    const FieldSchema* Field() const noexcept;

    // 모든 대상의 값을 읽는다. 성공하면 out은 첫 대상의 값이고(out의 allocator로 복사) 결과는 같음
    // 여부다. 오류: 없는 행 NotFound, 값이 아닌 행(범주·struct) Unsupported, 대상 하나라도 읽지
    // 못하면 그 경로 읽기 오류(PathRead — out은 그대로).
    Result<InspectorValueState> Read(FieldValue& out) const noexcept;

private:
    InspectorSource* source_ = nullptr;
    uint64 key_ = 0;
};

} // namespace rocks::editor
