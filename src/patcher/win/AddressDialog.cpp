#include "AddressDialog.h"

#include <commctrl.h>
#include <vector>
#include "../../i18n/I18n.h"
#include "../Palette.h"
#include "../PatchList.h"
#include "WinKit.h"

using smas::i18n::tr;

namespace smas {
namespace patcher {

namespace {

constexpr WORD kField = 100;
constexpr WORD kProblem = 101;
constexpr WORD kButtonClass = 0x0080;       // the numbers a dialog template has for the usual controls
constexpr WORD kEditClass = 0x0081;
constexpr WORD kStaticClass = 0x0082;
constexpr WORD kFontPoints = 9;

// Sizes in dialog units, which follow the font.
constexpr short kWidth = 230;
constexpr short kHeight = 68;
constexpr short kMargin = 10;
constexpr short kFieldHeight = 14;
constexpr short kProblemTop = 28;
constexpr short kProblemHeight = 10;
constexpr short kButtonWidth = 54;
constexpr short kButtonGap = 6;
constexpr short kButtonTop = kHeight - kMargin - kFieldHeight;

// A dialog template in memory: words, each control beginning at a multiple of four bytes.
struct Template {
    std::vector<WORD> words;

    void number(DWORD value) {
        words.push_back(LOWORD(value));
        words.push_back(HIWORD(value));
    }
    void text(const std::wstring& value) {
        words.insert(words.end(), value.begin(), value.end());
        words.push_back(0);
    }
    void box(short x, short y, short width, short height) {
        for (const short value : {x, y, width, height}) words.push_back(static_cast<WORD>(value));
    }
    void control(WORD kind, WORD id, DWORD style, short x, short y, short width, short height, const std::wstring& title) {
        if (words.size() % 2 != 0) words.push_back(0);
        number(WS_CHILD | WS_VISIBLE | style);
        number(0);
        box(x, y, width, height);
        words.push_back(id);
        words.push_back(0xFFFF);
        words.push_back(kind);
        text(title);
        words.push_back(0);
    }
};

INT_PTR CALLBACK dialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    std::string* address = reinterpret_cast<std::string*>(GetWindowLongPtrW(dialog, DWLP_USER));
    switch (message) {
        case WM_INITDIALOG:
            SetWindowLongPtrW(dialog, DWLP_USER, lParam);
            address = reinterpret_cast<std::string*>(lParam);
            SetDlgItemTextW(dialog, kField, wide(*address).c_str());
            SendDlgItemMessageW(dialog, kField, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"https://"));
            return TRUE;
        case WM_CTLCOLORSTATIC:
            SetTextColor(reinterpret_cast<HDC>(wParam), RGB((kLight.bad >> 16) & 0xFF, (kLight.bad >> 8) & 0xFF, kLight.bad & 0xFF));
            SetBkMode(reinterpret_cast<HDC>(wParam), TRANSPARENT);
            return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_3DFACE));
        case WM_COMMAND: {
            if (LOWORD(wParam) == IDCANCEL) EndDialog(dialog, IDCANCEL);
            if (LOWORD(wParam) != IDOK) return TRUE;
            std::wstring typed(static_cast<size_t>(GetWindowTextLengthW(GetDlgItem(dialog, kField))) + 1, L'\0');
            GetDlgItemTextW(dialog, kField, &typed[0], static_cast<int>(typed.size()));
            typed.pop_back();
            const std::string found = listAddress(narrow(typed));
            if (found.empty() && typed.find_first_not_of(L' ') != std::wstring::npos) {
                SetDlgItemTextW(dialog, kProblem, wide(tr("Keine gültige Adresse")).c_str());
                SetFocus(GetDlgItem(dialog, kField));
                return TRUE;
            }
            *address = found;
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        default:
            return FALSE;
    }
}

} // namespace

bool askAddress(HWND owner, std::string& address) {
    Template sheet;
    sheet.number(WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER | DS_SETFONT);
    sheet.number(0);
    sheet.words.push_back(4);
    sheet.box(0, 0, kWidth, kHeight);
    sheet.words.push_back(0);       // no menu
    sheet.words.push_back(0);       // the usual window class
    sheet.text(wide(tr("Adresse")));
    sheet.words.push_back(kFontPoints);
    sheet.text(L"Segoe UI");
    sheet.control(kEditClass, kField, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, kMargin, kMargin, kWidth - 2 * kMargin, kFieldHeight, L"");
    sheet.control(kStaticClass, kProblem, SS_LEFT, kMargin, kProblemTop, kWidth - 2 * kMargin, kProblemHeight, L"");
    sheet.control(kButtonClass, IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, kWidth - kMargin - 2 * kButtonWidth - kButtonGap, kButtonTop, kButtonWidth, kFieldHeight, wide(tr("Laden")));
    sheet.control(kButtonClass, IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, kWidth - kMargin - kButtonWidth, kButtonTop, kButtonWidth, kFieldHeight, wide(tr("Abbrechen")));
    std::string typed = address;
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), reinterpret_cast<const DLGTEMPLATE*>(sheet.words.data()), owner, dialogProc, reinterpret_cast<LPARAM>(&typed)) != IDOK) return false;
    address = typed;
    return true;
}

} // namespace patcher
} // namespace smas
