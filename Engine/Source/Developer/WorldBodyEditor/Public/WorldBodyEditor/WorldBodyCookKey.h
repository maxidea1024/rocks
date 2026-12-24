#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/TypeRegistry.h>
#include <WorldBody/WorldBody.h>

// 본문 에셋(레벨·prefab) 쿠킹 처리기의 유도 키 입력이다(Docs/Design/Prefab/29-Pf8Cook.ko.md
// 16.37.2절 C8 — 레벨 처리기와 prefab 처리기가 같은 행을 쓴다).
namespace rocks {

// 본문 타입마다 Cooked 지문 행을 쓰고, 지문을 명령 동안 타입별로 기억한다. 한 스레드에서 쓴다(쿠킹
// 실행기와 같다 — 기억이 바뀐다). 처리기가 멤버로 쥔다.
//
// 사용 예(처리기 WriteDerivedKey):
//   Array<TypeId> bodyTypes(allocator);
//   auto invalid = AppendWorldBodyTagTypes(entry, LevelBodyTypeTagKey, bodyTypes);
//   if (auto written = rows_.Write(writer, bodyTypes); !written) { return written.Error(); }
class ROCKS_WORLDBODYEDITOR_API WorldBodyCookKeyRows {
public:
    explicit WorldBodyCookKeyRows(Allocator& allocator) noexcept;

    WorldBodyCookKeyRows(const WorldBodyCookKeyRows&) = delete;
    WorldBodyCookKeyRows& operator=(const WorldBodyCookKeyRows&) = delete;

    // 지문을 구할 등록소를 건다(다른 등록소면 기억을 비운다).
    void Bind(TypeRegistry* types) noexcept;

    // 기억한 지문을 비운다. 같은 등록소라도 타입 등록이 바뀌면(Sparks 프로그램을 갈아 끼움) 부른다.
    void Clear() noexcept {
        cached_.Clear();
    }

    TypeRegistry* Types() const noexcept {
        return types_;
    }

    // types를 Guid 순으로 정렬하고 중복을 하나로 줄인 뒤 행을 쓴다: 목록 길이, 타입마다 Guid와
    // 상태 — 지문을 구했으면 0·스키마 버전·Cooked 클래스 기본값 지문·subobject 지문 목록·
    // EditorOnly 표지, 못 구했으면(미등록·기본값 레코드 실패) 1·오류 코드(키를 막지 않는다 — 쿠킹이
    // 그 진단으로 실패한다). 오류: 등록소 없음 InvalidArgument, 할당 실패.
    Result<void> Write(NuggetKeyWriter& writer, Array<TypeId>& types) const noexcept;

private:
    struct Cached {
        explicit Cached(Allocator& allocator) noexcept : value(allocator) {
        }

        TypeId type{};
        ErrorCode error = ErrorCode::None;
        WorldTypeFingerprint value;
    };

    // type의 기억한 지문이다(없으면 구해 넣는다). 오류: 할당 실패(지문 실패는 행의 error).
    Result<const Cached*> Find(TypeId type) const noexcept;

    Allocator* allocator_;
    TypeRegistry* types_ = nullptr;
    // 타입 Guid 순이다.
    mutable Array<Cached> cached_;
};

// entry의 tagKey 태그 값(TypeId Guid 문자열)을 out 끝에 더하고 해석하지 못한 값 수를 돌려준다.
// 오류: 할당 실패.
ROCKS_WORLDBODYEDITOR_API Result<uint32> AppendWorldBodyTagTypes(const AssetIndexEntry& entry,
                                                                 StringView tagKey,
                                                                 Array<TypeId>& out) noexcept;

// starts에서 색인 Hard 의존을 따라 걸은 에셋을 out에 담는다(starts 포함, 처음 만난 순 — 중복
// 없음). representative가 0이 아니면 대표 타입(AssetIndexEntry::type)이 그것인 항목만 따라간다(그
// 밖 항목은 담지도 걷지도 않는다 — starts도 같다). 색인에 없는 에셋은 담고 더 걷지 않는다
// (representative가 있으면 담지 않는다). 담는 수가 limit을 넘으면 CapacityExceeded다. out은 들어올
// 때 비운다.
//
// 사용 예(prefab 처리기 — 구성 닫힘):
//   Array<AssetId> closure(allocator);
//   auto walked = CollectIndexHardClosure(index, {&entry.id, 1}, prefabType, limit, closure);
//
// 오류: 한도 넘음 CapacityExceeded, 색인 조회 오류(NotFound 밖), 할당 실패.
ROCKS_WORLDBODYEDITOR_API Result<void> CollectIndexHardClosure(const AssetIndex& index,
                                                               Span<const AssetId> starts,
                                                               TypeId representative, usize limit,
                                                               Array<AssetId>& out) noexcept;

} // namespace rocks
