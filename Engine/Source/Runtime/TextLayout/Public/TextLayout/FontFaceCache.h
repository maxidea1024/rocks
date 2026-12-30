#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <TextLayout/FontDistanceFieldSettings.h>
#include <TextLayout/FontFaceId.h>
#include <TextLayout/TextBackend.h>

// face 기술(FontFaceDesc)마다 face 하나를 두고, 처음 쓸 때 연다(Docs/Design/Font 13.3절 — UE
// FCompositeFontCache::FontFaceMap). backend와 연 face를 소유한다. 조합 글꼴
// (ResolvedCompositeFont) 여럿이 cache 하나를 함께 쓰면 같은 기술의 face와 글리프를 함께 쓴다.
//
// 사용 예:
//   auto faces = text::FontFaceCache::TryCreate(allocator, Move(backend));
//   auto font = text::ResolvedCompositeFont::TryCreate(allocator, *faces.Value(), spec);
//   auto selection = font.Value()->Select('A', "Regular", text::FontFallback::None);
//   auto face = faces.Value()->Open(selection.face);
//   auto metrics = face.Value()->Metrics(24.0f, 1.0f);
//
// 스레드: 만든 스레드에서만 쓴다(Acquire·Open은 다른 스레드에서 부르면 WrongThread다). Backend()의
// GenerateDistanceField만 다른 스레드에서 불러도 된다.
// 수명: 이 cache로 만든 조합 글꼴과 GlyphCache보다 오래 살아야 한다(남은 참조가 있는데 부수면
// Fatal이다).
namespace rocks::text {

// face의 글꼴 이름과 style 이름이다(예: "Roboto"·"Bold Italic"). 다음
// Acquire·Open·ReleaseUnused까지 유효하다.
struct FontFaceName {
    StringView family;
    StringView style;
};

class ROCKS_TEXTLAYOUT_API FontFaceCache {
public:
    // backend의 소유를 넘겨받는다. backend가 비면 InvalidArgument, 할당 실패는 OutOfMemory다.
    static Result<UniquePtr<FontFaceCache>> TryCreate(Allocator& allocator,
                                                      UniquePtr<TextBackend> backend) noexcept;

    // TryCreate가 쓴다(backend는 비지 않아야 한다).
    FontFaceCache(Allocator& allocator, UniquePtr<TextBackend>&& backend) noexcept;
    ~FontFaceCache() noexcept;

    FontFaceCache(const FontFaceCache&) = delete;
    FontFaceCache& operator=(const FontFaceCache&) = delete;

    TextBackend& Backend() const noexcept {
        return *backend_;
    }

    // desc의 칸을 얻고 참조를 하나 더한다. 같은 기술의 칸이 있으면 그것이다. face는 열지 않는다.
    // desc.data가 비었거나 거리장 설정이 잘못되었으면(IsValidFontDistanceFieldSettings 거짓)
    // InvalidArgument, 할당 실패는 OutOfMemory다. 성공마다 Release를 한 번 부른다.
    Result<FontFaceId> Acquire(const FontFaceDesc& desc) noexcept;

    // Acquire의 참조를 하나 놓는다. 참조가 없어진 칸은 바로 없애지 않는다 — 이미 셰이핑한 글리프가
    // 가리킬 수 있어 다음 ReleaseUnused(글리프 cache를 비울 때)가 없앤다. 참조가 없는 칸이나 옛
    // 번호는 Fatal이다.
    void Release(FontFaceId id) noexcept;

    // 칸의 face다(닫혀 있으면 연다). 돌려준 포인터는 다음 ReleaseUnused나 이 cache를 부술 때까지
    // 유효하다. 오류: 빈·옛 번호 NotFound, 다른 스레드 WrongThread, 열기 실패는 backend 오류다.
    // 열기 실패와 연 뒤에 잃은 face(BackendFace::Failure)는 칸이 기억하고 Error 로그를 한 번
    // 남긴다 — 다시 부르면 읽지 않고 같은 오류를 준다. IsRetryable 오류는 기억하지 않고 다음 호출이
    // 다시 연다. 비동기 읽기를 켰고(SetAsyncLoading) 지연 자료를 아직 읽지 못했으면 읽기를 시작하고
    // NotReady를 준다 — 로그를 남기지 않는다.
    Result<BackendFace*> Open(FontFaceId id) noexcept;

    // Open과 같지만 비동기 읽기를 켰어도 다 읽을 때까지 기다린다(NotReady를 주지 않는다 — 오류를
    // 그 자리에서 알아야 하는 ResolvedCompositeFont::OpenAll이 쓴다).
    Result<BackendFace*> OpenBlocking(FontFaceId id) noexcept;

    // 지연 자료(FontFaceDataKind::Deferred)를 기다리지 않고 읽을지다(ui.font.async_lazy_load,
    // 처음은 거짓). wake는 자료 하나를 다 읽을 때마다 부른다(FontFaceData::BeginLoad). 끄면 다음
    // Open이 진행 중인 읽기가 끝나기를 기다린다.
    void SetAsyncLoading(bool enabled, FontLoadWake wake) noexcept {
        asyncLoading_ = enabled;
        loadWake_ = wake;
    }

    // Open이 NotReady를 준 뒤 아직 CollectLoadedFaces가 거두지 않은 칸이 있는지다. 다 읽었어도
    // 거두기 전이면 참이다.
    bool IsLoading() const noexcept;

    // 기다리던 읽기가 끝난 칸 수를 주고 그 칸의 기다림을 푼다(성공과 실패를 가리지 않는다). 0이
    // 아니면 글자를 다시 셰이핑한다 — 그때 Open이 열거나 실패를 준다. 다른 스레드에서 부르면
    // 0이다.
    uint32 CollectLoadedFaces() noexcept;

    // 기다리는 읽기가 모두 끝날 때까지 기다린다(캡처·시험). 반영은 CollectLoadedFaces가 한다. 다른
    // 스레드에서 부르면 하는 일이 없다.
    void WaitForLoads() noexcept;

    // 다시 시도하면 성공할 수 있어 칸이 기억하지 않는 오류인지다(OutOfMemory·Cancelled·
    // ShuttingDown·NotReady). 이 오류를 받은 셰이핑은 다른 face로 넘어가지 않고 실패한다.
    static bool IsRetryable(ErrorCode error) noexcept {
        return IsRetryableFontError(error);
    }

    // 연 뒤에 읽기 오류로 잃은 face를 찾아 실패로 기억하고(Open과 같다) 이번에 새로 찾은 수를
    // 준다. Open이 먼저 찾은 것은 들지 않는다 — 그 사이 잃었는지는 LostFaceCount로 본다. 다른
    // 스레드에서 부르면 0이다.
    uint32 CollectLostFaces() noexcept;

    // 지금까지 잃은 face 수다(줄지 않는다). 오르면 이미 셰이핑한 글자가 잃은 face를 가리킬 수
    // 있으므로 다시 셰이핑한다(FontText::BeginFrame).
    uint64 LostFaceCount() const noexcept {
        return lostFaces_;
    }

    // face의 style 이름이다(예: "Bold Italic" — 속성 best match가 쓴다). 닫혀 있으면 연다. 오류는
    // Open과 같다. 돌려준 글자는 다음 Acquire·ReleaseUnused까지 유효하다.
    Result<StringView> StyleName(FontFaceId id) noexcept;

    // face의 이름이다(진단). face를 열지 않는다 — 연 적이 없거나 빈·옛 번호면 두 이름이 비어 있다.
    FontFaceName Name(FontFaceId id) const noexcept;

    // 칸의 거리장 설정이다(글자 경로가 글리프마다 래스터 방식을 고른다). 빈·옛 번호면 꺼진
    // 기본값이다.
    FontDistanceFieldSettings DistanceFieldSettings(FontFaceId id) const noexcept;

    // 번호가 지금 칸을 가리키는지다(열렸는지는 보지 않는다).
    bool Contains(FontFaceId id) const noexcept {
        return entries_.IsValid(id);
    }

    // 참조가 없는 칸을 없앤다(번호는 옛 번호가 된다). closeFaces면 참조가 있어도 앞 ReleaseUnused
    // 뒤로 쓰지 않은 face를 닫는다(번호는 그대로고 다음 Open이 다시 연다). 잃은 face는 늘 닫는다
    // (실패는 기억한다). 글리프 cache를 비운
    // 바로 뒤에 부른다(UE Slate.UnloadFreeTypeDataOnFlush — Docs/Design/Font 13.3절).
    void ReleaseUnused(bool closeFaces) noexcept;

    // 칸 수와 연 face 수다(진단·시험). 잃은 face는 세지 않는다.
    usize FaceCount() const noexcept {
        return entries_.Size();
    }

    usize OpenFaceCount() const noexcept;

private:
    struct Entry {
        Entry(Allocator& allocator, const FontFaceDesc& faceDesc) noexcept
            : desc(faceDesc), family(allocator), style(allocator) {
        }

        FontFaceDesc desc;
        UniquePtr<BackendFace> face;
        // 처음 열 때 읽은 이름이다(닫아도 남는다).
        String family;
        String style;
        // 기억한 열기 실패나 face를 잃은 오류다(None이면 아직 열지 않았거나 열려 있다). 잃은 face의
        // 객체는 이미 돌려준 포인터가 있을 수 있어 다음 ReleaseUnused까지 둔다.
        ErrorCode error = ErrorCode::None;
        uint32 references = 0;
        // 마지막 ReleaseUnused 뒤에 Open이 이 face를 돌려주었다.
        bool used = false;
        // Open이 NotReady를 주었다(CollectLoadedFaces가 지운다).
        bool loading = false;
    };

    bool IsOwnerThread() const noexcept;
    // 다시 시도할 수 없는 실패를 칸에 기억하고 로그를 남긴다.
    void RememberFailure(Entry& entry, ErrorCode error) noexcept;
    Result<BackendFace*> OpenEntry(FontFaceId id, bool wait) noexcept;
    // 연 face를 잃었으면 기억하고 참이다.
    bool CollectLost(Entry& entry) noexcept;

    Allocator& allocator_;
    UniquePtr<TextBackend> backend_;
    SlotArray<Entry> entries_;
    uint64 ownerThread_;
    uint64 lostFaces_ = 0;
    bool asyncLoading_ = false;
    FontLoadWake loadWake_ = nullptr;
};

} // namespace rocks::text
