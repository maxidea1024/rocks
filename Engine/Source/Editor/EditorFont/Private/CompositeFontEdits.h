#pragma once

#include "CompositeFontView.h"

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Font/FontCodePointRange.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 고칠 글꼴과 편집 서비스다. 모두 CompositeFontEdits보다 오래 산다.
struct CompositeFontEditArgs {
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    EditorPackageSet* packages = nullptr;
    // 문서의 Font 객체다.
    ObjectHandle font{};
};

// 고치기 시작한 때의 entry다. 묻는 창이 떠 있거나 이름을 고치는 동안 목록이 바뀔 수 있으므로(실행
// 취소, 다른 창) 쓰기 직전에 이름과 face까지 견준다.
struct TypefaceEntryRef {
    FontFamilyRef family{};
    uint32 index = 0;
    TypefaceEntryView seen{};
};

// 조합 글꼴의 편집이다(Docs/Design/Font 17.5절 — UE SCompositeFontEditor의 거래들). 함수 하나가
// 실행 취소 하나이고, 이미 그 값이면 기록을 남기지 않는다. 값의 검사는 하지 않는다: 채우는 중인
// 글꼴도 저장할 수 있어야 하므로 잘못은 패널이 알린다(FD41).
//
// 공통 오류: 읽기 전용 PermissionDenied, 가리킨 것이 사라졌거나 그사이 바뀜 NotFound(아무것도
// 고치지 않는다 — 부르는 쪽은 조용히 버린다), 편집 명령의 거부와 실패.
//
// 사용 예:
//   CompositeFontEdits edits(allocator, {document, commands, packages, font});
//   auto added = edits.AddEntry({});                    // 기본 typeface에 "Font"
//   auto set = edits.SetEntryFace({.index = 0, .seen = shown}, face);
//
// 소유 스레드 전용이다.
class CompositeFontEdits final {
public:
    CompositeFontEdits(Allocator& allocator, const CompositeFontEditArgs& args) noexcept;
    ~CompositeFontEdits() noexcept;

    CompositeFontEdits(const CompositeFontEdits&) = delete;
    CompositeFontEdits& operator=(const CompositeFontEdits&) = delete;

    bool CanEdit() const noexcept;

    // --- entry ---

    // 빈 entry를 끝에 더한다. 이름은 "Font", 쓰고 있으면 "Font_2"부터다. 낸 값은 새 번호다.
    Result<uint32> AddEntry(const FontFamilyRef& family) noexcept;
    // 기본 typeface의 이름 하나를 이 typeface에서 덮는 빈 entry를 더한다. 이미 있는 이름이면
    // AlreadyExists다.
    Result<uint32> AddOverride(const FontFamilyRef& family, Name name) noexcept;
    Result<void> RemoveEntry(const TypefaceEntryRef& entry) noexcept;
    // 이름은 부르는 쪽이 CheckTypefaceEntryName으로 먼저 본다.
    Result<void> RenameEntry(const TypefaceEntryRef& entry, StringView name) noexcept;
    // face를 바꾸고(null이면 비운다) 하위 face 번호를 0으로 한다.
    Result<void> SetEntryFace(const TypefaceEntryRef& entry, ObjectHandle face) noexcept;
    Result<void> SetEntrySubFace(const TypefaceEntryRef& entry, int32 subFaceIndex) noexcept;

    // --- 배율(Fallback·Sub) ---

    // 0 이하이거나 유한하지 않으면 InvalidArgument다.
    Result<void> SetScaling(const FontFamilyRef& family, float scaling) noexcept;
    // 끌어서 바꾸는 동안을 실행 취소 하나로 묶는다. 앞의 끌기가 남아 있으면 Busy다.
    Result<void> BeginScaling(const FontFamilyRef& family) noexcept;
    // 끌기가 없으면 아무것도 하지 않는다.
    void UpdateScaling(float scaling) noexcept;
    Result<void> EndScaling(float scaling) noexcept;
    void CancelScaling() noexcept;

    bool IsScaling() const noexcept {
        return drag_ != 0;
    }

    // --- 보조 typeface ---

    // 빈 보조 typeface를 만들어 목록 끝에 넣는다.
    Result<ObjectHandle> AddSubFamily() noexcept;
    // 목록에서 빼고 객체도 지운다. 빈 자리면 그 자리만 뺀다.
    Result<void> RemoveSubFamily(const FontFamilyRef& family) noexcept;
    Result<void> SetDisplayName(const FontFamilyRef& family, StringView name) noexcept;
    // `;`로 나눈 언어 목록이다. 앞뒤 빈칸과 빈 항목을 버리고 겹친 것은 처음 것만 남긴다.
    Result<void> SetCultures(const FontFamilyRef& family, StringView cultures) noexcept;

    // --- 문자 구간 ---

    // {0, 0}을 끝에 더한다.
    Result<void> AddRange(const FontFamilyRef& family) noexcept;
    // seen은 고치기 시작한 때의 값이다.
    Result<void> RemoveRange(const FontFamilyRef& family, uint32 index,
                             const FontCodePointRange& seen) noexcept;
    Result<void> SetRange(const FontFamilyRef& family, uint32 index, const FontCodePointRange& seen,
                          const FontCodePointRange& range) noexcept;

private:
    // object의 최상위 필드 하나를 write로 고친다. write는 바뀌었는지를 준다.
    // family가 지금 글꼴에 있는지다. 없으면(지워졌다) NotFound다. 지워진 객체도 실행 취소를 위해
    // 살아 있으므로 객체의 조회로는 알 수 없다.
    Result<void> CheckListed(const FontFamilyRef& family) const noexcept;
    template <class T, class Write>
    Result<void> EditObject(ObjectHandle object, StringView field, StringView title,
                            uint64 transaction, Write&& write) noexcept;
    // family의 typeface를 고친다.
    template <class Write>
    Result<void> EditTypeface(const FontFamilyRef& family, StringView title,
                              Write&& write) noexcept;
    template <class Write>
    Result<void> EditEntry(const TypefaceEntryRef& entry, StringView title, Write&& write) noexcept;
    template <class Write>
    Result<void> EditSub(const FontFamilyRef& family, StringView field, StringView title,
                         Write&& write) noexcept;
    Result<uint32> AppendEntry(const FontFamilyRef& family, Name name, StringView title) noexcept;

    Allocator& allocator_;
    CompositeFontEditArgs args_;
    // 끄는 중인 배율의 거래 번호다(0이면 없다).
    uint64 drag_ = 0;
};

} // namespace rocks::editor
