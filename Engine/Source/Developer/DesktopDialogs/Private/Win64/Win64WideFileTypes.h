#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Platform/Win64/WideString.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <ShObjIdl.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 파일 대화상자의 형식 필터 표다(Docs/Design/RocksStrata 27장 STD97).
namespace rocks::desktop_dialogs {

// 형식 필터의 UTF-16 문자열과 COM 표다(specs가 labels·patterns 버퍼를 가리킨다 — 함께 산다).
struct WideFileTypes {
    explicit WideFileTypes(Allocator& allocator) noexcept
        : labels(allocator), patterns(allocator), specs(allocator) {
    }

    Array<platform::windows::WideString> labels;
    Array<platform::windows::WideString> patterns;
    Array<COMDLG_FILTERSPEC> specs;
};

} // namespace rocks::desktop_dialogs
