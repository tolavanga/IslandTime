#pragma once
#include "platform.hpp"
#include <uiautomation.h>
#include <wrl/client.h>
#include <cwctype>
namespace notifications {
using Microsoft::WRL::ComPtr;
struct Toast {
    std::wstring source, text, action;
    HWND origin = nullptr;
};
inline std::wstring fold(std::wstring text) {
    for (auto &ch : text)
        ch = std::towlower(ch);
    return text;
}
inline bool shellPopup(HWND win) {
    wchar_t cls[128]{};
    GetClassNameW(win, cls, 128);
    return !wcscmp(cls, L"Windows.UI.Core.CoreWindow") || !wcscmp(cls, L"Xaml_WindowedPopupClass") ||
           !wcscmp(cls, L"Windows.UI.Composition.DesktopWindowContentBridge");
}
inline bool callPopup(HWND win) {
    wchar_t title[192]{};
    GetWindowTextW(win, title, 192);
    auto text = fold(title);
    return text.find(L"incoming call") != std::wstring::npos ||
           text.find(L"входящий звонок") != std::wstring::npos;
}
// Inspect the visible Windows banner, keeping neither message bodies nor automation nodes on disk.
// Re-read both text and button at invocation so a later toast cannot inherit an old action.
inline Toast read(HWND win, const Toast *invoke = nullptr) {
    Toast result;
    if (!IsWindowVisible(win) || (!shellPopup(win) && !callPopup(win)))
        return result;
    auto exe = fold(island::fs::path(island::processPath(win)).filename().wstring());
    bool shell = exe == L"shellexperiencehost.exe" || exe == L"shellhost.exe";
    if (!shell) {
        if (!callPopup(win))
            return result;
        if (exe == L"telegram.exe")
            result.source = L"Telegram";
        else if (exe == L"discord.exe")
            result.source = L"Discord";
        else
            return result;
    }
    ComPtr<IUIAutomation> automation;
    ComPtr<IUIAutomationElement> root;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&automation))) ||
        FAILED(automation->ElementFromHandle(win, &root)) || !root)
        return result;
    ComPtr<IUIAutomationCondition> yes;
    ComPtr<IUIAutomationElementArray> nodes;
    if (FAILED(automation->CreateTrueCondition(&yes)) ||
        FAILED(root->FindAll(TreeScope_Descendants, yes.Get(), &nodes)) || !nodes)
        return result;
    int count = 0;
    nodes->get_Length(&count);
    // Notification Center can contain different conversations. Only accept one small banner.
    if (count > 64)
        return result;
    std::vector<std::wstring> lines;
    ComPtr<IUIAutomationElement> button;
    for (int i = 0; i < count; ++i) {
        ComPtr<IUIAutomationElement> el;
        if (FAILED(nodes->GetElement(i, &el)) || !el)
            continue;
        CONTROLTYPEID type = 0;
        BSTR raw = nullptr;
        BOOL off = TRUE;
        el->get_CurrentIsOffscreen(&off);
        if (off || FAILED(el->get_CurrentName(&raw)) || !raw)
            continue;
        std::wstring label(raw, SysStringLen(raw));
        SysFreeString(raw);
        if (label.empty())
            continue;
        el->get_CurrentControlType(&type);
        auto lower = fold(label);
        if (lower == L"telegram" || lower == L"telegram desktop")
            result.source = L"Telegram";
        else if (lower == L"discord")
            result.source = L"Discord";
        else if (type == UIA_TextControlTypeId && std::find(lines.begin(), lines.end(), label) == lines.end())
            lines.push_back(label);
        if (type == UIA_ButtonControlTypeId &&
            (lower == L"ответить на звонок" || lower == L"принять" || lower == L"принять звонок" ||
             lower == L"answer" || lower == L"accept" || lower == L"answer call")) {
            button = el;
            result.action = label;
        }
    }
    if (result.source.empty() || lines.empty())
        return {};
    result.text = lines.front();
    if (lines.size() > 1)
        result.text += L" · " + lines[1];
    result.origin = win;
    if (invoke && invoke->source == result.source && invoke->text == result.text &&
        invoke->action == result.action && button) {
        ComPtr<IUIAutomationInvokePattern> pattern;
        if (SUCCEEDED(button->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(&pattern))) && pattern)
            pattern->Invoke();
    }
    return result;
}
} // namespace notifications
