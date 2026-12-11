#pragma once

#include "../Common/OsFileDragSession.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <ole2.h>
#include <shellapi.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

// 드롭 대상이 자기 창에 묻는 것이다(Win64Window가 구현한다 — Docs/Design/UiToolkit 36.9절).
class Win64FileDropHost {
public:
    // 클라이언트 좌표 변환에 쓸 창이다.
    virtual HWND DropWindow() const noexcept = 0;
    // 단계 규칙과 처리기다.
    virtual OsFileDragSession& DropSession() noexcept = 0;

protected:
    ~Win64FileDropHost() = default;
};

// HDROP의 파일 경로를 UTF-8로 읽어 paths 뒤에 붙인다(OLE 대상과 WM_DROPFILES가 함께 쓴다). 실패마다
// Warning을 남긴다: 경로를 읽지 못하면 DependencyFailed, UTF-8로 바꾸지 못하면 CorruptData, 저장
// 실패는 OutOfMemory, 읽을 경로가 하나도 없으면 NotFound다(빈 경로 항목은 Warning 후 건너뛴다).
Result<void> ReadDroppedFilePaths(HDROP drop, Allocator& allocator, Array<String>& paths) noexcept;

// Windows OLE 파일 드롭 대상이다(UE FWindowsDragDropTarget 대응). OLE가 참조를 쥔 동안 창보다 오래
// 살 수 있어 참조 계수로 수명을 관리한다(창은 Detach 뒤 Release). 단계 판정은 OsFileDragSession이
// 하고 이 객체는 원본 형식(CF_HDROP)·허용 효과(DROPEFFECT_COPY)·좌표·경로만 바꿔 넘긴다. 경로는
// DragEnter에서 이름만 읽어 세션에 빌려 주고(UE DecipherOLEData — 36.10절 개정 4) Drop에서 다시
// 읽는다. 효과는 복사만이다(36.9절 — 수정 키는 보지 않는다).
class Win64FileDropTarget final : public IDropTarget {
public:
    Win64FileDropTarget(Allocator& allocator, Win64FileDropHost& host) noexcept;

    // 창이 사라질 때 부른다(이후 콜백은 받아들이지 않는다).
    void Detach() noexcept;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD keys, POINTL point,
                                        DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL point, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD keys, POINTL point,
                                   DWORD* effect) override;

private:
    // 화면 점을 창 클라이언트 점으로 바꾼다(실패하면 거짓).
    bool ToClient(POINTL screen, IntVec2& client) const noexcept;

    Allocator& allocator_;
    Win64FileDropHost* host_;
    // DragEnter에서 읽은 경로다(세션이 빌려 쥔다 — Leave·Drop 뒤 비운다).
    Array<String> enterPaths_;
    ULONG references_ = 1;
};

} // namespace rocks::platform
