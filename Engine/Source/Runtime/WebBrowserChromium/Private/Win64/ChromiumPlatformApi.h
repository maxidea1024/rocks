#pragma once

// CEF 형 헤더(cef_types_win.h)가 windows.h를 열므로 Windows 헤더 쌍 안에 둔다(windows-macro-leak
// 정책).
#include <Platform/Win64/WindowsHeadersBegin.h>

#include <include/capi/cef_app_capi.h>
#include <include/capi/cef_browser_capi.h>
#include <include/capi/cef_client_capi.h>
#include <include/capi/cef_parser_capi.h>
#include <include/cef_api_hash.h>

#include <Platform/Win64/WindowsHeadersEnd.h>
